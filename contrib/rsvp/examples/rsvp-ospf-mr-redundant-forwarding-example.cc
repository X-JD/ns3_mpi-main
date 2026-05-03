/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/*
 * OSPF 辅助 MR-RSVP 冗余转发示例。
 *
 * 本 example 只验证一个功能链路：
 *
 *   OSPF MR path table
 *     -> MR path installer
 *     -> RsvpQosForwarder pathId 转发状态
 *     -> RsvpTaggedUdpClient 发送多副本
 *     -> RsvpMrUdpReceiver 重复副本抑制
 *
 * 本 example 不做：
 *   - 不修改普通 OSPF 路由表；
 *   - 不修改 OSPF LSDB；
 *   - 不接入 RSVP Resv 回传流程；
 *   - 不重构 MR-RSVP 协议状态机；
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

#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace ns3;

namespace
{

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

} // namespace

int
main(int argc, char* argv[])
{
    const uint32_t baseSessionId = 1;

    uint32_t mrGroupId = 1;
    uint32_t requestedPathCount = 3;
    bool strictPathCount = true;

    /*
     * 这里的预留带宽只用于本 example 的数据面验证。
     *
     * 第三步 installer 当前安装 child session 时使用 AddProtectedSession(childSessionId, 0)。
     * 如果 reservedBandwidth=0，RsvpQosForwarder 的 protected token bucket 可能只转发
     * 初始桶容量，导致只收到少量副本。
     *
     * 本 example 在 installer 成功后，为每个 child session 补充一个非零带宽，
     * 以便验证 MR pathId 转发链路本身是否可用。
     */
    uint32_t perPathReservedBandwidthKbps = 300;

    const uint32_t senderIndex = 0;
    const uint32_t r1Index = 1;
    const uint32_t r2Index = 2;
    const uint32_t r3Index = 3;
    const uint32_t aggIndex = 4;
    const uint32_t receiverIndex = 5;

    const uint16_t forwarderPort = 10000;
    const uint16_t receiverPort = 11001;

    const double ospfStart = 1.0;
    const double installTime = 16.0;
    const double clientStart = 22.0;
    const double clientStop = 28.0;
    const double simStop = 32.0;

    CommandLine cmd(__FILE__);
    cmd.AddValue("mrGroupId", "MR 组 ID", mrGroupId);
    cmd.AddValue("requestedPathCount", "请求的 MR 路径数，当前支持 1 到 3",
                 requestedPathCount);
    cmd.AddValue("strictPathCount", "如果可用路径少于请求路径数，是否安装失败",
                 strictPathCount);
    cmd.AddValue("perPathReservedBandwidthKbps",
                 "每条 MR child session 的实验性预留带宽，单位 Kbps",
                 perPathReservedBandwidthKbps);
    cmd.Parse(argc, argv);

    if (requestedPathCount < 1 || requestedPathCount > 3)
    {
        std::cerr << "失败：requestedPathCount 必须在 [1,3] 范围内" << std::endl;
        return 1;
    }

    NodeContainer nodes;
    nodes.Create(6);

    InternetStackHelper internet;
    internet.Install(nodes);

    /*
     * 拓扑：
     *
     *             r1
     *           /    \
     *   sender -- r2 -- agg -- receiver
     *           \    /
     *             r3
     *
     * 预期 MR 路径：
     *
     *   pathId=1: sender -> r1 -> agg -> receiver
     *   pathId=2: sender -> r2 -> agg -> receiver
     *   pathId=3: sender -> r3 -> agg -> receiver
     *
     * 三条路径共享 agg->receiver 末段，因此不是严格节点不相交路径。
     * 但三条完整 pathNodes 序列不同，足够验证 pathId 严格转发。
     */
    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
    p2p.SetChannelAttribute("Delay", StringValue("2ms"));

    std::vector<NetDeviceContainer> links;
    links.push_back(p2p.Install(nodes.Get(senderIndex), nodes.Get(r1Index)));
    links.push_back(p2p.Install(nodes.Get(senderIndex), nodes.Get(r2Index)));
    links.push_back(p2p.Install(nodes.Get(senderIndex), nodes.Get(r3Index)));
    links.push_back(p2p.Install(nodes.Get(r1Index), nodes.Get(aggIndex)));
    links.push_back(p2p.Install(nodes.Get(r2Index), nodes.Get(aggIndex)));
    links.push_back(p2p.Install(nodes.Get(r3Index), nodes.Get(aggIndex)));
    links.push_back(p2p.Install(nodes.Get(aggIndex), nodes.Get(receiverIndex)));

    Ipv4AddressHelper ipv4;
    ipv4.SetBase("10.140.1.0", "255.255.255.0");
    ipv4.Assign(links[0]);

    ipv4.SetBase("10.140.2.0", "255.255.255.0");
    ipv4.Assign(links[1]);

    ipv4.SetBase("10.140.3.0", "255.255.255.0");
    ipv4.Assign(links[2]);

    ipv4.SetBase("10.140.11.0", "255.255.255.0");
    ipv4.Assign(links[3]);

    ipv4.SetBase("10.140.12.0", "255.255.255.0");
    ipv4.Assign(links[4]);

    ipv4.SetBase("10.140.13.0", "255.255.255.0");
    ipv4.Assign(links[5]);

    ipv4.SetBase("10.140.20.0", "255.255.255.0");
    Ipv4InterfaceContainer ifAggRx = ipv4.Assign(links[6]);

    const Ipv4Address receiverAddress = ifAggRx.GetAddress(1);

    OspfApp::MetricsAdjList metrics(nodes.GetN());
    SetSymmetricMetric(&metrics, senderIndex, r1Index, 10);
    SetSymmetricMetric(&metrics, senderIndex, r2Index, 10);
    SetSymmetricMetric(&metrics, senderIndex, r3Index, 10);
    SetSymmetricMetric(&metrics, r1Index, aggIndex, 10);
    SetSymmetricMetric(&metrics, r2Index, aggIndex, 10);
    SetSymmetricMetric(&metrics, r3Index, aggIndex, 10);
    SetSymmetricMetric(&metrics, aggIndex, receiverIndex, 10);

    OspfAppHelper ospfHelper;
    ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(5.0)));
    ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(10.0)));

    ApplicationContainer ospfApps = OspfApp::SetAllNodesMetrices(ospfHelper, nodes, &metrics);
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<OspfApp> app = FindOspf(nodes.Get(i));
        if (!app)
        {
            std::cerr << "失败：节点 " << i << " 上缺少 OSPF app" << std::endl;
            return 1;
        }
        app->SetArea(1);
    }

    ospfHelper.ConfigureInterfaceAreasFromPartitions(nodes);
    ospfApps.Start(Seconds(ospfStart));
    ospfApps.Stop(Seconds(simStop));

    std::vector<Ptr<OspfRsvpRouteProvider>> providers(nodes.GetN());
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(nodes.Get(i));
        provider->SetOspfApp(FindOspf(nodes.Get(i)));
        providers[i] = provider;
    }

    std::vector<Ptr<RsvpQosForwarder>> forwarders(nodes.GetN());

    for (uint32_t i : {senderIndex, r1Index, r2Index, r3Index, aggIndex})
    {
        Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();
        forwarder->SetAttribute("ListenPort", UintegerValue(forwarderPort));
        forwarder->SetAttribute("RemoteAddress",
                                AddressValue(InetSocketAddress(receiverAddress, receiverPort)));
        forwarder->SetAttribute("BestEffortRemotePort", UintegerValue(11000));
        forwarder->SetAttribute("ProtectedRemotePort", UintegerValue(receiverPort));
        forwarder->SetAttribute("OutputRate", DataRateValue(DataRate("5Mbps")));
        forwarder->SetAttribute("QueueLimitPackets", UintegerValue(500));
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
    mrReceiver->SetAttribute("WindowSize", UintegerValue(10000));
    nodes.Get(receiverIndex)->AddApplication(mrReceiver);
    mrReceiver->SetStartTime(Seconds(0.0));
    mrReceiver->SetStopTime(Seconds(simStop));

    /*
     * 注意：
     *
     * 这里故意不调用 client->SetRsvpApp(...)。
     *
     * 这样做是为了避免依赖 Resv 回传流程。
     * RsvpTaggedUdpClient 会根据 MrReplicaCount 直接生成 pathId=1/2/3 的 MR 副本。
     */
    Ptr<RsvpTaggedUdpClient> client = CreateObject<RsvpTaggedUdpClient>();
    client->SetAttribute("RemoteAddress",
                         AddressValue(InetSocketAddress(GetPrimaryAddress(nodes.Get(senderIndex)),
                                                        forwarderPort)));
    client->SetAttribute("RemotePort", UintegerValue(forwarderPort));
    client->SetAttribute("PacketSize", UintegerValue(200));
    client->SetAttribute("DataRate", DataRateValue(DataRate("200Kbps")));
    client->SetAttribute("SessionId", UintegerValue(baseSessionId));
    client->SetAttribute("IsReserved", BooleanValue(true));
    client->SetAttribute("EnableMrRsvp", BooleanValue(true));
    client->SetAttribute("MrGroupId", UintegerValue(mrGroupId));
    client->SetAttribute("MrReplicaCount", UintegerValue(requestedPathCount));
    nodes.Get(senderIndex)->AddApplication(client);
    client->SetStartTime(Seconds(clientStart));
    client->SetStopTime(Seconds(clientStop));

    bool buildOk = false;
    bool installMappingOk = false;
    MrPathInstallResult installResult;

    std::function<void()> tryBuildAndInstall;
    tryBuildAndInstall = [&]() {
        buildOk = providers[senderIndex]->BuildMrPaths(senderIndex,
                                                       receiverIndex,
                                                       requestedPathCount);

        if (!buildOk)
        {
            std::cout << "BuildMrPaths(src=" << senderIndex
                      << ", dst=" << receiverIndex
                      << ", maxPaths=" << requestedPathCount
                      << ") 在 " << Simulator::Now().GetSeconds()
                      << "s 尚未就绪，稍后重试..." << std::endl;

            if (Simulator::Now() + Seconds(1.0) < Seconds(clientStart))
            {
                Simulator::Schedule(Seconds(1.0), tryBuildAndInstall);
            }
            return;
        }

        installResult = InstallMrPathTableToForwarders(providers[senderIndex],
                                                       senderIndex,
                                                       receiverIndex,
                                                       baseSessionId,
                                                       mrGroupId,
                                                       requestedPathCount,
                                                       strictPathCount);

        installMappingOk = installResult.success;

        if (installResult.success)
        {
            /*
             * installer 已经注册了 MR pathId -> nextHopAddress。
             * 这里额外补充 child session 的非零预留带宽，使 protected token bucket
             * 能持续转发，而不是只消耗初始桶。
             */
            for (const auto& hop : installResult.installedHops)
            {
                if (hop.nodeId >= forwarders.size() || !forwarders[hop.nodeId])
                {
                    installMappingOk = false;
                    continue;
                }

                forwarders[hop.nodeId]->AddProtectedSession(hop.childSessionId,
                                                            perPathReservedBandwidthKbps);

                Ipv4Address installedNextHop;
                const bool found = forwarders[hop.nodeId]->LookupMrPathNextHop(mrGroupId,
                                                                               hop.pathId,
                                                                               installedNextHop);
                if (!found || installedNextHop != hop.nextHopAddress)
                {
                    installMappingOk = false;
                }
            }
        }
    };

    Simulator::Schedule(Seconds(installTime), tryBuildAndInstall);

    Simulator::Stop(Seconds(simStop));
    Simulator::Run();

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

    std::cout << "=== OSPF 辅助 MR-RSVP 冗余转发示例 ===" << std::endl;
    std::cout << "拓扑: 发送方 -> {r1,r2,r3} -> 汇聚节点 -> 接收方" << std::endl;
    std::cout << "接收方地址: " << receiverAddress << std::endl;
    std::cout << "MR 组 ID: " << mrGroupId << std::endl;
    std::cout << "基础会话 ID: " << baseSessionId << std::endl;
    std::cout << "请求路径数: " << requestedPathCount << std::endl;
    std::cout << "严格路径数: " << (strictPathCount ? "真" : "假") << std::endl;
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
                  << " 路径节点=" << PathNodesToString(pathNodes)
                  << std::endl;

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

    std::cout << "MR 转发安装:" << std::endl;
    std::cout << "  成功: " << (installResult.success ? "真" : "假") << std::endl;
    std::cout << "  原因: " << installResult.reason << std::endl;
    std::cout << "  请求路径数: " << installResult.requestedPathCount << std::endl;
    std::cout << "  已安装路径数: " << installResult.installedPathCount << std::endl;

    for (uint32_t pathId : installResult.installedPathIds)
    {
        auto it = installResult.childSessionIdByPathId.find(pathId);
        const uint32_t childSessionId =
            (it == installResult.childSessionIdByPathId.end()) ? 0 : it->second;

        std::cout << "  路径ID=" << pathId
                  << " 子会话ID=" << childSessionId
                  << std::endl;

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

    std::cout << "MR 流量统计:" << std::endl;
    std::cout << "  原始数据包发送: " << originalTx << std::endl;
    std::cout << "  副本数据包发送: " << replicaTx << std::endl;
    std::cout << "  总副本接收: " << totalRx << std::endl;
    std::cout << "  唯一数据包投递: " << uniqueRx << std::endl;
    std::cout << "  重复数据包抑制: " << duplicateRx << std::endl;
    std::cout << "  数据平面中丢失的副本数据包: " << replicaLoss << std::endl;
    std::cout << "  路径ID 1 副本接收: " << mrReceiver->GetPathRxCount(1) << std::endl;
    std::cout << "  路径ID 2 副本接收: " << mrReceiver->GetPathRxCount(2) << std::endl;
    std::cout << "  路径ID 3 副本接收: " << mrReceiver->GetPathRxCount(3) << std::endl;

    std::cout << std::fixed << std::setprecision(6);
    std::cout << "  数据包投递率 (唯一/原始): " << packetDeliveryRatio << std::endl;
    std::cout << "  副本开销 (副本/原始): " << replicaOverhead << std::endl;
    std::cout << "  重复抑制率 (重复/总接收): " << duplicateSuppressionRatio << std::endl;
    std::cout << "  数据平面副本丢失率 (副本丢失/副本发送): "
              << dataPlaneReplicaLossRatio << std::endl;
    std::cout << std::defaultfloat;

    const bool cond1 = buildOk;
    const bool cond2 = installResult.success;
    const bool cond3 = installResult.installedPathCount == requestedPathCount;
    const bool cond4 = installMappingOk;
    const bool cond5 = originalTx > 0;
    const bool cond6 = replicaTx == originalTx * requestedPathCount;
    const bool cond7 = packetDeliveryRatio >= 0.95;
    const bool cond8 = duplicateRx > 0;
    const bool cond9 = mrReceiver->GetPathRxCount(1) > 0;
    const bool cond10 = requestedPathCount < 2 || mrReceiver->GetPathRxCount(2) > 0;
    const bool cond11 = requestedPathCount < 3 || mrReceiver->GetPathRxCount(3) > 0;

    const bool pass = cond1 && cond2 && cond3 && cond4 && cond5 && cond6 &&
                      cond7 && cond8 && cond9 && cond10 && cond11;

    std::cout << "PASS 条件1  BuildMrPaths 成功: "
              << (cond1 ? "true" : "false") << std::endl;
    std::cout << "PASS 条件2  installer 成功: "
              << (cond2 ? "true" : "false") << std::endl;
    std::cout << "PASS 条件3  已安装路径数 == 请求路径数: "
              << (cond3 ? "true" : "false") << std::endl;
    std::cout << "PASS 条件4  转发器映射验证通过: "
              << (cond4 ? "true" : "false") << std::endl;
    std::cout << "PASS 条件5  原始发送包数 > 0: "
              << (cond5 ? "true" : "false") << std::endl;
    std::cout << "PASS 条件6  副本发送数 == 原始包数 * 请求路径数: "
              << (cond6 ? "true" : "false") << std::endl;
    std::cout << "PASS 条件7  数据包投递率 >= 0.95: "
              << (cond7 ? "true" : "false") << std::endl;
    std::cout << "PASS 条件8  发生重复副本抑制: "
              << (cond8 ? "true" : "false") << std::endl;
    std::cout << "PASS 条件9  pathId=1 有副本到达: "
              << (cond9 ? "true" : "false") << std::endl;
    std::cout << "PASS 条件10 pathId=2 有副本到达（如果请求）: "
              << (cond10 ? "true" : "false") << std::endl;
    std::cout << "PASS 条件11 pathId=3 有副本到达（如果请求）: "
              << (cond11 ? "true" : "false") << std::endl;

    std::cout << (pass ? "PASS" : "FAIL") << std::endl;

    Simulator::Destroy();
    return pass ? 0 : 1;
}