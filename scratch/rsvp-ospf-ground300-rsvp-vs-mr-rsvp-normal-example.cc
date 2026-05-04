/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-ospf-ground300-rsvp-vs-mr-rsvp-normal-example.cc
 * \brief Ground300 OSPF 场景下单路径 RSVP 与 MR-RSVP 正常发包统计对比实验。
 *
 * 实验目标：
 * - 复用 15 x 20 = 300 节点 Ground 拓扑：若干行水平环 + 所有列垂直环；
 * - 通过 horizontalRows 显式控制拓扑水平环行数，默认连接第 1、2、3 行水平环；
 * - 通过 mrScenarioMode 明确选择三类 MR-RSVP 控制/数据面语义：稀疏真实降级、严格真实三路径、伪三路径管线验证；
 * - mrScenarioMode 不隐式改动拓扑；拓扑只由 horizontalRows 决定；
 * - 安装自定义 OSPF，并使用 OspfRsvpRouteProvider 为 RSVP/MR-RSVP 与 forwarder 提供路径信息；
 * - 本实验只发送保障业务流；
 * - RSVP 模式：建立单路径 RSVP reservation，每个 original packet 只发送 1 份；
 * - MR-RSVP 模式：建立基础 RSVP reservation 后，由 RsvpApp 基于 OSPF MR path table 自动安装
 *   MR forwarding state，每个 original packet 按已安装 pathId 复制多份发送；
 * - 接收端在 MR-RSVP 模式下按 RsvpFlowTag 的 mrGroupId + mrSequence 去重；
 * - 输出 RSVP 单路径收发统计，以及 MR-RSVP 的 original/replica/unique/duplicate 统计。
 *
 * 语义边界：
 * - 本例程比较正常无拥塞发送条件，以及可选主路径链路故障条件下的数据面统计；
 * - 本例程不是 no-RSVP baseline；
 * - 主路径链路故障通过在链路两端 NetDevice 上安装 RateErrorModel(rate=1.0) 模拟；
 * - 本例程不验证拥塞条件下的 QoS 抢占或带宽保障能力；
 * - RsvpQosForwarder 只作为应用层 hop-by-hop 转发原型使用，OutputRate 默认设为 100Mbps。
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
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-mr-udp-receiver.h"
#include "ns3/rsvp-qos-forwarder.h"
#include "ns3/rsvp-tagged-udp-client.h"
#include "ns3/rsvp-tagged-udp-server.h"

#include <algorithm>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE("RsvpOspfGround300RsvpVsMrRsvpNormalExample");

namespace
{

const uint32_t GRID_HEIGHT = 15;
const uint32_t GRID_WIDTH = 20;
const uint32_t NODE_COUNT = GRID_HEIGHT * GRID_WIDTH;

using MetricsAdjList = OspfApp::MetricsAdjList;
using AddressToNodeMap = std::map<uint32_t, uint32_t>;

struct PathTraceResult
{
    bool found = false;
    std::vector<uint32_t> pathNodes;
};

struct SingleRsvpStats
{
    uint64_t txPackets = 0;
    uint64_t rxPackets = 0;
    uint64_t lostPackets = 0;
    uint64_t unexpectedPackets = 0;
    uint64_t totalServerPackets = 0;
    double lossRate = 0.0;
    double pdr = 0.0;
    double txThroughputKbps = 0.0;
    double rxThroughputKbps = 0.0;
};

struct MrRsvpStats
{
    uint64_t originalTxPackets = 0;
    uint64_t replicaTxPackets = 0;
    uint64_t totalReplicaRxPackets = 0;
    uint64_t uniqueRxPackets = 0;
    uint64_t duplicateRxPackets = 0;
    uint64_t lostOriginalPackets = 0;
    uint64_t replicaLostPackets = 0;
    double uniquePdr = 0.0;
    double replicaOverhead = 0.0;
    double duplicateSuppressionRatio = 0.0;
    double replicaLossRatio = 0.0;
};

struct LinkRecord
{
    uint32_t nodeA = UINT32_MAX;
    uint32_t nodeB = UINT32_MAX;
    Ptr<NetDevice> devA;
    Ptr<NetDevice> devB;
};

using LinkRecordMap = std::map<std::pair<uint32_t, uint32_t>, LinkRecord>;

std::pair<uint32_t, uint32_t>
MakeLinkKey(uint32_t a, uint32_t b)
{
    if (a <= b)
    {
        return std::make_pair(a, b);
    }
    return std::make_pair(b, a);
}

void
RecordLink(LinkRecordMap* linkRecords, uint32_t a, uint32_t b, const NetDeviceContainer& link)
{
    if (!linkRecords || link.GetN() < 2)
    {
        return;
    }

    LinkRecord record;
    record.nodeA = a;
    record.nodeB = b;
    record.devA = link.Get(0);
    record.devB = link.Get(1);
    (*linkRecords)[MakeLinkKey(a, b)] = record;
}

bool
GetIpv4InterfaceIndexForDevice(Ptr<Node> node, Ptr<NetDevice> device, uint32_t& ifIndexOut)
{
    ifIndexOut = RsvpApp::RSVP_INVALID_INTERFACE;
    if (!node || !device)
    {
        return false;
    }

    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    if (!ipv4)
    {
        return false;
    }

    const int32_t ifIndex = ipv4->GetInterfaceForDevice(device);
    if (ifIndex < 0)
    {
        return false;
    }

    ifIndexOut = static_cast<uint32_t>(ifIndex);
    return true;
}

bool
SetLinkDownByReceiveErrorModel(Ptr<NetDevice> device)
{
    if (!device)
    {
        return false;
    }

    Ptr<RateErrorModel> errorModel = CreateObject<RateErrorModel>();
    errorModel->SetRate(1.0);
    device->SetAttribute("ReceiveErrorModel", PointerValue(errorModel));
    return true;
}

Ptr<OspfApp>
FindOspfApp(Ptr<Node> node)
{
    if (!node)
    {
        return nullptr;
    }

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
GetFirstNonLoopbackAddress(Ptr<Node> node)
{
    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    if (!ipv4)
    {
        return Ipv4Address::GetAny();
    }

    for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
    {
        for (uint32_t addrIndex = 0; addrIndex < ipv4->GetNAddresses(ifIndex); ++addrIndex)
        {
            const Ipv4Address addr = ipv4->GetAddress(ifIndex, addrIndex).GetLocal();
            if (addr != Ipv4Address::GetAny() && addr != Ipv4Address("127.0.0.1"))
            {
                return addr;
            }
        }
    }

    return Ipv4Address::GetAny();
}

AddressToNodeMap
BuildAddressToNodeMap(const NodeContainer& nodes)
{
    AddressToNodeMap result;

    for (uint32_t nodeId = 0; nodeId < nodes.GetN(); ++nodeId)
    {
        Ptr<Ipv4> ipv4 = nodes.Get(nodeId)->GetObject<Ipv4>();
        if (!ipv4)
        {
            continue;
        }

        for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
        {
            for (uint32_t addrIndex = 0; addrIndex < ipv4->GetNAddresses(ifIndex); ++addrIndex)
            {
                const Ipv4Address addr = ipv4->GetAddress(ifIndex, addrIndex).GetLocal();
                if (addr != Ipv4Address::GetAny() && addr != Ipv4Address("127.0.0.1"))
                {
                    result[addr.Get()] = nodeId;
                }
            }
        }
    }

    return result;
}

bool
IsValidNextHop(Ipv4Address addr)
{
    return addr != Ipv4Address::GetAny() && addr != Ipv4Address("0.0.0.0") &&
           addr != Ipv4Address("127.0.0.1") && addr != Ipv4Address::GetBroadcast();
}

uint32_t
LookupNodeIdForAddress(Ipv4Address addr, const AddressToNodeMap& addrToNode)
{
    auto it = addrToNode.find(addr.Get());
    if (it == addrToNode.end())
    {
        return UINT32_MAX;
    }
    return it->second;
}

std::string
PathToString(const std::vector<uint32_t>& path)
{
    if (path.empty())
    {
        return "<empty>";
    }

    std::ostringstream oss;
    for (uint32_t i = 0; i < path.size(); ++i)
    {
        if (i > 0)
        {
            oss << " -> ";
        }
        oss << path[i];
    }
    return oss.str();
}

std::string
PathIdsToString(const std::vector<uint32_t>& pathIds)
{
    if (pathIds.empty())
    {
        return "<empty>";
    }

    std::ostringstream oss;
    for (uint32_t i = 0; i < pathIds.size(); ++i)
    {
        if (i > 0)
        {
            oss << ",";
        }
        oss << pathIds[i];
    }
    return oss.str();
}

PathTraceResult
TraceOspfPath(const std::vector<Ptr<OspfRsvpRouteProvider>>& providers,
              uint32_t senderIndex,
              uint32_t receiverIndex,
              Ipv4Address receiverAddress,
              const AddressToNodeMap& addrToNode,
              uint32_t maxHops)
{
    PathTraceResult result;

    uint32_t current = senderIndex;
    std::set<uint32_t> visited;

    for (uint32_t hop = 0; hop < maxHops; ++hop)
    {
        result.pathNodes.push_back(current);

        if (current == receiverIndex)
        {
            result.found = true;
            return result;
        }

        if (current >= providers.size() || !providers[current])
        {
            return result;
        }

        if (visited.count(current) != 0)
        {
            return result;
        }
        visited.insert(current);

        const auto route = providers[current]->Lookup(receiverAddress);
        if (!route.found || !IsValidNextHop(route.nextHop))
        {
            return result;
        }

        const uint32_t nextNode = LookupNodeIdForAddress(route.nextHop, addrToNode);
        if (nextNode == UINT32_MAX)
        {
            return result;
        }

        current = nextNode;
    }

    return result;
}

std::set<uint32_t>
BuildPathRouterSet(const std::vector<uint32_t>& pathNodes,
                   uint32_t senderIndex,
                   uint32_t receiverIndex)
{
    std::set<uint32_t> routers;
    for (uint32_t nodeId : pathNodes)
    {
        if (nodeId != senderIndex && nodeId != receiverIndex)
        {
            routers.insert(nodeId);
        }
    }
    return routers;
}

double
Ratio(uint64_t numerator, uint64_t denominator)
{
    if (denominator == 0)
    {
        return 0.0;
    }
    return static_cast<double>(numerator) / static_cast<double>(denominator);
}

double
KbpsFromPackets(uint64_t packets, uint32_t packetSize, double durationSec)
{
    if (durationSec <= 0.0)
    {
        return 0.0;
    }
    return static_cast<double>(packets) * static_cast<double>(packetSize) * 8.0 / durationSec / 1000.0;
}

uint32_t
MakeMrChildSessionId(uint32_t baseSessionId, uint32_t pathId)
{
    // 与 RsvpApp / RsvpMrPathInstaller 内部规则保持一致。
    return baseSessionId * 100u + pathId;
}

uint32_t
ClampHorizontalRows(uint32_t horizontalRows)
{
    return std::max<uint32_t>(1u, std::min<uint32_t>(horizontalRows, GRID_HEIGHT));
}

void
BuildGround300Topology(NodeContainer& nodes,
                        PointToPointHelper& p2p,
                        NetDeviceContainer& devices,
                        MetricsAdjList& metrics,
                        uint16_t defaultMetric,
                        uint32_t horizontalRows,
                        LinkRecordMap* linkRecords)
{
    // 1) 前 horizontalRows 行分别建立水平环。
    //    horizontalRows=1 表示只连接第 1 行；
    //    horizontalRows=3 表示连接第 1、2、3 行，是本例程默认初始拓扑；
    //    horizontalRows=15 表示所有行都有水平环。
    // 2) 所有列始终建立垂直环。
    // 3) mrScenarioMode 不会隐式改动这里的拓扑；拓扑只由 horizontalRows 控制。
    const uint32_t rows = ClampHorizontalRows(horizontalRows);

    for (uint32_t row = 0; row < rows; ++row)
    {
        for (uint32_t col = 0; col < GRID_WIDTH; ++col)
        {
            const uint32_t i = row * GRID_WIDTH + col;
            const uint32_t j = row * GRID_WIDTH + ((col + 1) % GRID_WIDTH);
            NetDeviceContainer link = p2p.Install(nodes.Get(i), nodes.Get(j));
            devices.Add(link);
            RecordLink(linkRecords, i, j, link);
            SetSymmetricMetric(&metrics, i, j, defaultMetric);
        }
    }

    for (uint32_t row = 0; row < GRID_HEIGHT; ++row)
    {
        for (uint32_t col = 0; col < GRID_WIDTH; ++col)
        {
            const uint32_t i = row * GRID_WIDTH + col;
            const uint32_t j = ((row + 1) % GRID_HEIGHT) * GRID_WIDTH + col;
            NetDeviceContainer link = p2p.Install(nodes.Get(i), nodes.Get(j));
            devices.Add(link);
            RecordLink(linkRecords, i, j, link);
            SetSymmetricMetric(&metrics, i, j, defaultMetric);
        }
    }
}

std::string
DescribeMrScenarioMode(const std::string& mode)
{
    if (mode == "sparse-degrade")
    {
        return "稀疏真实降级：strict=false min=1 padding=false；拓扑由 horizontalRows 显式决定，真实可用路径不足 3 条时可降级运行";
    }
    if (mode == "enhanced-real-3path")
    {
        return "严格真实三路径：strict=true min=3 padding=false；不修改拓扑，找不到 3 条真实路径则 FAIL";
    }
    if (mode == "sparse-synthetic-3path")
    {
        return "伪三路径管线验证：strict=true min=3 padding=true；拓扑由 horizontalRows 显式决定，只验证固定 3 个 pathId 管线，不证明真实冗余";
    }
    return "custom：使用命令行提供的 horizontalRows / strict / min / padding 参数";
}

void
AssignPointToPointAddresses(NetDeviceContainer& devices)
{
    Ipv4AddressHelper ipv4;
    ipv4.SetBase(Ipv4Address("10.210.0.0"), Ipv4Mask("255.255.255.252"));

    for (uint32_t i = 0; i + 1 < devices.GetN(); i += 2)
    {
        NetDeviceContainer link;
        link.Add(devices.Get(i));
        link.Add(devices.Get(i + 1));
        ipv4.Assign(link);
        ipv4.NewNetwork();
    }
}

void
PrintCheck(bool cond, const std::string& message)
{
    std::cout << (cond ? "PASS: " : "FAIL: ") << message << std::endl;
}

void
SupplementMrChildReservations(const std::vector<Ptr<RsvpQosForwarder>>& forwarders,
                               Ptr<OspfRsvpRouteProvider> senderProvider,
                               uint32_t senderIndex,
                               uint32_t receiverIndex,
                               uint32_t baseSessionId,
                               uint32_t mrPathCount,
                               uint32_t perPathReservedBandwidthKbps,
                               std::vector<uint32_t>& establishedPathIds,
                               uint32_t& supplementedHopCount)
{
    supplementedHopCount = 0;

    if (!senderProvider)
    {
        return;
    }

    for (uint32_t pathId : establishedPathIds)
    {
        if (pathId == 0 || pathId > mrPathCount)
        {
            continue;
        }

        const uint32_t childSessionId = MakeMrChildSessionId(baseSessionId, pathId);
        const auto entries = senderProvider->GetMrPathEntries(senderIndex, receiverIndex, pathId);
        for (const auto& entry : entries)
        {
            if (entry.currentNodeId >= forwarders.size() || !forwarders[entry.currentNodeId])
            {
                continue;
            }

            // RsvpMrPathInstaller 会安装 child session，但默认带宽为 0。
            // 本实验只验证正常发包统计，因此在已安装路径的 forwarder 上补充非零预留带宽，
            // 避免 token bucket 成为隐含限速点。
            forwarders[entry.currentNodeId]->AddProtectedSession(childSessionId,
                                                                 perPathReservedBandwidthKbps);
            ++supplementedHopCount;
        }
    }
}

} // namespace

int
main(int argc, char* argv[])
{
    std::string experimentMode = "rsvp"; // rsvp | mr-rsvp
    std::string mrScenarioMode = "custom";
    uint32_t horizontalRows = 3; // 自定义默认初始拓扑：连接第 1、2、3 行水平环

    uint32_t senderIndex = 0;
    uint32_t receiverIndex = 299;
    uint32_t baseSessionId = 1;
    uint32_t mrGroupId = 1;
    uint32_t mrPathCount = 3;
    uint32_t mrMinActivePaths = 3;
    bool mrStrictPathCount = true;
    bool padMissingMrPathsWithPrimary = false;

    uint32_t protectedOfferedKbps = 500;
    uint32_t reservedBandwidthKbps = 500;
    uint32_t routerCapacityKbps = 100000;
    uint32_t forwarderOutputRateMbps = 100;
    uint32_t packetSize = 1000;

    uint16_t forwarderListenPort = 10000;
    uint16_t protectedSinkPort = 11001;

    double ospfStart = 1.0;
    double rsvpStart = 22.0;
    double routeCheckTime = 25.0;
    double firstPathTime = 27.0;
    double secondPathTime = 29.0;
    double reservationCheckTime = 34.0;
    double dataStart = 36.0;
    double dataStop = 46.0;
    double dataSnapshotTime = 48.0;
    double tearTime = 52.0;
    double teardownCheckTime = 58.0;
    double stopTime = 62.0;

    bool enablePrimaryPathFailure = false;
    double primaryPathFailureTime = 41.0;
    uint32_t primaryPathFailureHopIndex = 0;
    // MR 模式下，RsvpApp::SendPathTear(baseSessionId) 会优先按已安装
    // MR child session/pathId 发送 PathTear 并清理 MR forwarding state，然后 return。
    // 因此同一次调用不会继续执行 base RSVP PathTear 分支，也就不会立刻
    // 清除 sender 侧 base established reservation。
    //
    // 本例程采用两步清理：
    // 1) 可选：receiver 先发送 base ResvTear，尽量按 RSVP 反向释放 reservation；
    // 2) sender 在 MR child PathTear 后，再补发一次 base PathTear。第二次调用时
    //    MR path set 已被第一次调用清空，会落入 base PathTear 分支并清理 sender base reservation。
    double mrBaseResvTearLeadTime = 1.0;
    double mrBasePathTearFollowupDelay = 0.2;

    bool useColumnAreas = true;
    bool enablePcap = false;
    bool verbose = true;
    bool dumpMrPaths = true;
    bool enableSendJitter = true;
    double sendJitterFraction = 0.05;

    CommandLine cmd(__FILE__);
    cmd.AddValue("experimentMode", "实验模式：rsvp 或 mr-rsvp", experimentMode);
    cmd.AddValue("mrScenarioMode",
                 "MR 场景预设：custom、sparse-degrade、enhanced-real-3path、sparse-synthetic-3path",
                 mrScenarioMode);
    cmd.AddValue("horizontalRows",
                 "水平环连接行数；默认 3。mrScenarioMode 不会覆盖该值，拓扑只由本参数控制",
                 horizontalRows);
    cmd.AddValue("senderIndex", "保障业务发送节点编号", senderIndex);
    cmd.AddValue("receiverIndex", "保障业务接收节点编号", receiverIndex);
    cmd.AddValue("baseSessionId", "基础 RSVP 会话 ID", baseSessionId);
    cmd.AddValue("mrGroupId", "MR-RSVP 组 ID", mrGroupId);
    cmd.AddValue("mrPathCount", "MR-RSVP 请求路径数量，通常为 3", mrPathCount);
    cmd.AddValue("mrMinActivePaths", "MR-RSVP 最少活动路径数量", mrMinActivePaths);
    cmd.AddValue("mrStrictPathCount", "true=必须安装满 mrPathCount 条路径", mrStrictPathCount);
    cmd.AddValue("padMissingMrPathsWithPrimary",
                 "true=不足的 MR 路径用主路径合成补齐；默认 false，避免掩盖路径不足",
                 padMissingMrPathsWithPrimary);
    cmd.AddValue("protectedOfferedKbps", "保障业务 original traffic 负载 Kbps", protectedOfferedKbps);
    cmd.AddValue("reservedBandwidthKbps", "RSVP/MR-RSVP 每条路径预留带宽 Kbps", reservedBandwidthKbps);
    cmd.AddValue("routerCapacityKbps", "RSVP 路由器简化容量 Kbps", routerCapacityKbps);
    cmd.AddValue("forwarderOutputRateMbps", "RsvpQosForwarder 输出速率 Mbps", forwarderOutputRateMbps);
    cmd.AddValue("packetSize", "UDP 负载大小 byte", packetSize);
    cmd.AddValue("forwarderListenPort", "RsvpQosForwarder 监听端口", forwarderListenPort);
    cmd.AddValue("protectedSinkPort", "保障业务接收端口", protectedSinkPort);
    cmd.AddValue("ospfStart", "OSPF 应用启动时间", ospfStart);
    cmd.AddValue("rsvpStart", "RSVP 应用/转发器启动时间", rsvpStart);
    cmd.AddValue("routeCheckTime", "OSPF 路由检查时间", routeCheckTime);
    cmd.AddValue("firstPathTime", "第一次 RSVP Path 时间", firstPathTime);
    cmd.AddValue("secondPathTime", "第二次 RSVP Path 重试时间", secondPathTime);
    cmd.AddValue("reservationCheckTime", "RSVP/MR-RSVP 预留检查时间", reservationCheckTime);
    cmd.AddValue("dataStart", "业务流开始时间", dataStart);
    cmd.AddValue("dataStop", "业务流停止时间", dataStop);
    cmd.AddValue("dataSnapshotTime", "业务统计快照时间", dataSnapshotTime);
    cmd.AddValue("tearTime", "RSVP PathTear 时间", tearTime);
    cmd.AddValue("teardownCheckTime", "拆除清理检查时间", teardownCheckTime);
    cmd.AddValue("stopTime", "仿真停止时间", stopTime);
    cmd.AddValue("enablePrimaryPathFailure",
                 "true=在业务窗口中断开主路径上的一条链路，用于对比 RSVP 与 MR-RSVP 的故障场景",
                 enablePrimaryPathFailure);
    cmd.AddValue("primaryPathFailureTime",
                 "主路径链路断开时间，单位秒；建议位于 dataStart 和 dataStop 之间",
                 primaryPathFailureTime);
    cmd.AddValue("primaryPathFailureHopIndex",
                 "主路径断链位置索引；0 表示断开 primaryPath[0] -> primaryPath[1]",
                 primaryPathFailureHopIndex);
    cmd.AddValue("mrBaseResvTearLeadTime",
                 "MR 模式下 receiver 在 PathTear 前提前发送 base ResvTear 的时间差，单位秒",
                 mrBaseResvTearLeadTime);
    cmd.AddValue("mrBasePathTearFollowupDelay",
                 "MR 模式下 sender 首次 MR child PathTear 后补发 base PathTear 的延迟，单位秒",
                 mrBasePathTearFollowupDelay);
    cmd.AddValue("useColumnAreas", "true=按列划分 OSPF area；false=单一区域", useColumnAreas);
    cmd.AddValue("enablePcap", "是否输出抓包文件 pcap", enablePcap);
    cmd.AddValue("verbose", "是否打印详细日志", verbose);
    cmd.AddValue("dumpMrPaths", "MR-RSVP 模式下是否输出 OSPF MR 路径表", dumpMrPaths);
    cmd.AddValue("enableSendJitter", "true=发送端对发包间隔加入轻微随机抖动", enableSendJitter);
    cmd.AddValue("sendJitterFraction", "发送端发包间隔抖动比例", sendJitterFraction);
    cmd.Parse(argc, argv);

    if (mrScenarioMode == "sparse-degrade")
    {
        // 只设置 MR 控制/数据面语义，不隐式修改 horizontalRows。
        // 需要稀疏拓扑时，请显式传入 --horizontalRows=1。
        mrPathCount = 3;
        mrMinActivePaths = 1;
        mrStrictPathCount = false;
        padMissingMrPathsWithPrimary = false;
    }
    else if (mrScenarioMode == "enhanced-real-3path")
    {
        // 严格要求安装 3 条真实路径；不通过场景预设修改拓扑。
        // 如果当前 horizontalRows 下找不到 3 条真实路径，最后应 FAIL。
        mrPathCount = 3;
        mrMinActivePaths = 3;
        mrStrictPathCount = true;
        padMissingMrPathsWithPrimary = false;
    }
    else if (mrScenarioMode == "sparse-synthetic-3path")
    {
        // 只设置固定 3 pathId 管线验证语义，不隐式修改 horizontalRows。
        // 需要稀疏拓扑时，请显式传入 --horizontalRows=1。
        mrPathCount = 3;
        mrMinActivePaths = 3;
        mrStrictPathCount = true;
        padMissingMrPathsWithPrimary = true;
    }
    else if (mrScenarioMode != "custom")
    {
        std::cerr << "mrScenarioMode 必须为 custom、sparse-degrade、enhanced-real-3path 或 sparse-synthetic-3path"
                  << std::endl;
        return 1;
    }

    horizontalRows = ClampHorizontalRows(horizontalRows);

    const bool enableMrRsvp = (experimentMode == "mr-rsvp" || experimentMode == "mr" ||
                               experimentMode == "mrrsvp");
    const bool singleRsvpMode = (experimentMode == "rsvp" || experimentMode == "single-rsvp");

    if (!enableMrRsvp && !singleRsvpMode)
    {
        std::cerr << "experimentMode 必须为 rsvp 或 mr-rsvp" << std::endl;
        return 1;
    }
    if (senderIndex >= NODE_COUNT || receiverIndex >= NODE_COUNT || senderIndex == receiverIndex)
    {
        std::cerr << "无效的发送端/接收端编号(senderIndex/receiverIndex)" << std::endl;
        return 1;
    }
    if (mrPathCount < 1 || mrPathCount > 3)
    {
        std::cerr << "mrPathCount 必须在 [1,3] 范围内" << std::endl;
        return 1;
    }
    if (mrMinActivePaths < 1 || mrMinActivePaths > mrPathCount)
    {
        std::cerr << "mrMinActivePaths 必须在 [1,mrPathCount] 范围内" << std::endl;
        return 1;
    }
    if (mrBaseResvTearLeadTime < 0.0)
    {
        std::cerr << "mrBaseResvTearLeadTime 必须大于等于 0" << std::endl;
        return 1;
    }
    if (mrBasePathTearFollowupDelay < 0.0)
    {
        std::cerr << "mrBasePathTearFollowupDelay 必须大于等于 0" << std::endl;
        return 1;
    }
    if (!(ospfStart < rsvpStart && rsvpStart < routeCheckTime && routeCheckTime < firstPathTime &&
          firstPathTime < reservationCheckTime && reservationCheckTime < dataStart &&
          dataStart < dataStop && dataStop < dataSnapshotTime && dataSnapshotTime < tearTime &&
          tearTime < teardownCheckTime && teardownCheckTime < stopTime))
    {
        std::cerr << "时间线无效，请保持 OSPF、RSVP、路由检查、数据传输、拆除和检查的先后顺序。"
                  << std::endl;
        return 1;
    }
    if (enableMrRsvp && tearTime + mrBasePathTearFollowupDelay >= teardownCheckTime)
    {
        std::cerr << "MR 模式下 tearTime + mrBasePathTearFollowupDelay 必须早于 teardownCheckTime"
                  << std::endl;
        return 1;
    }
    if (enablePrimaryPathFailure &&
        !(routeCheckTime < primaryPathFailureTime && primaryPathFailureTime < teardownCheckTime))
    {
        std::cerr << "enablePrimaryPathFailure=true 时，primaryPathFailureTime 必须晚于 routeCheckTime 且早于 teardownCheckTime"
                  << std::endl;
        return 1;
    }

    const double dataDuration = dataStop - dataStart;

    std::cout << "=== Ground300 OSPF 单路径 RSVP 与 MR-RSVP 正常发包统计实验 ===" << std::endl;
    std::cout << "运行模式(mode): " << (enableMrRsvp ? "MR-RSVP 多路径复制" : "单路径 RSVP") << std::endl;
    std::cout << "MR场景预设(mrScenarioMode): " << mrScenarioMode << std::endl;
    std::cout << "MR场景语义: " << DescribeMrScenarioMode(mrScenarioMode) << std::endl;
    std::cout << "拓扑: 15 x 20 = 300，前 " << horizontalRows
              << " 行水平环 + 所有列垂直环" << std::endl;
    std::cout << "发送端节点编号(senderIndex): " << senderIndex
              << " 接收端节点编号(receiverIndex): " << receiverIndex << std::endl;
    std::cout << "业务流: 仅发送受 RSVP/MR-RSVP 保护的业务流" << std::endl;
    std::cout << "主路径链路故障(enablePrimaryPathFailure): "
              << (enablePrimaryPathFailure ? "true" : "false");
    if (enablePrimaryPathFailure)
    {
        std::cout << " 故障时间(primaryPathFailureTime): " << primaryPathFailureTime
                  << "s 故障跳序号(primaryPathFailureHopIndex): " << primaryPathFailureHopIndex;
    }
    std::cout << std::endl;
    std::cout << "保障业务原始负载(protectedOfferedKbps): " << protectedOfferedKbps
              << " Kbps 每条路径预留带宽(reservedBandwidthKbps): " << reservedBandwidthKbps
              << " Kbps 转发器输出速率(forwarderOutputRateMbps): " << forwarderOutputRateMbps << " Mbps" << std::endl;
    if (enableMrRsvp)
    {
        std::cout << "MR目标路径数(mrPathCount): " << mrPathCount
                  << " 最少有效路径数(mrMinActivePaths): " << mrMinActivePaths
                  << " 是否严格要求目标路径数(mrStrictPathCount): " << (mrStrictPathCount ? "true" : "false")
                  << " 是否用主路径补齐缺失路径(padMissingMrPathsWithPrimary): "
                  << (padMissingMrPathsWithPrimary ? "true" : "false")
                  << " 水平环行数(horizontalRows): " << horizontalRows << std::endl;
    }

    NodeContainer nodes;
    nodes.Create(NODE_COUNT);

    InternetStackHelper internet;
    internet.Install(nodes);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue("100Mbps"));
    p2p.SetChannelAttribute("Delay", StringValue("10ms"));

    NetDeviceContainer devices;
    MetricsAdjList metrics(nodes.GetN());
    LinkRecordMap linkRecords;
    BuildGround300Topology(nodes, p2p, devices, metrics, 100, horizontalRows, &linkRecords);
    AssignPointToPointAddresses(devices);

    if (enablePcap)
    {
        p2p.EnablePcapAll("rsvp-ospf-ground300-rsvp-vs-mr-rsvp-normal");
    }

    const Ipv4Address receiverAddress = GetFirstNonLoopbackAddress(nodes.Get(receiverIndex));
    const Ipv4Address senderAddress = GetFirstNonLoopbackAddress(nodes.Get(senderIndex));
    if (receiverAddress == Ipv4Address::GetAny() || senderAddress == Ipv4Address::GetAny())
    {
        std::cerr << "无法获取发送端或接收端 IPv4 地址" << std::endl;
        return 1;
    }

    std::cout << "发送端 IPv4 地址: " << senderAddress << std::endl;
    std::cout << "接收端 IPv4 地址: " << receiverAddress << std::endl;

    const AddressToNodeMap addrToNode = BuildAddressToNodeMap(nodes);

    // ---------- OSPF ----------
    OspfAppHelper ospfHelper;
    ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(5.0)));
    ospfHelper.SetAttribute("HelloAddress", Ipv4AddressValue(Ipv4Address("224.0.0.5")));
    ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(15.0)));
    ospfHelper.SetAttribute("LSUInterval", TimeValue(Seconds(2.5)));

    ApplicationContainer ospfApps = OspfApp::SetAllNodesMetrices(ospfHelper, nodes, &metrics);
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<OspfApp> app = FindOspfApp(nodes.Get(i));
        if (!app)
        {
            std::cerr << "节点 " << i << " 缺少 OspfApp" << std::endl;
            return 1;
        }
        app->SetArea(useColumnAreas ? (i % GRID_WIDTH + 1) : 1);
    }

    ospfHelper.ConfigureInterfaceAreasFromPartitions(nodes);
    ospfApps.Start(Seconds(ospfStart));
    ospfApps.Stop(Seconds(stopTime));

    // ---------- RSVP app + OSPF route provider ----------
    std::vector<Ptr<RsvpApp>> rsvpApps(nodes.GetN());
    std::vector<Ptr<OspfRsvpRouteProvider>> providers(nodes.GetN());
    ApplicationContainer rsvpContainer;

    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(nodes.Get(i));
        provider->SetOspfApp(FindOspfApp(nodes.Get(i)));
        providers[i] = provider;

        Ptr<RsvpApp> app = CreateObject<RsvpApp>();
        app->SetSessionId(baseSessionId);
        app->SetReceiverAddress(receiverAddress);
        app->SetAttribute("PathRefreshInterval", TimeValue(Seconds(2.0)));
        app->SetAttribute("SoftStateCheckInterval", TimeValue(Seconds(1.0)));
        app->SetAttribute("SoftStateTimeout", TimeValue(Seconds(8.0)));
        app->SetEnableMrRsvp(enableMrRsvp);
        app->SetMrGroupId(mrGroupId);
        app->SetMrTargetPathCount(mrPathCount);
        app->SetMrMinActivePaths(mrMinActivePaths);
        app->SetMrStrictPathCount(mrStrictPathCount);
        app->SetPadMissingMrPathsWithPrimary(padMissingMrPathsWithPrimary);
        app->SetRouteProvider(provider);

        if (i == senderIndex)
        {
            app->SetRole(RsvpApp::SENDER);
        }
        else if (i == receiverIndex)
        {
            app->SetRole(RsvpApp::RECEIVER);
            app->SetRequestedBandwidth(reservedBandwidthKbps);
        }
        else
        {
            app->SetRole(RsvpApp::ROUTER);
            app->SetTotalCapacity(routerCapacityKbps);
        }

        Ptr<Ipv4> ipv4 = nodes.Get(i)->GetObject<Ipv4>();
        if (ipv4)
        {
            for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
            {
                app->SetInterfaceCapacity(ifIndex, routerCapacityKbps);
            }
        }

        nodes.Get(i)->AddApplication(app);
        rsvpContainer.Add(app);
        rsvpApps[i] = app;
    }

    rsvpContainer.Start(Seconds(rsvpStart));
    rsvpContainer.Stop(Seconds(stopTime));

    // ---------- RsvpQosForwarder ----------
    std::vector<Ptr<RsvpQosForwarder>> forwarders(nodes.GetN());
    ApplicationContainer forwarderApps;

    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        if (i == receiverIndex)
        {
            continue;
        }

        Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();
        forwarder->SetAttribute("ListenPort", UintegerValue(forwarderListenPort));
        forwarder->SetAttribute("RemoteAddress",
                                AddressValue(InetSocketAddress(receiverAddress, protectedSinkPort)));
        forwarder->SetAttribute("BestEffortRemotePort", UintegerValue(protectedSinkPort));
        forwarder->SetAttribute("ProtectedRemotePort", UintegerValue(protectedSinkPort));
        forwarder->SetAttribute("OutputRate",
                                DataRateValue(DataRate(std::to_string(forwarderOutputRateMbps) + "Mbps")));
        forwarder->SetAttribute("QueueLimitPackets", UintegerValue(10000));
        forwarder->SetHopByHopForwardingEnabled(true);
        forwarder->SetNextHopForwarderPort(forwarderListenPort);
        forwarder->SetRouteProvider(providers[i]);
        // 预先登记 base session 的接收端地址；是否 protected 仍由 RSVP RESV 控制。
        forwarder->RegisterSessionReceiver(baseSessionId, receiverAddress);

        nodes.Get(i)->AddApplication(forwarder);
        forwarderApps.Add(forwarder);
        forwarders[i] = forwarder;
        rsvpApps[i]->SetQosForwarder(forwarder);
    }

    forwarderApps.Start(Seconds(rsvpStart));
    forwarderApps.Stop(Seconds(stopTime));

    // ---------- receiver application ----------
    Ptr<RsvpTaggedUdpServer> singleRsvpServer;
    Ptr<RsvpMrUdpReceiver> mrReceiver;

    if (enableMrRsvp)
    {
        mrReceiver = CreateObject<RsvpMrUdpReceiver>();
        mrReceiver->SetAttribute("ListenPort", UintegerValue(protectedSinkPort));
        mrReceiver->SetAttribute("WindowSize", UintegerValue(100000));
        nodes.Get(receiverIndex)->AddApplication(mrReceiver);
        mrReceiver->SetStartTime(Seconds(0.0));
        mrReceiver->SetStopTime(Seconds(stopTime));
    }
    else
    {
        singleRsvpServer = CreateObject<RsvpTaggedUdpServer>();
        singleRsvpServer->SetAttribute("ListenPort", UintegerValue(protectedSinkPort));
        singleRsvpServer->SetAttribute("ExpectedSessionId", UintegerValue(baseSessionId));
        singleRsvpServer->SetAttribute("RequireReserved", BooleanValue(true));
        nodes.Get(receiverIndex)->AddApplication(singleRsvpServer);
        singleRsvpServer->SetStartTime(Seconds(0.0));
        singleRsvpServer->SetStopTime(Seconds(stopTime));
    }

    // ---------- protected traffic ----------
    Ptr<RsvpTaggedUdpClient> protectedClient = CreateObject<RsvpTaggedUdpClient>();
    protectedClient->SetAttribute("RemoteAddress",
                                  AddressValue(InetSocketAddress(senderAddress, forwarderListenPort)));
    protectedClient->SetAttribute("RemotePort", UintegerValue(forwarderListenPort));
    protectedClient->SetAttribute("PacketSize", UintegerValue(packetSize));
    protectedClient->SetAttribute("DataRate",
                                  DataRateValue(DataRate(std::to_string(protectedOfferedKbps) + "Kbps")));
    protectedClient->SetAttribute("SessionId", UintegerValue(baseSessionId));
    protectedClient->SetAttribute("IsReserved", BooleanValue(true));
    protectedClient->SetAttribute("EnableMrRsvp", BooleanValue(enableMrRsvp));
    protectedClient->SetAttribute("MrGroupId", UintegerValue(mrGroupId));
    // 0 表示优先使用 sender RsvpApp 已安装的 MR pathIds。
    protectedClient->SetAttribute("MrReplicaCount", UintegerValue(0));
    protectedClient->SetAttribute("EnableSendJitter", BooleanValue(enableSendJitter));
    protectedClient->SetAttribute("SendJitterFraction", DoubleValue(sendJitterFraction));
    protectedClient->SetRsvpApp(rsvpApps[senderIndex]);
    nodes.Get(senderIndex)->AddApplication(protectedClient);
    protectedClient->SetStartTime(Seconds(dataStart));
    protectedClient->SetStopTime(Seconds(dataStop));

    // ---------- runtime state ----------
    bool senderRouteFound = false;
    bool pathTraceFound = false;
    bool baseReservationEstablished = false;
    bool mrBuildObserved = false;
    bool mrAutoInstallObserved = false;
    bool mrReservationSupplemented = !enableMrRsvp;
    bool teardownClean = false;
    bool noInterfaceReservationResidual = true;
    uint32_t protectedFirstHopNodeId = UINT32_MAX;
    Ipv4Address protectedFirstHopAddress = Ipv4Address::GetAny();
    bool primaryPathFailureInjected = !enablePrimaryPathFailure;
    bool primaryPathFailureLinkFound = !enablePrimaryPathFailure;
    uint32_t primaryFailureNodeA = UINT32_MAX;
    uint32_t primaryFailureNodeB = UINT32_MAX;
    uint32_t primaryFailureIfA = RsvpApp::RSVP_INVALID_INTERFACE;
    uint32_t primaryFailureIfB = RsvpApp::RSVP_INVALID_INTERFACE;
    PathTraceResult primaryTrace;
    std::set<uint32_t> pathRouters;
    std::map<uint32_t, uint32_t> pathRouterInterfaceIndex;
    std::vector<uint32_t> establishedMrPathIds;
    uint32_t mrSupplementedHopCount = 0;

    Simulator::Schedule(Seconds(routeCheckTime), [&]() {
        const auto senderRoute = providers[senderIndex]->Lookup(receiverAddress);
        senderRouteFound = senderRoute.found && IsValidNextHop(senderRoute.nextHop);
        if (senderRouteFound)
        {
            protectedFirstHopAddress = senderRoute.nextHop;
            protectedFirstHopNodeId = LookupNodeIdForAddress(senderRoute.nextHop, addrToNode);
        }

        primaryTrace = TraceOspfPath(providers,
                                     senderIndex,
                                     receiverIndex,
                                     receiverAddress,
                                     addrToNode,
                                     512);
        pathTraceFound = primaryTrace.found;
        pathRouters = BuildPathRouterSet(primaryTrace.pathNodes, senderIndex, receiverIndex);

        pathRouterInterfaceIndex.clear();
        for (uint32_t nodeId : pathRouters)
        {
            const auto route = providers[nodeId]->Lookup(receiverAddress);
            if (route.found && route.interfaceIndex != RsvpApp::RSVP_INVALID_INTERFACE)
            {
                pathRouterInterfaceIndex[nodeId] = route.interfaceIndex;
            }
        }

        std::cout << "=== OSPF 路由检查 ===" << std::endl;
        std::cout << "发送端路由找到(senderRouteFound)=" << (senderRouteFound ? "true" : "false");
        if (senderRoute.found)
        {
            std::cout << " 下一跳地址(nextHop)=" << senderRoute.nextHop
                      << " 下一跳节点(nextHopNode)=";
            if (protectedFirstHopNodeId == UINT32_MAX)
            {
                std::cout << "unknown";
            }
            else
            {
                std::cout << protectedFirstHopNodeId;
            }
            std::cout << " 接口索引(ifIndex)=" << senderRoute.interfaceIndex;
        }
        std::cout << std::endl;
        std::cout << "主路径追踪找到(primaryPathTraceFound)=" << (pathTraceFound ? "true" : "false")
                  << " 路径(path)=" << PathToString(primaryTrace.pathNodes) << std::endl;
    });

    if (enablePrimaryPathFailure)
    {
        Simulator::Schedule(Seconds(primaryPathFailureTime), [&]() {
            std::cout << "=== 主路径链路故障注入 ===" << std::endl;

            if (!pathTraceFound || primaryTrace.pathNodes.size() < primaryPathFailureHopIndex + 2)
            {
                std::cout << "故障注入失败: 主路径不存在或 primaryPathFailureHopIndex 超出路径范围"
                          << " primaryPath=" << PathToString(primaryTrace.pathNodes)
                          << " primaryPathFailureHopIndex=" << primaryPathFailureHopIndex << std::endl;
                primaryPathFailureInjected = false;
                primaryPathFailureLinkFound = false;
                return;
            }

            primaryFailureNodeA = primaryTrace.pathNodes[primaryPathFailureHopIndex];
            primaryFailureNodeB = primaryTrace.pathNodes[primaryPathFailureHopIndex + 1];
            const auto key = MakeLinkKey(primaryFailureNodeA, primaryFailureNodeB);
            auto it = linkRecords.find(key);
            if (it == linkRecords.end())
            {
                std::cout << "故障注入失败: 未找到主路径相邻节点之间的物理链路 "
                          << primaryFailureNodeA << " -> " << primaryFailureNodeB << std::endl;
                primaryPathFailureInjected = false;
                primaryPathFailureLinkFound = false;
                return;
            }

            primaryPathFailureLinkFound = true;
            const LinkRecord& link = it->second;
            bool downA = false;
            bool downB = false;
            if (link.nodeA == primaryFailureNodeA && link.nodeB == primaryFailureNodeB)
            {
                const bool indexA = GetIpv4InterfaceIndexForDevice(nodes.Get(link.nodeA), link.devA, primaryFailureIfA);
                const bool indexB = GetIpv4InterfaceIndexForDevice(nodes.Get(link.nodeB), link.devB, primaryFailureIfB);
                downA = indexA && SetLinkDownByReceiveErrorModel(link.devA);
                downB = indexB && SetLinkDownByReceiveErrorModel(link.devB);
            }
            else
            {
                const bool indexA = GetIpv4InterfaceIndexForDevice(nodes.Get(link.nodeB), link.devB, primaryFailureIfA);
                const bool indexB = GetIpv4InterfaceIndexForDevice(nodes.Get(link.nodeA), link.devA, primaryFailureIfB);
                downA = indexA && SetLinkDownByReceiveErrorModel(link.devB);
                downB = indexB && SetLinkDownByReceiveErrorModel(link.devA);
            }

            primaryPathFailureInjected = downA && downB;
            std::cout << "故障链路: " << primaryFailureNodeA << " -> " << primaryFailureNodeB
                      << " 故障时间=" << Simulator::Now().GetSeconds() << "s"
                      << " 故障模型=双端ReceiveErrorModel(rate=1.0)"
                      << " 端点A接口(ifA)=";
            if (primaryFailureIfA == RsvpApp::RSVP_INVALID_INTERFACE)
            {
                std::cout << "unknown";
            }
            else
            {
                std::cout << primaryFailureIfA;
            }
            std::cout << " 端点B接口(ifB)=";
            if (primaryFailureIfB == RsvpApp::RSVP_INVALID_INTERFACE)
            {
                std::cout << "unknown";
            }
            else
            {
                std::cout << primaryFailureIfB;
            }
            std::cout << " 注入结果(primaryPathFailureInjected)="
                      << (primaryPathFailureInjected ? "true" : "false") << std::endl;
        });
    }

    Simulator::Schedule(Seconds(firstPathTime), [&, baseSessionId]() {
        if (verbose)
        {
            std::cout << Simulator::Now().GetSeconds()
                      << "s 发送方发送 RSVP Path，baseSession=" << baseSessionId << std::endl;
        }
        rsvpApps[senderIndex]->SendPath(baseSessionId);
    });

    Simulator::Schedule(Seconds(secondPathTime), [&, baseSessionId]() {
        if (verbose)
        {
            std::cout << Simulator::Now().GetSeconds()
                      << "s 发送方发送 RSVP Path 重试，baseSession=" << baseSessionId << std::endl;
        }
        rsvpApps[senderIndex]->SendPath(baseSessionId);
    });

    Simulator::Schedule(Seconds(reservationCheckTime), [&]() {
        baseReservationEstablished = rsvpApps[senderIndex]->HasEstablishedReservation(baseSessionId);

        if (enableMrRsvp)
        {
            establishedMrPathIds = rsvpApps[senderIndex]->GetMrEstablishedPathIds(baseSessionId, mrGroupId);
            mrAutoInstallObserved = !establishedMrPathIds.empty();
            mrBuildObserved = providers[senderIndex]->HasMrPath(senderIndex, receiverIndex, 1);
            SupplementMrChildReservations(forwarders,
                                           providers[senderIndex],
                                           senderIndex,
                                           receiverIndex,
                                           baseSessionId,
                                           mrPathCount,
                                           reservedBandwidthKbps,
                                           establishedMrPathIds,
                                           mrSupplementedHopCount);
            mrReservationSupplemented = mrSupplementedHopCount > 0;
        }

        std::cout << "=== RSVP / MR-RSVP 预留检查 ===" << std::endl;
        std::cout << "基础预留已建立(baseReservationEstablished)="
                  << (baseReservationEstablished ? "true" : "false") << std::endl;
        if (enableMrRsvp)
        {
            std::cout << "MR路径表构建已观察到(mrBuildObserved)=" << (mrBuildObserved ? "true" : "false")
                      << " MR转发状态自动安装已观察到(mrAutoInstallObserved)=" << (mrAutoInstallObserved ? "true" : "false")
                      << " 已安装路径编号(installedPathIds)=" << PathIdsToString(establishedMrPathIds)
                      << " 补充预留的跳数(mrSupplementedHopCount)=" << mrSupplementedHopCount << std::endl;
        }
    });

    Simulator::Schedule(Seconds(dataStart - 0.05), [&]() {
        std::cout << "=== 业务流开始 ===" << std::endl;
        std::cout << "业务模式说明: "
                  << (enableMrRsvp ? "MR-RSVP 多路径复制的带标签 UDP 业务" : "单路径 RSVP 带标签 UDP 业务")
                  << std::endl;
    });

    Simulator::Schedule(Seconds(dataSnapshotTime), [&]() {
        std::cout << "=== 中间统计快照 ===" << std::endl;
        if (enableMrRsvp)
        {
            establishedMrPathIds = rsvpApps[senderIndex]->GetMrEstablishedPathIds(baseSessionId, mrGroupId);
            std::cout << "MR 已安装路径编号(installedPathIds)=" << PathIdsToString(establishedMrPathIds)
                      << " 原始包发送数(originalTxPackets)=" << protectedClient->GetOriginalTxPackets()
                      << " 副本发送数(replicaTxPackets)=" << protectedClient->GetReplicaTxPackets()
                      << " 副本接收总数(totalReplicaRxPackets)=" << (mrReceiver ? mrReceiver->GetTotalRx() : 0)
                      << " 完整接收原始包数(uniqueRxPackets)=" << (mrReceiver ? mrReceiver->GetUniqueRx() : 0)
                      << " 重复副本接收数(duplicateRxPackets)=" << (mrReceiver ? mrReceiver->GetDuplicateRx() : 0)
                      << std::endl;
        }
        else
        {
            std::cout << "RSVP发送包数(rsvpTxPackets)=" << protectedClient->GetOriginalTxPackets()
                      << " 接收包数(rsvpRxPackets)=" << (singleRsvpServer ? singleRsvpServer->GetRxPackets() : 0)
                      << " 非预期接收包数(rsvpUnexpectedPackets)="
                      << (singleRsvpServer ? singleRsvpServer->GetUnexpectedPackets() : 0)
                      << std::endl;
        }
    });

    const double refreshDisableTime = enableMrRsvp
                                          ? std::max(dataSnapshotTime + 0.1,
                                                     tearTime - mrBaseResvTearLeadTime - 0.1)
                                          : tearTime - 0.1;
    Simulator::Schedule(Seconds(refreshDisableTime), [&]() {
        rsvpApps[senderIndex]->SetPathRefreshEnabled(false);
    });

    if (enableMrRsvp && mrBaseResvTearLeadTime > 0.0)
    {
        const double resvTearTime = std::max(dataSnapshotTime + 0.2,
                                             tearTime - mrBaseResvTearLeadTime);
        if (resvTearTime < tearTime)
        {
            Simulator::Schedule(Seconds(resvTearTime), [&, baseSessionId]() {
                if (verbose)
                {
                    std::cout << Simulator::Now().GetSeconds()
                              << "s 接收方发送 RSVP ResvTear，清理发送端基础预留，基础会话编号(baseSessionId)="
                              << baseSessionId << std::endl;
                }
                rsvpApps[receiverIndex]->TriggerResvTear(baseSessionId);
            });
        }
    }

    Simulator::Schedule(Seconds(tearTime), [&, baseSessionId]() {
        if (verbose)
        {
            std::cout << Simulator::Now().GetSeconds()
                      << "s 发送方发送 RSVP PathTear，基础会话编号(baseSessionId)=" << baseSessionId << std::endl;
        }
        rsvpApps[senderIndex]->SendPathTear(baseSessionId);
    });

    if (enableMrRsvp)
    {
        Simulator::Schedule(Seconds(tearTime + mrBasePathTearFollowupDelay), [&, baseSessionId]() {
            if (verbose)
            {
                std::cout << Simulator::Now().GetSeconds()
                          << "s 发送方补发基础 RSVP PathTear，清理发送端基础预留，基础会话编号(baseSessionId)="
                          << baseSessionId << std::endl;
            }
            rsvpApps[senderIndex]->SendPathTear(baseSessionId);
        });
    }

    Simulator::Schedule(Seconds(teardownCheckTime), [&]() {
        bool residual = false;
        noInterfaceReservationResidual = true;

        if (enableMrRsvp)
        {
            const std::vector<uint32_t> pathIds =
                rsvpApps[senderIndex]->GetMrEstablishedPathIds(baseSessionId, mrGroupId);
            if (!pathIds.empty())
            {
                residual = true;
            }

            for (uint32_t pathId = 1; pathId <= mrPathCount; ++pathId)
            {
                const uint32_t childSessionId = MakeMrChildSessionId(baseSessionId, pathId);
                for (const auto& fwd : forwarders)
                {
                    if (!fwd)
                    {
                        continue;
                    }
                    Ipv4Address mrNextHop = Ipv4Address::GetAny();
                    if (fwd->IsProtectedSession(childSessionId) ||
                        fwd->HasSessionReceiver(childSessionId) ||
                        fwd->LookupMrPathNextHop(mrGroupId, pathId, mrNextHop))
                    {
                        residual = true;
                    }
                }
            }
        }
        else
        {
            for (uint32_t nodeId : pathRouters)
            {
                Ptr<RsvpQosForwarder> fwd = forwarders[nodeId];
                if (fwd && (fwd->IsProtectedSession(baseSessionId) ||
                            fwd->HasSessionReceiver(baseSessionId)))
                {
                    // HasSessionReceiver(baseSessionId) was pre-registered for data forwarding;
                    // only protected session residual is considered a teardown error.
                    if (fwd->IsProtectedSession(baseSessionId))
                    {
                        residual = true;
                    }
                }

                auto it = pathRouterInterfaceIndex.find(nodeId);
                if (it != pathRouterInterfaceIndex.end())
                {
                    const uint32_t ifIndex = it->second;
                    if (rsvpApps[nodeId]->HasInterfaceReservation(ifIndex, baseSessionId))
                    {
                        noInterfaceReservationResidual = false;
                        residual = true;
                    }
                }
            }
        }

        teardownClean = !residual && !rsvpApps[senderIndex]->HasEstablishedReservation(baseSessionId);

        std::cout << "=== RSVP / MR-RSVP 拆除检查 ===" << std::endl;
        std::cout << "基础预留已清理(baseReservationCleared)="
                  << (!rsvpApps[senderIndex]->HasEstablishedReservation(baseSessionId) ? "true" : "false")
                  << " 残余状态存在(residual)=" << (residual ? "true" : "false") << std::endl;
    });

    for (uint32_t t = 0; t <= static_cast<uint32_t>(stopTime); t += 10)
    {
        Simulator::Schedule(Seconds(t), []() {
            std::cout << "时间 " << Simulator::Now().GetSeconds() << "s" << std::endl;
        });
    }

    Simulator::Stop(Seconds(stopTime));
    Simulator::Run();

    // ---------- final statistics ----------
    SingleRsvpStats singleStats;
    MrRsvpStats mrStats;

    if (enableMrRsvp)
    {
        // 注意：teardown 之后 sender app 中的 MR pathIds 会被清理。
        // final report 使用 dataSnapshotTime 前保存的 establishedMrPathIds，
        // 避免把“拆除成功”误判为“从未安装路径”。
        mrStats.originalTxPackets = protectedClient->GetOriginalTxPackets();
        mrStats.replicaTxPackets = protectedClient->GetReplicaTxPackets();
        mrStats.totalReplicaRxPackets = mrReceiver ? mrReceiver->GetTotalRx() : 0;
        mrStats.uniqueRxPackets = mrReceiver ? mrReceiver->GetUniqueRx() : 0;
        mrStats.duplicateRxPackets = mrReceiver ? mrReceiver->GetDuplicateRx() : 0;
        mrStats.lostOriginalPackets = (mrStats.originalTxPackets >= mrStats.uniqueRxPackets)
                                          ? (mrStats.originalTxPackets - mrStats.uniqueRxPackets)
                                          : 0;
        mrStats.replicaLostPackets = (mrStats.replicaTxPackets >= mrStats.totalReplicaRxPackets)
                                         ? (mrStats.replicaTxPackets - mrStats.totalReplicaRxPackets)
                                         : 0;
        mrStats.uniquePdr = Ratio(mrStats.uniqueRxPackets, mrStats.originalTxPackets);
        mrStats.replicaOverhead = Ratio(mrStats.replicaTxPackets, mrStats.originalTxPackets);
        mrStats.duplicateSuppressionRatio = Ratio(mrStats.duplicateRxPackets,
                                                  mrStats.totalReplicaRxPackets);
        mrStats.replicaLossRatio = Ratio(mrStats.replicaLostPackets, mrStats.replicaTxPackets);
    }
    else
    {
        singleStats.txPackets = protectedClient->GetOriginalTxPackets();
        singleStats.rxPackets = singleRsvpServer ? singleRsvpServer->GetRxPackets() : 0;
        singleStats.unexpectedPackets = singleRsvpServer ? singleRsvpServer->GetUnexpectedPackets() : 0;
        singleStats.totalServerPackets = singleRsvpServer ? singleRsvpServer->GetTotalPackets() : 0;
        singleStats.lostPackets = (singleStats.txPackets >= singleStats.rxPackets)
                                      ? (singleStats.txPackets - singleStats.rxPackets)
                                      : 0;
        singleStats.lossRate = Ratio(singleStats.lostPackets, singleStats.txPackets);
        singleStats.pdr = Ratio(singleStats.rxPackets, singleStats.txPackets);
        singleStats.txThroughputKbps = KbpsFromPackets(singleStats.txPackets, packetSize, dataDuration);
        singleStats.rxThroughputKbps = KbpsFromPackets(singleStats.rxPackets, packetSize, dataDuration);
    }

    std::cout << std::fixed << std::setprecision(6);
    std::cout << "\n=== 实验配置摘要 ===" << std::endl;
    std::cout << "运行模式(mode): " << (enableMrRsvp ? "MR-RSVP" : "RSVP") << std::endl;
    std::cout << "MR场景预设(mrScenarioMode): " << mrScenarioMode << std::endl;
    std::cout << "MR场景语义(mrScenarioMeaning): " << DescribeMrScenarioMode(mrScenarioMode) << std::endl;
    std::cout << "水平环行数(horizontalRows): " << horizontalRows << std::endl;
    std::cout << "业务窗口时长(dataDuration): " << dataDuration << " s" << std::endl;
    std::cout << "数据包大小(packetSize): " << packetSize << " bytes" << std::endl;
    std::cout << "保障业务原始负载(protectedOfferedKbps): " << protectedOfferedKbps << " Kbps" << std::endl;
    std::cout << "每条路径预留带宽(reservedBandwidthKbps): " << reservedBandwidthKbps << " Kbps" << std::endl;
    std::cout << "转发器输出速率(forwarderOutputRateMbps): " << forwarderOutputRateMbps << " Mbps" << std::endl;
    if (enableMrRsvp)
    {
        std::cout << "MR目标路径数(mrPathCount): " << mrPathCount
                  << " MR最少有效路径数(mrMinActivePaths): " << mrMinActivePaths
                  << " MR是否严格要求目标路径数(mrStrictPathCount): " << (mrStrictPathCount ? "true" : "false")
                  << " 是否用主路径补齐缺失路径(padMissingMrPathsWithPrimary): "
                  << (padMissingMrPathsWithPrimary ? "true" : "false") << std::endl;
        std::cout << "MR基础ResvTear提前时间(mrBaseResvTearLeadTime): " << mrBaseResvTearLeadTime
                  << " MR基础PathTear补发延迟(mrBasePathTearFollowupDelay): " << mrBasePathTearFollowupDelay
                  << std::endl;
    }
    std::cout << "发送抖动开关(enableSendJitter): " << (enableSendJitter ? "true" : "false")
              << " 发送抖动比例(sendJitterFraction): " << sendJitterFraction << std::endl;

    std::cout << "\n=== RSVP 控制面状态 ===" << std::endl;
    std::cout << "发送端路由找到(senderRouteFound): " << (senderRouteFound ? "true" : "false") << std::endl;
    std::cout << "主路径追踪找到(primaryPathTraceFound): " << (pathTraceFound ? "true" : "false") << std::endl;
    std::cout << "主路径节点序列(primaryPath): " << PathToString(primaryTrace.pathNodes) << std::endl;
    if (enablePrimaryPathFailure)
    {
        std::cout << "主路径故障链路(primaryPathFailureLink): ";
        if (primaryFailureNodeA == UINT32_MAX || primaryFailureNodeB == UINT32_MAX)
        {
            std::cout << "<not-injected>";
        }
        else
        {
            std::cout << primaryFailureNodeA << " -> " << primaryFailureNodeB;
        }
        std::cout << " 故障已注入(primaryPathFailureInjected): "
                  << (primaryPathFailureInjected ? "true" : "false") << std::endl;
    }
    std::cout << "基础预留已建立(baseReservationEstablished): "
              << (baseReservationEstablished ? "true" : "false") << std::endl;
    std::cout << "拆除后状态已清理(teardownClean): " << (teardownClean ? "true" : "false") << std::endl;

    if (enableMrRsvp)
    {
        std::cout << "\n=== MR-RSVP 路径状态 ===" << std::endl;
        std::cout << "MR路径表构建已观察到(mrBuildObserved): " << (mrBuildObserved ? "true" : "false") << std::endl;
        std::cout << "MR转发状态自动安装已观察到(mrAutoInstallObserved): " << (mrAutoInstallObserved ? "true" : "false") << std::endl;
        std::cout << "已安装路径数量(installedPathCount): " << establishedMrPathIds.size() << std::endl;
        std::cout << "已安装路径编号(installedPathIds): " << PathIdsToString(establishedMrPathIds) << std::endl;
        std::cout << "MR子会话预留已补充(mrReservationSupplemented): "
                  << (mrReservationSupplemented ? "true" : "false") << std::endl;
        std::cout << "MR补充预留的跳数(mrSupplementedHopCount): " << mrSupplementedHopCount << std::endl;

        if (dumpMrPaths)
        {
            std::cout << "\n=== OSPF MR 路径表 ===" << std::endl;
            for (uint32_t pathId = 1; pathId <= mrPathCount; ++pathId)
            {
                const bool hasPath = providers[senderIndex]->HasMrPath(senderIndex, receiverIndex, pathId);
                std::cout << "路径编号(pathId)=" << pathId
                          << " 是否存在路径(hasPath)=" << (hasPath ? "true" : "false");
                if (hasPath)
                {
                    const std::vector<uint32_t> pathNodes =
                        providers[senderIndex]->GetMrPathNodes(senderIndex, receiverIndex, pathId);
                    std::cout << " 节点序列(nodes)=" << PathToString(pathNodes);
                }
                std::cout << std::endl;

                if (hasPath)
                {
                    const auto entries =
                        providers[senderIndex]->GetMrPathEntries(senderIndex, receiverIndex, pathId);
                    for (const auto& entry : entries)
                    {
                        std::cout << "  路径项：当前节点(currentNode)=" << entry.currentNodeId
                                  << " 下一跳节点(nextHopNode)=" << entry.nextHopNodeId
                                  << " 下一跳地址(nextHopAddress)=" << entry.nextHopAddress
                                  << " 代价(cost)=" << entry.cost << std::endl;
                    }
                }
            }
        }

        std::cout << "\n=== MR-RSVP 数据面统计 ===" << std::endl;
        std::cout << "MR原始包发送数(originalTxPackets): " << mrStats.originalTxPackets << std::endl;
        std::cout << "MR副本发送数，仅诊断(replicaTxPackets): " << mrStats.replicaTxPackets << std::endl;
        std::cout << "MR副本接收总数，仅诊断(totalReplicaRxPackets): " << mrStats.totalReplicaRxPackets << std::endl;
        std::cout << "MR完整接收原始包数(uniqueRxPackets): " << mrStats.uniqueRxPackets << std::endl;
        std::cout << "MR重复副本接收数，仅诊断(duplicateRxPackets): " << mrStats.duplicateRxPackets << std::endl;
        std::cout << "MR原始包丢失数(lostOriginalPackets): " << mrStats.lostOriginalPackets << std::endl;
        std::cout << "MR副本丢失数，仅诊断(replicaLostPackets): " << mrStats.replicaLostPackets << std::endl;
        for (uint32_t pathId = 1; pathId <= mrPathCount; ++pathId)
        {
            std::cout << "路径编号(pathId)=" << pathId
                      << " 副本接收数(replicaRxPackets)=" << (mrReceiver ? mrReceiver->GetPathRxCount(pathId) : 0)
                      << std::endl;
        }
        std::cout << "MR原始包投递率(uniquePDR=uniqueRxPackets/originalTxPackets): " << mrStats.uniquePdr << std::endl;
        std::cout << "MR副本开销，仅诊断(replicaOverhead=replicaTxPackets/originalTxPackets): " << mrStats.replicaOverhead << std::endl;
        std::cout << "MR重复副本比例，仅诊断(duplicateSuppressionRatio=duplicateRxPackets/totalReplicaRxPackets): "
                  << mrStats.duplicateSuppressionRatio << std::endl;
        std::cout << "MR副本丢失率，仅诊断(replicaLossRatio=replicaLostPackets/replicaTxPackets): "
                  << mrStats.replicaLossRatio << std::endl;
    }
    else
    {
        std::cout << "\n=== 单路径 RSVP 数据面统计 ===" << std::endl;
        std::cout << "RSVP发送包数(rsvpTxPackets): " << singleStats.txPackets << std::endl;
        std::cout << "RSVP接收包数(rsvpRxPackets): " << singleStats.rxPackets << std::endl;
        std::cout << "RSVP丢包数(rsvpLostPackets): " << singleStats.lostPackets << std::endl;
        std::cout << "RSVP非预期接收包数(rsvpUnexpectedPackets): " << singleStats.unexpectedPackets << std::endl;
        std::cout << "RSVP服务器总接收包数(rsvpTotalServerPackets): " << singleStats.totalServerPackets << std::endl;
        std::cout << "RSVP丢包率(rsvpLossRate): " << singleStats.lossRate << std::endl;
        std::cout << "RSVP投递率(rsvpPDR): " << singleStats.pdr << std::endl;
        std::cout << "RSVP发送吞吐量Kbps(rsvpTxThroughputKbps): " << singleStats.txThroughputKbps << std::endl;
        std::cout << "RSVP接收吞吐量Kbps(rsvpRxThroughputKbps): " << singleStats.rxThroughputKbps << std::endl;
    }

    bool pass = false;
    std::cout << "\n=== PASS 条件 ===" << std::endl;
    PrintCheck(senderRouteFound, "发送端找到 OSPF 路由(senderRouteFound)");
    PrintCheck(pathTraceFound, "主路径 OSPF 路径追踪成功(primaryPathTraceFound)");
    PrintCheck(baseReservationEstablished, "基础 RSVP reservation 建立成功(baseReservationEstablished)");

    if (enableMrRsvp)
    {
        const uint32_t installedPathCount = static_cast<uint32_t>(establishedMrPathIds.size());
        const bool condInstalled = installedPathCount >= mrMinActivePaths &&
                                   (!mrStrictPathCount || installedPathCount == mrPathCount);
        const bool condReplicaCount = mrStats.originalTxPackets > 0 &&
                                      mrStats.replicaTxPackets ==
                                          mrStats.originalTxPackets * installedPathCount;
        const bool condUniqueRange = mrStats.uniqueRxPackets <= mrStats.originalTxPackets;
        const bool condReplicaRxRange = mrStats.totalReplicaRxPackets >= mrStats.uniqueRxPackets;
        const bool condDuplicateFormula =
            mrStats.totalReplicaRxPackets == mrStats.uniqueRxPackets + mrStats.duplicateRxPackets;
        const bool condUniquePdr = mrStats.uniquePdr >= 0.95;
        bool condPathRx = installedPathCount > 0;
        for (uint32_t pathId : establishedMrPathIds)
        {
            if (!mrReceiver || mrReceiver->GetPathRxCount(pathId) == 0)
            {
                condPathRx = false;
            }
        }

        if (enablePrimaryPathFailure)
        {
            PrintCheck(primaryPathFailureInjected, "主路径链路故障已成功注入(primaryPathFailureInjected)");
        }
        PrintCheck(mrBuildObserved, "OSPF MR path table 构建成功或被观察到(mrBuildObserved)");
        PrintCheck(mrAutoInstallObserved, "MR 转发状态自动安装成功(mrAutoInstallObserved)");
        PrintCheck(condInstalled, "MR 已安装路径数满足要求(installedPathCount)");
        PrintCheck(mrReservationSupplemented, "MR 子会话已补充非零预留带宽");
        PrintCheck(condReplicaCount, "副本发送数满足公式(replicaTxPackets == originalTxPackets * installedPathCount)");
        PrintCheck(condUniqueRange, "完整接收原始包数不超过原始发送包数(uniqueRxPackets <= originalTxPackets)");
        PrintCheck(condReplicaRxRange, "副本接收总数不少于完整接收原始包数(totalReplicaRxPackets >= uniqueRxPackets)");
        PrintCheck(condDuplicateFormula, "重复副本数满足公式(duplicateRxPackets = totalReplicaRxPackets - uniqueRxPackets)");
        PrintCheck(condUniquePdr, "正常无拥塞条件下 MR 原始包投递率达标(uniquePDR >= 0.95)");
        PrintCheck(condPathRx, "每条已安装 MR 路径均有副本到达");
        PrintCheck(teardownClean, "PathTear 后 MR/RSVP/forwarder 状态清理干净");

        pass = senderRouteFound && pathTraceFound && baseReservationEstablished &&
               (!enablePrimaryPathFailure || primaryPathFailureInjected) && mrBuildObserved &&
               mrAutoInstallObserved && condInstalled && mrReservationSupplemented && condReplicaCount &&
               condUniqueRange && condReplicaRxRange && condDuplicateFormula && condUniquePdr &&
               condPathRx && teardownClean;
    }
    else
    {
        const bool condTx = singleStats.txPackets > 0;
        const bool condRx = singleStats.rxPackets > 0;
        const bool condStatsSane = singleStats.rxPackets <= singleStats.txPackets;
        const bool condUnexpectedZero = singleStats.unexpectedPackets == 0;
        const bool condPdr = enablePrimaryPathFailure ? true : (singleStats.pdr >= 0.95);
        const bool condFailureLossObserved = !enablePrimaryPathFailure || singleStats.lostPackets > 0;

        if (enablePrimaryPathFailure)
        {
            PrintCheck(primaryPathFailureInjected, "主路径链路故障已成功注入(primaryPathFailureInjected)");
        }
        PrintCheck(condTx, "RSVP 发送包数 > 0");
        PrintCheck(condRx, "RSVP 接收包数 > 0");
        PrintCheck(condStatsSane, "RSVP 统计口径正常(rsvpRxPackets <= rsvpTxPackets)");
        PrintCheck(condUnexpectedZero, "RSVP 接收端无非预期带标签包");
        if (enablePrimaryPathFailure)
        {
            PrintCheck(condFailureLossObserved, "主路径故障场景下 RSVP 出现预期丢包(rsvpLostPackets > 0)");
        }
        else
        {
            PrintCheck(condPdr, "正常无故障条件下 RSVP 投递率达标(rsvpPDR >= 0.95)");
        }
        PrintCheck(teardownClean && noInterfaceReservationResidual,
                   "PathTear 后 RSVP/forwarder 状态清理干净");

        pass = senderRouteFound && pathTraceFound && baseReservationEstablished &&
               (!enablePrimaryPathFailure || primaryPathFailureInjected) && condTx && condRx &&
               condStatsSane && condUnexpectedZero && condPdr && condFailureLossObserved && teardownClean &&
               noInterfaceReservationResidual;
    }

    std::cout << "\n=== 实验结论 ===" << std::endl;
    std::cout << (pass ? "PASS" : "FAIL") << std::endl;
    std::cout << "说明: 本例程比较单路径 RSVP 与 MR-RSVP 在正常发送或主路径链路故障条件下的数据包统计。"
              << "本例程只发送保障业务流，不验证拥塞 QoS。"
              << "MR-RSVP 的有效投递率按原始包口径计算：uniqueRxPackets/originalTxPackets；"
              << "副本开销仅作为诊断指标：replicaTxPackets/originalTxPackets。"
              << "当前 MR 场景语义为：" << DescribeMrScenarioMode(mrScenarioMode) << std::endl;

    Simulator::Destroy();
    return pass ? 0 : 1;
}
