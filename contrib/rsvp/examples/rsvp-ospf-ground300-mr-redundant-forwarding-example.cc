/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/*
 * OSPF Ground300 辅助 MR-RSVP 冗余转发示例。
 *
 * 目标：
 *   将小拓扑中已经跑通的 OSPF MR path table + installer + MR 数据面
 *   迁移到 300 节点 Ground OSPF 场景。
 *
 * 本 example 验证：
 *   OSPF provider 生成 MR path table
 *     -> InstallMrPathTableToForwarders 安装到 RsvpQosForwarder
 *     -> RsvpTaggedUdpClient 按 MR pathId 发送副本
 *     -> RsvpMrUdpReceiver 完成重复副本抑制
 *
 * 本 example 不做：
 *   - 不修改普通 OSPF 路由表；
 *   - 不修改 OSPF LSDB；
 *   - 不接入 RSVP Resv 回传流程；
 *   - 不重构 MR-RSVP 状态机；
 *   - 不验证 failure reroute；
 *   - 不验证 stress；
 *   - 不做 QoS 对比实验。
 */

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-metric-helper.h"
#include "ns3/ospf-rsvp-route-provider.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-mr-path-installer.h"
#include "ns3/rsvp-mr-udp-receiver.h"
#include "ns3/rsvp-qos-forwarder.h"
#include "ns3/rsvp-tagged-udp-client.h"

#include <algorithm>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE("RsvpOspfGround300MrRedundantForwarding");

namespace
{

const uint32_t GRID_HEIGHT = 15;
const uint32_t GRID_WIDTH = 20;
const uint32_t NODE_COUNT = GRID_HEIGHT * GRID_WIDTH;

Ipv4Address g_ospfHelloAddress("224.0.0.5");

Ptr<OspfApp>
FindOspf(Ptr<Node> node)
{
    for (uint32_t i = 0; i < node->GetNApplications(); ++i)
    {
        Ptr<OspfApp> app = DynamicCast<OspfApp>(node->GetApplication(i));
        if (app)
        {
            return app;
        }
    }
    return nullptr;
}

Ipv4Address
GetPrimaryAddress(Ptr<Node> node)
{
    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    for (uint32_t i = 1; ipv4 && i < ipv4->GetNInterfaces(); ++i)
    {
        if (ipv4->GetNAddresses(i) == 0)
        {
            continue;
        }

        Ipv4Address addr = ipv4->GetAddress(i, 0).GetAddress();
        if (addr != Ipv4Address::GetAny() && addr != Ipv4Address::GetLoopback())
        {
            return addr;
        }
    }
    return Ipv4Address::GetAny();
}

std::string
PathNodesToString(const std::vector<uint32_t>& pathNodes)
{
    std::ostringstream oss;
    for (uint32_t i = 0; i < pathNodes.size(); ++i)
    {
        if (i > 0)
        {
            oss << "->";
        }
        oss << pathNodes[i];
    }
    return oss.str();
}

double
SafeRatio(uint64_t numerator, uint64_t denominator)
{
    if (denominator == 0)
    {
        return 0.0;
    }
    return static_cast<double>(numerator) / static_cast<double>(denominator);
}

uint32_t
CountAvailableContiguousMrPaths(Ptr<OspfRsvpRouteProvider> provider,
                                uint32_t srcNodeId,
                                uint32_t dstNodeId,
                                uint32_t requestedPathCount)
{
    uint32_t count = 0;
    for (uint32_t pathId = 1; pathId <= requestedPathCount; ++pathId)
    {
        if (!provider->HasMrPath(srcNodeId, dstNodeId, pathId))
        {
            break;
        }
        ++count;
    }
    return count;
}

Ipv4Address
GetPathReceiverAddress(Ptr<OspfRsvpRouteProvider> provider,
                       uint32_t srcNodeId,
                       uint32_t dstNodeId,
                       uint32_t pathId)
{
    const auto entries = provider->GetMrPathEntries(srcNodeId, dstNodeId, pathId);
    if (entries.empty())
    {
        return Ipv4Address::GetAny();
    }

    /*
     * 每条 MR path 的最后一个 entry：
     *   currentNode -> dstNode
     *
     * 其中 nextHopAddress 是接收端在该链路上的接口地址。
     * 对 300 节点多接口接收端，不能简单使用 receiver 的任意 primary address。
     */
    return entries.back().nextHopAddress;
}

uint32_t
NodeIndex(uint32_t row, uint32_t col)
{
    return row * GRID_WIDTH + col;
}

void
InstallGround300Links(NodeContainer& nodes,
                      PointToPointHelper& p2p,
                      Ipv4AddressHelper& ipv4,
                      OspfApp::MetricsAdjList& metrics,
                      uint32_t horizontalRows)
{
    horizontalRows = std::min(horizontalRows, GRID_HEIGHT);

    /*
     * 水平环形连接。
     *
     * horizontalRows=1：
     *   贴近 scratch/ospf-ground-300-nodes-area-test.cc，只连接第一行水平环。
     *
     * horizontalRows=15：
     *   每一行都建立水平环，更容易生成 3 条 MR 备选路径。
     */
    for (uint32_t row = 0; row < horizontalRows; ++row)
    {
        for (uint32_t col = 0; col < GRID_WIDTH; ++col)
        {
            const uint32_t i = NodeIndex(row, col);
            const uint32_t j = NodeIndex(row, (col + 1) % GRID_WIDTH);

            NetDeviceContainer link = p2p.Install(nodes.Get(i), nodes.Get(j));
            ipv4.Assign(link);
            ipv4.NewNetwork();

            SetSymmetricMetric(&metrics, i, j, 100);
        }
    }

    /*
     * 垂直环形连接。
     *
     * 每一列形成一个垂直环：
     * row 0 -> row 1 -> ... -> row 14 -> row 0。
     */
    for (uint32_t row = 0; row < GRID_HEIGHT; ++row)
    {
        for (uint32_t col = 0; col < GRID_WIDTH; ++col)
        {
            const uint32_t i = NodeIndex(row, col);
            const uint32_t j = NodeIndex((row + 1) % GRID_HEIGHT, col);

            NetDeviceContainer link = p2p.Install(nodes.Get(i), nodes.Get(j));
            ipv4.Assign(link);
            ipv4.NewNetwork();

            SetSymmetricMetric(&metrics, i, j, 100);
        }
    }
}

} // namespace

int
main(int argc, char* argv[])
{
    uint32_t senderIndex = 0;
    uint32_t receiverIndex = 299;

    uint32_t baseSessionId = 1;
    uint32_t mrGroupId = 1;
    uint32_t requestedPathCount = 3;
    uint32_t minInstalledPaths = 1;
    bool strictPathCount = false;
    bool padMissingMrPathsWithPrimary = false;

    /*
     * 默认 horizontalRows=1，贴近你提供的 scratch 稀疏拓扑。
     *
     * 注意：
     *   该稀疏拓扑可能只能生成 pathId=1。
     *
     * 如需验证 3 路 MR 冗余，可运行：
     *   --horizontalRows=15 --strictPathCount=true --minInstalledPaths=3
     */
    uint32_t horizontalRows = 1;

    uint32_t perPathReservedBandwidthKbps = 300;

    const uint16_t forwarderPort = 10000;
    const uint16_t receiverPort = 11001;

    double ospfStart = 1.0;
    double installTime = 35.0;
    double clientStart = 42.0;
    double clientStop = 48.0;
    double simStop = 50.0;

    std::string p2pRate = "100Mbps";
    std::string p2pDelay = "10ms";
    std::string forwarderOutputRate = "20Mbps";
    std::string clientDataRate = "200Kbps";

    uint32_t packetSize = 200;
    uint32_t queueLimitPackets = 2000;

    bool printPathDetails = true;

    CommandLine cmd(__FILE__);
    cmd.AddValue("senderIndex", "发送端节点编号", senderIndex);
    cmd.AddValue("receiverIndex", "接收端节点编号", receiverIndex);
    cmd.AddValue("requestedPathCount", "请求的 MR 路径数量，当前建议 1 到 3", requestedPathCount);
    cmd.AddValue("minInstalledPaths", "非严格模式下要求至少安装的路径数量", minInstalledPaths);
    cmd.AddValue("strictPathCount", "是否要求安装路径数量必须等于 requestedPathCount", strictPathCount);
    cmd.AddValue("padMissingMrPathsWithPrimary",
                 "当真实备选路径不足时，是否用 pathId=1 复制填充缺失 pathId（默认 false）",
                 padMissingMrPathsWithPrimary);
    cmd.AddValue("horizontalRows",
                 "水平环形连接的行数。1 表示复刻 scratch 稀疏拓扑；15 表示全行水平环",
                 horizontalRows);
    cmd.AddValue("mrGroupId", "MR 组 ID", mrGroupId);
    cmd.AddValue("baseSessionId", "基础 RSVP sessionId", baseSessionId);
    cmd.AddValue("perPathReservedBandwidthKbps",
                 "每条 MR child session 的实验性预留带宽，单位 Kbps",
                 perPathReservedBandwidthKbps);
    cmd.AddValue("installTime", "尝试构建 MR path table 并安装 forwarder 状态的时间", installTime);
    cmd.AddValue("clientStart", "MR sender 启动时间", clientStart);
    cmd.AddValue("clientStop", "MR sender 停止时间", clientStop);
    cmd.AddValue("simStop", "仿真停止时间", simStop);
    cmd.AddValue("p2pRate", "PointToPoint 链路速率", p2pRate);
    cmd.AddValue("p2pDelay", "PointToPoint 链路时延", p2pDelay);
    cmd.AddValue("clientDataRate", "MR sender 原始业务流速率", clientDataRate);
    cmd.AddValue("forwarderOutputRate", "RsvpQosForwarder 输出速率", forwarderOutputRate);
    cmd.AddValue("packetSize", "MR sender 包大小，单位 byte", packetSize);
    cmd.AddValue("queueLimitPackets", "RsvpQosForwarder 队列上限，单位 packet", queueLimitPackets);
    cmd.AddValue("printPathDetails", "是否打印 pathNodes 和每跳 nextHopAddress", printPathDetails);
    cmd.Parse(argc, argv);

    if (senderIndex >= NODE_COUNT || receiverIndex >= NODE_COUNT)
    {
        std::cerr << "失败：senderIndex/receiverIndex 必须小于 " << NODE_COUNT << std::endl;
        return 1;
    }

    if (senderIndex == receiverIndex)
    {
        std::cerr << "失败：senderIndex 和 receiverIndex 不能相同" << std::endl;
        return 1;
    }

    if (requestedPathCount < 1 || requestedPathCount > 3)
    {
        std::cerr << "失败：requestedPathCount 当前必须在 [1,3] 范围内" << std::endl;
        return 1;
    }

    if (minInstalledPaths < 1 || minInstalledPaths > requestedPathCount)
    {
        std::cerr << "失败：minInstalledPaths 必须在 [1, requestedPathCount] 范围内"
                  << std::endl;
        return 1;
    }

    horizontalRows = std::max(1u, std::min(horizontalRows, GRID_HEIGHT));

    NodeContainer nodes;
    nodes.Create(NODE_COUNT);

    InternetStackHelper internet;
    internet.Install(nodes);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue(p2pRate));
    p2p.SetChannelAttribute("Delay", StringValue(p2pDelay));

    OspfApp::MetricsAdjList metrics(nodes.GetN());

    /*
     * 使用顺序 /30 子网。
     * 本 example 不依赖 scratch 中具体 10.1.x / 192.168.x 地址规划。
     */
    Ipv4AddressHelper ipv4;
    ipv4.SetBase("10.200.0.0", "255.255.255.252");

    InstallGround300Links(nodes, p2p, ipv4, metrics, horizontalRows);

    OspfAppHelper ospfHelper;
    ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(5.0)));
    ospfHelper.SetAttribute("HelloAddress", Ipv4AddressValue(g_ospfHelloAddress));
    ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(15.0)));
    ospfHelper.SetAttribute("LSUInterval", TimeValue(Seconds(2.5)));

    ApplicationContainer ospfApps = OspfApp::SetAllNodesMetrices(ospfHelper, nodes, &metrics);

    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<OspfApp> app = FindOspf(nodes.Get(i));
        if (!app)
        {
            std::cerr << "失败：节点 " << i << " 上缺少 OSPF app" << std::endl;
            return 1;
        }

        /*
         * 复用 scratch 的 area 划分方式：
         * 第 col 列属于 area col+1。
         */
        app->SetArea(i % GRID_WIDTH + 1);
    }

    ospfHelper.ConfigureInterfaceAreasFromPartitions(nodes);
    ospfApps.Start(Seconds(ospfStart));
    ospfApps.Stop(Seconds(simStop));

    const Ipv4Address receiverPrimaryAddress = GetPrimaryAddress(nodes.Get(receiverIndex));
    if (receiverPrimaryAddress == Ipv4Address::GetAny())
    {
        std::cerr << "失败：无法获取接收端节点 " << receiverIndex << " 的 IPv4 地址"
                  << std::endl;
        return 1;
    }

    std::vector<Ptr<OspfRsvpRouteProvider>> providers(nodes.GetN());
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(nodes.Get(i));
        provider->SetOspfApp(FindOspf(nodes.Get(i)));
        providers[i] = provider;
    }

    /*
     * 第一版 300 节点迁移验证中，给所有节点安装 forwarder。
     * 这样无论 OSPF provider 选出哪些中间节点，路径上都有 RsvpQosForwarder。
     */
    std::vector<Ptr<RsvpQosForwarder>> forwarders(nodes.GetN());
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();
        forwarder->SetAttribute("ListenPort", UintegerValue(forwarderPort));
        forwarder->SetAttribute("RemoteAddress",
                                AddressValue(InetSocketAddress(receiverPrimaryAddress,
                                                               receiverPort)));
        forwarder->SetAttribute("BestEffortRemotePort", UintegerValue(11000));
        forwarder->SetAttribute("ProtectedRemotePort", UintegerValue(receiverPort));
        forwarder->SetAttribute("OutputRate", DataRateValue(DataRate(forwarderOutputRate)));
        forwarder->SetAttribute("QueueLimitPackets", UintegerValue(queueLimitPackets));
        forwarder->SetHopByHopForwardingEnabled(true);
        forwarder->SetNextHopForwarderPort(forwarderPort);
        forwarder->SetRouteProvider(providers[i]);

        nodes.Get(i)->AddApplication(forwarder);
        forwarder->SetStartTime(Seconds(0.5));
        forwarder->SetStopTime(Seconds(simStop));

        forwarders[i] = forwarder;
    }

    Ptr<RsvpMrUdpReceiver> mrReceiver = CreateObject<RsvpMrUdpReceiver>();
    mrReceiver->SetAttribute("ListenPort", UintegerValue(receiverPort));
    mrReceiver->SetAttribute("WindowSize", UintegerValue(100000));
    nodes.Get(receiverIndex)->AddApplication(mrReceiver);
    mrReceiver->SetStartTime(Seconds(0.0));
    mrReceiver->SetStopTime(Seconds(simStop));

    /*
     * 这里故意不绑定 RsvpApp。
     *
     * 本 example 只验证 OSPF MR path table + installer + MR 数据面，
     * 不接入 RSVP Resv 回传流程。
     *
     * MrReplicaCount 会在 installer 成功后被设置为 installedPathCount。
     */
    Ptr<RsvpTaggedUdpClient> client = CreateObject<RsvpTaggedUdpClient>();
    client->SetAttribute("RemoteAddress",
                         AddressValue(InetSocketAddress(GetPrimaryAddress(nodes.Get(senderIndex)),
                                                        forwarderPort)));
    client->SetAttribute("RemotePort", UintegerValue(forwarderPort));
    client->SetAttribute("PacketSize", UintegerValue(packetSize));
    client->SetAttribute("DataRate", DataRateValue(DataRate(clientDataRate)));
    client->SetAttribute("SessionId", UintegerValue(baseSessionId));
    client->SetAttribute("IsReserved", BooleanValue(true));
    client->SetAttribute("EnableMrRsvp", BooleanValue(true));
    client->SetAttribute("MrGroupId", UintegerValue(mrGroupId));
    client->SetAttribute("MrReplicaCount", UintegerValue(requestedPathCount));

    nodes.Get(senderIndex)->AddApplication(client);
    client->SetStartTime(Seconds(clientStart));
    client->SetStopTime(Seconds(clientStop));

    bool rawBuildOk = false;
    bool buildOk = false;
    bool installMappingOk = false;
    uint32_t availablePathCount = 0;
    uint32_t installRequestPathCount = 0;
    std::map<uint32_t, Ipv4Address> receiverAddressByPathId;
    MrPathInstallResult installResult;

    std::function<void()> tryBuildAndInstall;
    tryBuildAndInstall = [&]() {
        rawBuildOk = providers[senderIndex]->BuildMrPaths(senderIndex,
                                                          receiverIndex,
                                                          requestedPathCount);

        availablePathCount = CountAvailableContiguousMrPaths(providers[senderIndex],
                                                             senderIndex,
                                                             receiverIndex,
                                                             requestedPathCount);

        /*
         * BuildMrPaths 返回 false 不一定表示没有路径。
         *
         * 在 Ground300 稀疏拓扑中，可能只成功生成 pathId=1，
         * 但因为 pathId=2/3 不存在，BuildMrPaths(src,dst,3) 返回 false。
         *
         * strictPathCount=true:
         *   必须完整生成 requestedPathCount 条路径。
         *
         * strictPathCount=false:
         *   只要连续可用路径数量 >= minInstalledPaths，就允许降级安装。
         */
        if (padMissingMrPathsWithPrimary)
        {
            // Synthetic padding requires at least primary pathId=1 to exist.
            buildOk = availablePathCount >= 1;
        }
        else
        {
            buildOk = strictPathCount ? (rawBuildOk && availablePathCount >= requestedPathCount)
                                      : (availablePathCount >= minInstalledPaths);
        }

        if (!buildOk)
        {
            std::cout << "BuildMrPaths(src=" << senderIndex
                      << ", dst=" << receiverIndex
                      << ", maxPaths=" << requestedPathCount
                      << ") 在 " << Simulator::Now().GetSeconds()
                      << "s 尚未达到安装条件，稍后重试..."
                      << " rawBuildOk=" << (rawBuildOk ? "true" : "false")
                      << " availablePathCount=" << availablePathCount
                      << std::endl;

            if (Simulator::Now() + Seconds(1.0) < Seconds(clientStart))
            {
                Simulator::Schedule(Seconds(1.0), tryBuildAndInstall);
            }
            return;
        }

        installRequestPathCount = padMissingMrPathsWithPrimary
                                      ? requestedPathCount
                                      : (strictPathCount ? requestedPathCount : availablePathCount);

        receiverAddressByPathId.clear();
        for (uint32_t pathId = 1; pathId <= installRequestPathCount; ++pathId)
        {
            receiverAddressByPathId[pathId] =
                GetPathReceiverAddress(providers[senderIndex], senderIndex, receiverIndex, pathId);
        }

        installResult = InstallMrPathTableToForwarders(providers[senderIndex],
                                                       senderIndex,
                                                       receiverIndex,
                                                       baseSessionId,
                                                       mrGroupId,
                                                       installRequestPathCount,
                                                       strictPathCount,
                                                       minInstalledPaths,
                                                       padMissingMrPathsWithPrimary);

        installMappingOk = installResult.success;

        if (installResult.success)
        {
            for (const auto& hop : installResult.installedHops)
            {
                if (hop.nodeId >= forwarders.size() || !forwarders[hop.nodeId])
                {
                    installMappingOk = false;
                    continue;
                }

                /*
                 * installer 已注册 MR pathId -> nextHopAddress。
                 * 这里补充非零 protected bandwidth，避免 token bucket 只消耗初始桶。
                 */
                forwarders[hop.nodeId]->AddProtectedSession(hop.childSessionId,
                                                            perPathReservedBandwidthKbps);

                /*
                 * 对多接口 receiver，使用该 path 最后一跳的 nextHopAddress
                 * 作为 child session 的 receiver address。
                 *
                 * 这避免 receiverPrimaryAddress 与实际最后一跳链路地址不同，
                 * 导致最后一跳被误判为“下一跳 forwarder”而不是 receiver sink。
                 */
                auto rxIt = receiverAddressByPathId.find(hop.pathId);
                if (rxIt != receiverAddressByPathId.end() &&
                    rxIt->second != Ipv4Address::GetAny())
                {
                    forwarders[hop.nodeId]->RegisterSessionReceiver(hop.childSessionId,
                                                                    rxIt->second);
                }

                Ipv4Address installedNextHop;
                const bool found = forwarders[hop.nodeId]->LookupMrPathNextHop(mrGroupId,
                                                                               hop.pathId,
                                                                               installedNextHop);
                if (!found || installedNextHop != hop.nextHopAddress)
                {
                    installMappingOk = false;
                }
            }

            /*
             * 非严格模式下，如果只安装了 1 或 2 条路径，
             * sender 也只发送对应数量的副本，避免向未安装 pathId 发包。
             */
            if (installResult.installedPathCount > 0)
            {
                client->SetAttribute("MrReplicaCount",
                                     UintegerValue(installResult.installedPathCount));
            }
        }
    };

    Simulator::Schedule(Seconds(installTime), tryBuildAndInstall);

    Simulator::Stop(Seconds(simStop));
    Simulator::Run();

    const uint32_t installedPathCount = installResult.installedPathCount;
    const uint32_t replicaFactor = installedPathCount > 0 ? installedPathCount : requestedPathCount;

    const uint64_t originalTx = client->GetOriginalTxPackets();
    const uint64_t replicaTx = client->GetReplicaTxPackets();
    const uint64_t totalRx = mrReceiver->GetTotalRx();
    const uint64_t uniqueRx = mrReceiver->GetUniqueRx();
    const uint64_t duplicateRx = mrReceiver->GetDuplicateRx();
    const uint64_t replicaLoss = (replicaTx >= totalRx) ? (replicaTx - totalRx) : 0ull;

    const double packetDeliveryRatio = SafeRatio(uniqueRx, originalTx);
    const double replicaOverhead = SafeRatio(replicaTx, originalTx);
    const double duplicateSuppressionRatio = SafeRatio(duplicateRx, totalRx);
    const double dataPlaneReplicaLossRatio = SafeRatio(replicaLoss, replicaTx);

    std::cout << "=== OSPF Ground300 辅助 MR-RSVP 冗余转发示例 ===" << std::endl;
    std::cout << "节点规模: " << GRID_HEIGHT << " x " << GRID_WIDTH
              << " = " << NODE_COUNT << std::endl;
    std::cout << "拓扑模式: 水平环形连接行数=" << horizontalRows
              << "，垂直方向所有列环形连接" << std::endl;
    std::cout << "发送端节点: " << senderIndex << std::endl;
    std::cout << "接收端节点: " << receiverIndex << std::endl;
    std::cout << "接收端 primary 地址: " << receiverPrimaryAddress << std::endl;
    std::cout << "MR 组 ID: " << mrGroupId << std::endl;
    std::cout << "基础会话 ID: " << baseSessionId << std::endl;
    std::cout << "请求路径数: " << requestedPathCount << std::endl;
    std::cout << "BuildMrPaths 完整成功: " << (rawBuildOk ? "真" : "假") << std::endl;
    std::cout << "可用连续路径数: " << availablePathCount << std::endl;
    std::cout << "installer 实际请求路径数: " << installRequestPathCount << std::endl;
    std::cout << "严格路径数: " << (strictPathCount ? "真" : "假") << std::endl;
    std::cout << "允许 synthetic 填充: "
              << (padMissingMrPathsWithPrimary ? "真" : "假") << std::endl;
    std::cout << "最少安装路径数: " << minInstalledPaths << std::endl;
    std::cout << "实际副本因子: " << replicaFactor << std::endl;
    std::cout << "每条 MR 子路径预留带宽: " << perPathReservedBandwidthKbps
              << " Kbps" << std::endl;

    std::cout << "MR 路径表:" << std::endl;
    for (uint32_t pathId = 1; pathId <= requestedPathCount; ++pathId)
    {
        if (!providers[senderIndex]->HasMrPath(senderIndex, receiverIndex, pathId))
        {
            std::cout << "  路径ID=" << pathId << " 缺失" << std::endl;
            continue;
        }

        const std::vector<uint32_t> pathNodes =
            providers[senderIndex]->GetMrPathNodes(senderIndex, receiverIndex, pathId);

        std::cout << "  源=" << senderIndex
                  << " 目标=" << receiverIndex
                  << " 路径ID=" << pathId
                  << " 路径跳数=" << (pathNodes.empty() ? 0 : pathNodes.size() - 1)
                  << " 路径节点=" << PathNodesToString(pathNodes)
                  << std::endl;

        auto rxIt = receiverAddressByPathId.find(pathId);
        if (rxIt != receiverAddressByPathId.end())
        {
            std::cout << "    该路径接收端链路地址=" << rxIt->second << std::endl;
        }

        if (printPathDetails)
        {
            const auto entries =
                providers[senderIndex]->GetMrPathEntries(senderIndex, receiverIndex, pathId);

            for (const auto& entry : entries)
            {
                std::cout << "    条目 当前=" << entry.currentNodeId
                          << " 下一跳节点=" << entry.nextHopNodeId
                          << " 下一跳地址=" << entry.nextHopAddress
                          << " 代价=" << entry.cost
                          << std::endl;
            }
        }
    }

    std::cout << "MR 转发安装:" << std::endl;
    std::cout << "  成功: " << (installResult.success ? "真" : "假") << std::endl;
    std::cout << "  原因: " << installResult.reason << std::endl;
    std::cout << "  请求路径数: " << installResult.requestedPathCount << std::endl;
    std::cout << "  已安装路径数: " << installResult.installedPathCount << std::endl;
    std::cout << "  真实路径数(realDistinctPathCount): "
              << installResult.realDistinctPathCount << std::endl;
    std::cout << "  synthetic路径数(syntheticPathCount): "
              << installResult.syntheticPathCount << std::endl;
    if (!installResult.syntheticPathIds.empty())
    {
        std::cout << "  synthetic pathIds: ";
        for (size_t i = 0; i < installResult.syntheticPathIds.size(); ++i)
        {
            if (i > 0)
            {
                std::cout << ",";
            }
            std::cout << installResult.syntheticPathIds[i];
        }
        std::cout << std::endl;
        std::cout << "  警告: synthetic path 仅用于固定 pathId 管线验证，不代表真实多路径冗余。"
                  << std::endl;
    }

    for (uint32_t pathId : installResult.installedPathIds)
    {
        auto it = installResult.childSessionIdByPathId.find(pathId);
        const uint32_t childSessionId =
            (it == installResult.childSessionIdByPathId.end()) ? 0 : it->second;

        std::cout << "  路径ID=" << pathId
                  << " 子会话ID=" << childSessionId;

        auto rxIt = receiverAddressByPathId.find(pathId);
        if (rxIt != receiverAddressByPathId.end())
        {
            std::cout << " 接收端链路地址=" << rxIt->second;
        }
        std::cout << std::endl;

        if (printPathDetails)
        {
            for (const auto& hop : installResult.installedHops)
            {
                if (hop.pathId != pathId)
                {
                    continue;
                }

                std::cout << "    节点=" << hop.nodeId
                          << " 下一跳地址=" << hop.nextHopAddress
                          << std::endl;
            }
        }
    }

    std::cout << "MR 流量统计:" << std::endl;
    std::cout << "  原始数据包发送: " << originalTx << std::endl;
    std::cout << "  副本数据包发送: " << replicaTx << std::endl;
    std::cout << "  总副本接收: " << totalRx << std::endl;
    std::cout << "  唯一数据包投递: " << uniqueRx << std::endl;
    std::cout << "  重复数据包抑制: " << duplicateRx << std::endl;
    std::cout << "  数据平面中丢失的副本数据包: " << replicaLoss << std::endl;

    for (uint32_t pathId = 1; pathId <= requestedPathCount; ++pathId)
    {
        std::cout << "  路径ID " << pathId
                  << " 副本接收: " << mrReceiver->GetPathRxCount(pathId)
                  << std::endl;
    }

    std::cout << std::fixed << std::setprecision(6);
    std::cout << "  数据包投递率 (唯一/原始): " << packetDeliveryRatio << std::endl;
    std::cout << "  副本开销 (副本/原始): " << replicaOverhead << std::endl;
    std::cout << "  重复抑制率 (重复/总接收): " << duplicateSuppressionRatio << std::endl;
    std::cout << "  数据平面副本丢失率 (副本丢失/副本发送): "
              << dataPlaneReplicaLossRatio << std::endl;
    std::cout << std::defaultfloat;

    bool atLeastOneInstalledPathReceived = false;
    for (uint32_t pathId : installResult.installedPathIds)
    {
        if (mrReceiver->GetPathRxCount(pathId) > 0)
        {
            atLeastOneInstalledPathReceived = true;
        }
    }

    const bool cond1 = buildOk;
    const bool cond2 = installResult.success;
    const bool cond3 = installedPathCount >= minInstalledPaths;
    const bool cond4 = installMappingOk;
    const bool cond5 = originalTx > 0;
    const bool cond6 = replicaTx == originalTx * replicaFactor;
    const bool cond7 = uniqueRx > 0;
    const bool cond8 = installedPathCount <= 1 || duplicateRx > 0;
    const bool cond9 = atLeastOneInstalledPathReceived;
    const bool cond10 = packetDeliveryRatio >= 0.90;

    const bool pass = cond1 && cond2 && cond3 && cond4 && cond5 &&
                      cond6 && cond7 && cond8 && cond9 && cond10;

    std::cout << "PASS 条件1  BuildMrPaths 达到安装条件: "
              << (cond1 ? "true" : "false") << std::endl;
    std::cout << "PASS 条件2  installer 成功: "
              << (cond2 ? "true" : "false") << std::endl;
    std::cout << "PASS 条件3  已安装路径数 >= 最少安装路径数: "
              << (cond3 ? "true" : "false") << std::endl;
    std::cout << "PASS 条件4  转发器映射验证通过: "
              << (cond4 ? "true" : "false") << std::endl;
    std::cout << "PASS 条件5  原始发送包数 > 0: "
              << (cond5 ? "true" : "false") << std::endl;
    std::cout << "PASS 条件6  副本发送数 == 原始包数 * 实际副本因子: "
              << (cond6 ? "true" : "false") << std::endl;
    std::cout << "PASS 条件7  唯一投递包数 > 0: "
              << (cond7 ? "true" : "false") << std::endl;
    std::cout << "PASS 条件8  单路径允许无重复，多路径要求发生重复副本抑制: "
              << (cond8 ? "true" : "false") << std::endl;
    std::cout << "PASS 条件9  至少一条已安装路径有副本到达: "
              << (cond9 ? "true" : "false") << std::endl;
    std::cout << "PASS 条件10 数据包投递率 >= 0.90: "
              << (cond10 ? "true" : "false") << std::endl;

    if (horizontalRows == 1 && installedPathCount < requestedPathCount)
    {
        std::cout << "提示：当前 horizontalRows=1，拓扑与 scratch 稀疏场景一致。"
                  << "该拓扑可能无法稳定生成 3 条不同路径。"
                  << "如需验证 3 路 MR 冗余，可尝试 --horizontalRows=15 "
                  << "--strictPathCount=true --minInstalledPaths=3。"
                  << std::endl;
    }

    std::cout << (pass ? "PASS" : "FAIL") << std::endl;

    Simulator::Destroy();
    return pass ? 0 : 1;
}
