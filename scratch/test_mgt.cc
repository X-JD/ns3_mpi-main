#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/evaluation-module.h"
#include "ns3/fd-net-device-module.h"
#include "ns3/internet-module.h"
#include "ns3/manager-module.h"
#include "ns3/network-module.h"
#include "ns3/nrm-module.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-probe-helper.h"
#include "ns3/ospf-readonly-bridge-helper.h"
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-flow-tag.h"
#include "ns3/rsvp-mr-udp-receiver.h"
#include "ns3/rsvp-mr-path-installer.h"
#include "ns3/rsvp-module.h"
#include "ns3/ospf-rsvp-route-provider.h"
#include "ns3/rsvp-tagged-udp-client.h"
#include "ns3/satellite-network-module.h"
#include "ns3/satellite-device.h"
#include "ns3/my-routing-protocol.h"
#include "ns3/simulator-parameter-module.h"
#include "ns3/parameter-config.h"
#include "ns3/ipv4-static-routing-helper.h"
#include "ns3/point-to-point-channel.h"
#include "ns3/point-to-point-net-device.h"
#include "ns3/point-to-point-module.h"
#include "ns3/ipv4-routing-protocol.h"
#include "ns3/ipv4-list-routing.h"
#include "ns3/ipv4-route.h"
#include "ns3/ipv4-header.h"
#include "ns3/udp-header.h"
#include "ns3/socket.h"
#include "ns3/data-rate.h"
#include "ns3/inet-socket-address.h"
#include "ns3/traffic-control-module.h"

#include "ns3/visible.h"

#include <iostream>
#include <algorithm>
#include <arpa/inet.h>
#include <queue>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cctype>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <limits>
#include <map>
#include <memory>
#include <sstream>
#include <set>
#include <system_error>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
using namespace ns3;
std::unordered_map<int, int> GatewayToSatelliteMap;
std::unordered_map<int, int> UserToSatelliteMap;
std::unordered_map<uint32_t, Ipv4Address> g_preferredGroundDestinationIpv4;
std::string algo_type;
uint32_t numBusinesses = 0;
int orbitNum = 0;
int orbitSat = 0;
int phaseFactor = 0;
int interOrbitLinkCount = 3;

namespace
{


// [MGT日志系统] 只影响当前scratch场景的控制台输出，不改变协议逻辑、命令行旧参数或结果文件字段。
enum class ExternalMrState;
enum class MgtLogLevel
{
    SUMMARY = 0,
    NORMAL = 1,
    DEBUG = 2
};

static MgtLogLevel g_mgtLogLevel = MgtLogLevel::NORMAL;
static uint64_t g_mgtDropLogInterval = 1000;

std::string
MgtLogLevelToText(MgtLogLevel level)
{
    switch (level)
    {
    case MgtLogLevel::SUMMARY:
        return "summary";
    case MgtLogLevel::NORMAL:
        return "normal";
    case MgtLogLevel::DEBUG:
        return "debug";
    }
    return "unknown";
}

MgtLogLevel
ParseMgtLogLevelText(const std::string& text)
{
    std::string lower = text;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    if (lower == "summary")
    {
        return MgtLogLevel::SUMMARY;
    }
    if (lower == "normal")
    {
        return MgtLogLevel::NORMAL;
    }
    if (lower == "debug")
    {
        return MgtLogLevel::DEBUG;
    }
    NS_FATAL_ERROR("MGT日志等级非法：mgtLogLevel 必须为 summary、normal 或 debug，当前值=" << text);
    return MgtLogLevel::NORMAL;
}

bool
MgtLogEnabled(MgtLogLevel level)
{
    return static_cast<int>(g_mgtLogLevel) >= static_cast<int>(level);
}

const char*
MgtBoolText(bool value)
{
    return value ? "是" : "否";
}

std::string
ExternalMrStateToChinese(ExternalMrState state);

class TargetMrSourceRoutingProtocol : public Ipv4RoutingProtocol
{
  public:
    struct Entry
    {
        uint32_t outInterface{0};
        Ipv4Address nextHop;
        uint32_t expectedPeerNode{0};
    };

    struct Counters
    {
        uint64_t flow30001RouteOutputCount{0};
        uint64_t flow30002RouteOutputCount{0};
        uint64_t flow30003RouteOutputCount{0};
        uint64_t flow30001ReturnedCount{0};
        uint64_t flow30002ReturnedCount{0};
        uint64_t flow30003ReturnedCount{0};
        std::map<uint32_t, uint64_t> routeOutputByFlowId;
        std::map<uint32_t, uint64_t> returnedByFlowId;
    };

    static TypeId GetTypeId()
    {
        static TypeId tid = TypeId("ns3::TargetMrSourceRoutingProtocol")
                                .SetParent<Ipv4RoutingProtocol>()
                                .SetGroupName("Scratch")
                                .AddConstructor<TargetMrSourceRoutingProtocol>();
        return tid;
    }

    TargetMrSourceRoutingProtocol() = default;

    void AddFlowRoute(uint32_t flowId,
                      uint32_t outInterface,
                      Ipv4Address nextHop,
                      uint32_t expectedPeerNode)
    {
        m_entries[flowId] = Entry{outInterface, nextHop, expectedPeerNode};
    }

    const Counters& GetCounters() const
    {
        return m_counters;
    }

    const std::map<uint32_t, Entry>& GetEntries() const
    {
        return m_entries;
    }

    Ptr<Ipv4Route> RouteOutput(Ptr<Packet> packet,
                               const Ipv4Header& header,
                               Ptr<NetDevice> oif,
                               Socket::SocketErrno& sockerr) override
    {
        (void)oif;
        FlowIdTag flowIdTag;
        const bool hasFlowIdTag = packet && packet->PeekPacketTag(flowIdTag);
        const uint32_t flowId = hasFlowIdTag ? flowIdTag.GetFlowId() : (packet ? packet->FlowID : 0u);
        Ptr<Node> node = m_ipv4 ? m_ipv4->GetObject<Node>() : nullptr;
        const uint32_t nodeId = node ? node->GetId() : std::numeric_limits<uint32_t>::max();
        const bool mgtSourceRouteDiagFlow =
            (flowId >= 30000u && flowId <= 30299u) ||
            flowId == 300u || flowId == 301u ||
            header.GetDestination() == Ipv4Address("10.1.0.49") ||
            header.GetDestination() == Ipv4Address("10.1.9.51");

        auto entryIt = m_entries.find(flowId);
        static uint32_t mgtSourceRouteDiagEnterCount = 0;
        if (mgtSourceRouteDiagFlow && mgtSourceRouteDiagEnterCount < 80u)
        {
            ++mgtSourceRouteDiagEnterCount;
            std::cout << "[MR-SOURCE-ROUTE-DIAG][ROUTE-OUTPUT-ENTER]"
                      << " time=" << Simulator::Now().GetSeconds()
                      << " nodeId=" << nodeId
                      << " dst=" << header.GetDestination()
                      << " hasFlowIdTag=" << (hasFlowIdTag ? "true" : "false")
                      << " packetFlowId=" << (packet ? packet->FlowID : 0u)
                      << " selectedFlowId=" << flowId
                      << " entryHit=" << (entryIt != m_entries.end() ? "true" : "false")
                      << " entryCount=" << m_entries.size()
                      << " oifIfIndex=" << (oif ? std::to_string(oif->GetIfIndex()) : std::string("none"))
                      << " oifType=" << (oif ? oif->GetInstanceTypeId().GetName() : std::string("none"))
                      << std::endl;
        }

        if (entryIt == m_entries.end())
        {
            sockerr = Socket::ERROR_NOROUTETOHOST;
            return nullptr;
        }

        IncrementRouteOutputCount(flowId);
        const Entry& entry = entryIt->second;

        Ptr<NetDevice> outDevice;
        Ipv4Address sourceAddress = Ipv4Address::GetAny();
        if (!m_ipv4)
        {
            std::cout << "[MR-SOURCE-ROUTE-FIX-WARN]"
                      << " time=" << Simulator::Now().GetSeconds()
                      << " nodeId=" << nodeId
                      << " flowId=" << flowId
                      << " reason=missing-ipv4"
                      << std::endl;
            sockerr = Socket::ERROR_NOROUTETOHOST;
            return nullptr;
        }
        if (entry.outInterface >= m_ipv4->GetNInterfaces())
        {
            std::cout << "[MR-SOURCE-ROUTE-FIX-WARN]"
                      << " time=" << Simulator::Now().GetSeconds()
                      << " nodeId=" << nodeId
                      << " flowId=" << flowId
                      << " outInterface=" << entry.outInterface
                      << " reason=invalid-interface"
                      << std::endl;
            sockerr = Socket::ERROR_NOROUTETOHOST;
            return nullptr;
        }

        outDevice = m_ipv4->GetNetDevice(entry.outInterface);
        if (!outDevice || m_ipv4->GetNAddresses(entry.outInterface) == 0)
        {
            std::cout << "[MR-SOURCE-ROUTE-FIX-WARN]"
                      << " time=" << Simulator::Now().GetSeconds()
                      << " nodeId=" << nodeId
                      << " flowId=" << flowId
                      << " outInterface=" << entry.outInterface
                      << " reason=missing-device-or-address"
                      << std::endl;
            sockerr = Socket::ERROR_NOROUTETOHOST;
            return nullptr;
        }

        sourceAddress = m_ipv4->GetAddress(entry.outInterface, 0).GetLocal();
        Ptr<Ipv4Route> route = Create<Ipv4Route>();
        route->SetDestination(header.GetDestination());
        route->SetSource(sourceAddress);
        route->SetGateway(entry.nextHop);
        route->SetOutputDevice(outDevice);

        static uint32_t mgtSourceRouteDiagReturnCount = 0;
        if (mgtSourceRouteDiagFlow && mgtSourceRouteDiagReturnCount < 80u)
        {
            ++mgtSourceRouteDiagReturnCount;
            std::cout << "[MR-SOURCE-ROUTE-DIAG][ROUTE-OUTPUT-RETURN]"
                      << " time=" << Simulator::Now().GetSeconds()
                      << " nodeId=" << nodeId
                      << " flowId=" << flowId
                      << " dst=" << route->GetDestination()
                      << " source=" << sourceAddress
                      << " gateway=" << entry.nextHop
                      << " entryOutInterface=" << entry.outInterface
                      << " outDeviceIfIndex=" << (outDevice ? std::to_string(outDevice->GetIfIndex()) : std::string("none"))
                      << " outDeviceType=" << (outDevice ? outDevice->GetInstanceTypeId().GetName() : std::string("none"))
                      << std::endl;
        }

        IncrementReturnedCount(flowId);
        sockerr = Socket::ERROR_NOTERROR;

        return route;
    }

    bool RouteInput(Ptr<const Packet> packet,
                    const Ipv4Header& header,
                    Ptr<const NetDevice> idev,
                    const UnicastForwardCallback& ucb,
                    const MulticastForwardCallback& mcb,
                    const LocalDeliverCallback& lcb,
                    const ErrorCallback& ecb) override
    {
        (void)idev;
        (void)mcb;
        (void)lcb;

        FlowIdTag flowIdTag;
        const bool hasFlowIdTag = packet && packet->PeekPacketTag(flowIdTag);
        const uint32_t flowId = hasFlowIdTag ? flowIdTag.GetFlowId() : (packet ? packet->FlowID : 0u);
        Ptr<Node> node = m_ipv4 ? m_ipv4->GetObject<Node>() : nullptr;
        const uint32_t nodeId = node ? node->GetId() : std::numeric_limits<uint32_t>::max();
        const bool mgtSourceRouteDiagFlow =
            (flowId >= 30000u && flowId <= 30299u) ||
            flowId == 300u || flowId == 301u ||
            header.GetDestination() == Ipv4Address("10.1.0.49") ||
            header.GetDestination() == Ipv4Address("10.1.9.51");

        auto entryIt = m_entries.find(flowId);
        static uint32_t mgtSourceRouteInputDiagEnterCount = 0;
        if (mgtSourceRouteDiagFlow && mgtSourceRouteInputDiagEnterCount < 120u)
        {
            ++mgtSourceRouteInputDiagEnterCount;
            std::cout << "[MR-SOURCE-ROUTE-DIAG][ROUTE-INPUT-ENTER]"
                      << " time=" << Simulator::Now().GetSeconds()
                      << " nodeId=" << nodeId
                      << " dst=" << header.GetDestination()
                      << " hasFlowIdTag=" << (hasFlowIdTag ? "true" : "false")
                      << " packetFlowId=" << (packet ? packet->FlowID : 0u)
                      << " selectedFlowId=" << flowId
                      << " entryHit=" << (entryIt != m_entries.end() ? "true" : "false")
                      << " entryCount=" << m_entries.size()
                      << " idevIfIndex=" << (idev ? std::to_string(idev->GetIfIndex()) : std::string("none"))
                      << " idevType=" << (idev ? idev->GetInstanceTypeId().GetName() : std::string("none"))
                      << std::endl;
        }

        if (entryIt == m_entries.end())
        {
            return false;
        }

        if (!m_ipv4)
        {
            if (!ecb.IsNull())
            {
                ecb(packet, header, Socket::ERROR_NOROUTETOHOST);
            }
            return true;
        }

        const Entry& entry = entryIt->second;
        if (entry.outInterface >= m_ipv4->GetNInterfaces())
        {
            if (!ecb.IsNull())
            {
                ecb(packet, header, Socket::ERROR_NOROUTETOHOST);
            }
            return true;
        }

        Ptr<NetDevice> outDevice = m_ipv4->GetNetDevice(entry.outInterface);
        if (!outDevice || m_ipv4->GetNAddresses(entry.outInterface) == 0)
        {
            if (!ecb.IsNull())
            {
                ecb(packet, header, Socket::ERROR_NOROUTETOHOST);
            }
            return true;
        }

        if (idev && outDevice && idev->GetIfIndex() == outDevice->GetIfIndex())
        {
            static uint32_t mgtSourceRouteInputReverseSkipCount = 0;
            if (mgtSourceRouteDiagFlow && mgtSourceRouteInputReverseSkipCount < 120u)
            {
                ++mgtSourceRouteInputReverseSkipCount;
                std::cout << "[MR-SOURCE-ROUTE-DIAG][ROUTE-INPUT-SKIP-REVERSE-IF]"
                          << " time=" << Simulator::Now().GetSeconds()
                          << " nodeId=" << nodeId
                          << " flowId=" << flowId
                          << " dst=" << header.GetDestination()
                          << " idevIfIndex=" << idev->GetIfIndex()
                          << " outDeviceIfIndex=" << outDevice->GetIfIndex()
                          << " reason=same-input-output-interface"
                          << std::endl;
            }
            return false;
        }

        Ipv4Address sourceAddress = m_ipv4->GetAddress(entry.outInterface, 0).GetLocal();
        Ptr<Ipv4Route> route = Create<Ipv4Route>();
        route->SetDestination(header.GetDestination());
        route->SetSource(sourceAddress);
        route->SetGateway(entry.nextHop);
        route->SetOutputDevice(outDevice);

        static uint32_t mgtSourceRouteInputDiagForwardCount = 0;
        if (mgtSourceRouteDiagFlow && mgtSourceRouteInputDiagForwardCount < 120u)
        {
            ++mgtSourceRouteInputDiagForwardCount;
            std::cout << "[MR-SOURCE-ROUTE-DIAG][ROUTE-INPUT-FORWARD]"
                      << " time=" << Simulator::Now().GetSeconds()
                      << " nodeId=" << nodeId
                      << " flowId=" << flowId
                      << " dst=" << route->GetDestination()
                      << " source=" << sourceAddress
                      << " gateway=" << entry.nextHop
                      << " entryOutInterface=" << entry.outInterface
                      << " outDeviceIfIndex=" << (outDevice ? std::to_string(outDevice->GetIfIndex()) : std::string("none"))
                      << " outDeviceType=" << (outDevice ? outDevice->GetInstanceTypeId().GetName() : std::string("none"))
                      << std::endl;
        }

        IncrementRouteOutputCount(flowId);
        IncrementReturnedCount(flowId);
        ucb(route, packet, header);
        return true;
    }

    void NotifyInterfaceUp(uint32_t interface) override
    {
        (void)interface;
    }

    void NotifyInterfaceDown(uint32_t interface) override
    {
        (void)interface;
    }

    void NotifyAddAddress(uint32_t interface, Ipv4InterfaceAddress address) override
    {
        (void)interface;
        (void)address;
    }

    void NotifyRemoveAddress(uint32_t interface, Ipv4InterfaceAddress address) override
    {
        (void)interface;
        (void)address;
    }

    void SetIpv4(Ptr<Ipv4> ipv4) override
    {
        m_ipv4 = ipv4;
    }

    void PrintRoutingTable(Ptr<OutputStreamWrapper> stream, Time::Unit unit) const override
    {
        (void)unit;
        if (!stream)
        {
            return;
        }
        auto* os = stream->GetStream();
        *os << "TargetMrSourceRoutingProtocol entries=" << m_entries.size() << "\n";
        for (const auto& [flowId, entry] : m_entries)
        {
            *os << "  flowId=" << flowId
                << " outInterface=" << entry.outInterface
                << " nextHop=" << entry.nextHop
                << " expectedPeerNode=" << entry.expectedPeerNode << "\n";
        }
    }

  private:
    void IncrementRouteOutputCount(uint32_t flowId)
    {
        ++m_counters.routeOutputByFlowId[flowId];
        if (flowId == 30001u)
        {
            ++m_counters.flow30001RouteOutputCount;
        }
        else if (flowId == 30002u)
        {
            ++m_counters.flow30002RouteOutputCount;
        }
        else if (flowId == 30003u)
        {
            ++m_counters.flow30003RouteOutputCount;
        }
    }

    void IncrementReturnedCount(uint32_t flowId)
    {
        ++m_counters.returnedByFlowId[flowId];
        if (flowId == 30001u)
        {
            ++m_counters.flow30001ReturnedCount;
        }
        else if (flowId == 30002u)
        {
            ++m_counters.flow30002ReturnedCount;
        }
        else if (flowId == 30003u)
        {
            ++m_counters.flow30003ReturnedCount;
        }
    }

    Ptr<Ipv4> m_ipv4;
    std::map<uint32_t, Entry> m_entries;
    Counters m_counters;
};

// 固定速率发包业务模型默认参数；均可通过命令行覆盖。
// 普通业务：每颗DGM卫星产生1条普通UDP业务，默认100kbps，共300条。
// 高优先级业务：后续业务生成逻辑应限制为同一颗DGM源星产生2条100Mbps业务，分别发往地面站和用户。
// 两类业务共用同一组发包时间窗参数，默认从OSPF预热后的业务起点开始，到业务阶段结束停止。
static uint32_t g_highPriorityPacketSizeBytes = 1000;
static double g_businessTrafficStartSeconds = -1.0; // <0 表示 businessStartOffsetSeconds
// 以下旧参数仅为兼容旧命令行；新模型下高优先级业务数量固定等于DGM卫星数量。

struct HighPriorityForwardTraceRecord
{
    double timeSeconds{0.0};
    uint32_t flowId{0};
    uint32_t sequence{0};
    bool hasSequence{false};
    uint64_t packetUid{0};
    uint32_t currentNodeId{0};
    Ipv4Address srcIp;
    Ipv4Address dstIp;
    std::string deviceType;
    std::string action;
    std::string reason;
    int outputPort{-1000};
    Ipv4Address nextHopIp;
};

static std::unordered_set<uint32_t> g_highPriorityTraceFlowIds;
static std::unordered_set<uint32_t> g_highPriorityTraceSessionIds;
static std::vector<HighPriorityForwardTraceRecord> g_highPriorityForwardTraceRecords;

struct MrSourceFirstHopTraceRecord
{
    double timeSeconds{0.0};
    uint32_t nodeId{0};
    uint32_t ifIndex{0};
    std::string deviceType;
    std::string event;
    uint32_t flowId{9999999};
    uint64_t packetUid{0};
    Ipv4Address srcIp;
    Ipv4Address dstIp;
    uint32_t peerNodeId{UINT32_MAX};
    uint32_t peerIfIndex{UINT32_MAX};
    uint32_t expectedPathId{0};
    uint32_t expectedNextHopNodeId{UINT32_MAX};
    bool matchedExpectedFirstHop{false};
    bool isTargetFailedLink{false};
    uint32_t packetSize{0};
};

struct MrSourceFirstHopTraceInstallStats
{
    uint32_t monitoredNodeCount{0};
    uint32_t monitoredDeviceCount{0};
    uint32_t phyTxEndConnectedCount{0};
    uint32_t macTxConnectedCount{0};
};

static std::vector<MrSourceFirstHopTraceRecord> g_mrSourceFirstHopTraceRecords;
static MrSourceFirstHopTraceInstallStats g_mrSourceFirstHopTraceInstallStats;

struct HighPriorityQdiscQueueTraceStats
{
    uint64_t sessionEnqueuedPackets{0};
    uint64_t sessionEnqueuedBytes{0};
    uint64_t sessionDequeuedPackets{0};
    uint64_t sessionDequeuedBytes{0};
    uint64_t bestEffortEnqueuedPackets{0};
    uint64_t bestEffortEnqueuedBytes{0};
    uint64_t bestEffortDequeuedPackets{0};
    uint64_t bestEffortDequeuedBytes{0};
};
static std::map<std::pair<uint32_t, uint32_t>, HighPriorityQdiscQueueTraceStats>
    g_highPriorityQdiscQueueTraceByHop;


void
CleanupStaleMrRsvpOutputFiles(const std::filesystem::path& resultsDir)
{
    const std::vector<std::string> staleFileNames = {
        "high_priority_mr_rsvp_install_summary.txt",
        "high_priority_mr_rsvp_qos_diagnosis.txt",
        "high_priority_mr_rsvp_dataplane_refresh.txt",
        "high_priority_mr_rsvp_dataplane_refresh_dynamic.txt",
        "high_priority_mr_rsvp_forward_trace.csv",
        "high_priority_forward_trace.csv",
        "high_priority_forward_trace_summary.txt",
        "high_priority_qdisc_queue_trace.csv",
        "high_priority_qdisc_queue_trace_summary.txt",
        "mr_rsvp_summary.txt",
        "mr_rsvp_mode_summary.txt",
        "fifo_mode_summary.txt",
        "multi_fifo_mode_summary.txt",
        "mr_path_diff.csv",
        "multi_high_priority_mr_rsvp_install_summary.txt",
        "multi_high_priority_mr_rsvp_qos_diagnosis.txt",
        "multi_high_priority_mr_rsvp_dataplane_refresh.txt",
        "multi_high_priority_mr_rsvp_dataplane_refresh_dynamic.txt",
        "multi_high_priority_forward_trace.csv",
        "multi_high_priority_forward_trace_summary.txt",
        "multi_high_priority_qdisc_queue_trace.csv",
        "multi_high_priority_qdisc_queue_trace_summary.txt",
        "multi_mr_path_diff.csv",
        "ospf_control_plane_graph_debug.txt",
        "ospf_aggregated_control_plane_graph_debug.txt",
    };

    for (const auto& fileName : staleFileNames)
    {
        const auto filePath = resultsDir / fileName;
        std::error_code ec;
        std::filesystem::remove(filePath, ec);
        if (ec)
        {
            std::cerr << "[输出清理警告] 无法删除旧输出文件 "
                      << filePath << ": " << ec.message() << std::endl;
        }
    }
}

bool
IsTrackedHighPriorityQueueDiscPacket(Ptr<const QueueDiscItem> item)
{
    if (!item)
    {
        return false;
    }
    Ptr<const Packet> packet = item->GetPacket();
    if (!packet)
    {
        return false;
    }
    RsvpFlowTag flowTag;
    if (!packet->PeekPacketTag(flowTag))
    {
        return false;
    }
    return g_highPriorityTraceSessionIds.find(flowTag.GetSessionId()) !=
           g_highPriorityTraceSessionIds.end();
}

void
RecordHighPrioritySessionPacketEnqueued(uint32_t nodeId,
                                        uint32_t ifIndex,
                                        uint32_t sessionId,
                                        Ptr<const QueueDiscItem> item)
{
    if (!IsTrackedHighPriorityQueueDiscPacket(item))
    {
        return;
    }
    (void)sessionId;
    auto& hopStats = g_highPriorityQdiscQueueTraceByHop[{nodeId, ifIndex}];
    hopStats.sessionEnqueuedPackets++;
    hopStats.sessionEnqueuedBytes += item->GetSize();
}

void
RecordHighPrioritySessionPacketDequeued(uint32_t nodeId,
                                        uint32_t ifIndex,
                                        uint32_t sessionId,
                                        Ptr<const QueueDiscItem> item)
{
    if (!IsTrackedHighPriorityQueueDiscPacket(item))
    {
        return;
    }
    (void)sessionId;
    auto& hopStats = g_highPriorityQdiscQueueTraceByHop[{nodeId, ifIndex}];
    hopStats.sessionDequeuedPackets++;
    hopStats.sessionDequeuedBytes += item->GetSize();
}

void
RecordHighPriorityBestEffortPacketEnqueued(uint32_t nodeId,
                                           uint32_t ifIndex,
                                           Ptr<const QueueDiscItem> item)
{
    if (!IsTrackedHighPriorityQueueDiscPacket(item))
    {
        return;
    }
    auto& hopStats = g_highPriorityQdiscQueueTraceByHop[{nodeId, ifIndex}];
    hopStats.bestEffortEnqueuedPackets++;
    hopStats.bestEffortEnqueuedBytes += item->GetSize();
}

void
RecordHighPriorityBestEffortPacketDequeued(uint32_t nodeId,
                                           uint32_t ifIndex,
                                           Ptr<const QueueDiscItem> item)
{
    if (!IsTrackedHighPriorityQueueDiscPacket(item))
    {
        return;
    }
    auto& hopStats = g_highPriorityQdiscQueueTraceByHop[{nodeId, ifIndex}];
    hopStats.bestEffortDequeuedPackets++;
    hopStats.bestEffortDequeuedBytes += item->GetSize();
}

template <typename TraceType>
void
RecordHighPriorityForwardTraceCommon(const TraceType& trace, const std::string& deviceType)
{
    if (g_highPriorityTraceFlowIds.empty())
    {
        return;
    }
    if (g_highPriorityTraceFlowIds.find(trace.flowId) == g_highPriorityTraceFlowIds.end())
    {
        return;
    }

    HighPriorityForwardTraceRecord record;
    record.timeSeconds = trace.timeSeconds;
    record.flowId = trace.flowId;
    record.sequence = trace.sequence;
    record.hasSequence = trace.hasSequence;
    record.packetUid = trace.packetUid;
    record.currentNodeId = trace.currentNodeId;
    record.srcIp = trace.srcIp;
    record.dstIp = trace.dstIp;
    record.deviceType = deviceType;
    record.action = trace.action;
    record.reason = trace.reason;
    record.outputPort = trace.outputPort;
    record.nextHopIp = trace.nextHopIp;
    g_highPriorityForwardTraceRecords.push_back(record);
}

void
RecordHighPrioritySatelliteForwardTrace(const satelliteNetDevice::ForwardDecisionTrace& trace)
{
    RecordHighPriorityForwardTraceCommon(trace, "satelliteNetDevice");
}

void
RecordHighPriorityGroundForwardTrace(const groundNetDevice::ForwardDecisionTrace& trace)
{
    RecordHighPriorityForwardTraceCommon(trace, "groundNetDevice");
}

uint32_t
GetExpectedMrPathIdFromFlowId(uint32_t flowId)
{
    if (flowId >= 30001 && flowId <= 30003)
    {
        return flowId - 30000;
    }
    return 0;
}

uint32_t
GetExpectedFirstHopForMrFlowId(uint32_t flowId)
{
    switch (flowId)
    {
    case 30001:
        return 143;
    case 30002:
        return 159;
    case 30003:
        return 172;
    default:
        return UINT32_MAX;
    }
}

bool
TryPeekIpv4Addresses(Ptr<const Packet> packet, Ipv4Address& srcIp, Ipv4Address& dstIp)
{
    srcIp = Ipv4Address::GetZero();
    dstIp = Ipv4Address::GetZero();
    if (!packet)
    {
        return false;
    }
    Ipv4Header header;
    if (packet->GetSize() < header.GetSerializedSize())
    {
        return false;
    }
    Ptr<Packet> copy = packet->Copy();
    if (copy->PeekHeader(header) == 0)
    {
        return false;
    }
    srcIp = header.GetSource();
    dstIp = header.GetDestination();
    return true;
}

uint32_t
ResolveTracePacketFlowId(Ptr<const Packet> packet)
{
    if (!packet)
    {
        return 9999999;
    }

    FlowIdTag flowIdTag;
    if (packet->PeekPacketTag(flowIdTag))
    {
        return flowIdTag.GetFlowId();
    }

    const uint32_t packetFlowId = packet->FlowID;
    if (packetFlowId != 0 && packetFlowId != 9999999)
    {
        return packetFlowId;
    }

    RsvpFlowTag rsvpTag;
    if (packet->PeekPacketTag(rsvpTag))
    {
        if (rsvpTag.IsMrEnabled())
        {
            return 30000 + rsvpTag.GetMrPathId();
        }
        return 300;
    }

    return 9999999;
}

bool
IsHighPriorityUdpDataPacket(Ptr<const Packet> packet)
{
    if (!packet)
    {
        return false;
    }

    Ptr<Packet> copy = packet->Copy();
    Ipv4Header ipHeader;
    if (copy->GetSize() < ipHeader.GetSerializedSize() ||
        copy->RemoveHeader(ipHeader) == 0 ||
        ipHeader.GetProtocol() != UdpL4Protocol::PROT_NUMBER)
    {
        return false;
    }

    UdpHeader udpHeader;
    if (copy->GetSize() < udpHeader.GetSerializedSize() ||
        copy->RemoveHeader(udpHeader) == 0)
    {
        return false;
    }

    return udpHeader.GetDestinationPort() == 11000 || udpHeader.GetSourcePort() == 11000;
}

void
RecordMrSourceFirstHopTxTrace(uint32_t nodeId,
                              uint32_t ifIndex,
                              std::string deviceType,
                              std::string event,
                              uint32_t peerNodeId,
                              uint32_t peerIfIndex,
                              Ptr<const Packet> packet)
{
    const uint32_t flowId = ResolveTracePacketFlowId(packet);
    if (g_highPriorityTraceFlowIds.find(flowId) == g_highPriorityTraceFlowIds.end() &&
        !IsHighPriorityUdpDataPacket(packet))
    {
        return;
    }

    MrSourceFirstHopTraceRecord record;
    record.timeSeconds = Simulator::Now().GetSeconds();
    record.nodeId = nodeId;
    record.ifIndex = ifIndex;
    record.deviceType = std::move(deviceType);
    record.event = std::move(event);
    record.flowId = flowId;
    record.packetUid = packet ? packet->GetUid() : 0;
    record.peerNodeId = peerNodeId;
    record.peerIfIndex = peerIfIndex;
    record.expectedPathId = GetExpectedMrPathIdFromFlowId(flowId);
    record.expectedNextHopNodeId = GetExpectedFirstHopForMrFlowId(flowId);
    record.matchedExpectedFirstHop =
        record.expectedNextHopNodeId != UINT32_MAX && peerNodeId == record.expectedNextHopNodeId;
    record.isTargetFailedLink =
        (nodeId == 158 && peerNodeId == 143) || (nodeId == 143 && peerNodeId == 158);
    record.packetSize = packet ? packet->GetSize() : 0;
    TryPeekIpv4Addresses(packet, record.srcIp, record.dstIp);
    g_mrSourceFirstHopTraceRecords.push_back(record);
}

std::string
JoinUint32Set(const std::set<uint32_t>& values)
{
    if (values.empty())
    {
        return "none";
    }
    std::ostringstream oss;
    bool first = true;
    for (uint32_t value : values)
    {
        if (!first)
        {
            oss << '|';
        }
        first = false;
        oss << value;
    }
    return oss.str();
}

void
InstallMrSourceFirstHopTrace(const NodeContainer& allNodes)
{
    g_mrSourceFirstHopTraceRecords.clear();
    g_mrSourceFirstHopTraceInstallStats = MrSourceFirstHopTraceInstallStats{};

    const std::set<uint32_t> monitoredNodeIds{158, 143, 159, 172, 128, 144, 157};
    for (uint32_t i = 0; i < allNodes.GetN(); ++i)
    {
        Ptr<Node> node = allNodes.Get(i);
        if (!node || monitoredNodeIds.find(node->GetId()) == monitoredNodeIds.end())
        {
            continue;
        }
        ++g_mrSourceFirstHopTraceInstallStats.monitoredNodeCount;

        Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
        for (uint32_t d = 0; d < node->GetNDevices(); ++d)
        {
            Ptr<NetDevice> dev = node->GetDevice(d);
            if (!dev)
            {
                continue;
            }
            ++g_mrSourceFirstHopTraceInstallStats.monitoredDeviceCount;

            const int32_t ifSigned = ipv4 ? ipv4->GetInterfaceForDevice(dev) : -1;
            const uint32_t ifIndex = ifSigned >= 0 ? static_cast<uint32_t>(ifSigned) : d;
            uint32_t peerNodeId = UINT32_MAX;
            uint32_t peerIfIndex = UINT32_MAX;
            Ptr<Channel> channel = dev->GetChannel();
            if (channel)
            {
                for (uint32_t c = 0; c < channel->GetNDevices(); ++c)
                {
                    Ptr<NetDevice> peerDev = channel->GetDevice(c);
                    if (!peerDev || peerDev == dev || !peerDev->GetNode())
                    {
                        continue;
                    }
                    peerNodeId = peerDev->GetNode()->GetId();
                    Ptr<Ipv4> peerIpv4 = peerDev->GetNode()->GetObject<Ipv4>();
                    const int32_t peerIfSigned =
                        peerIpv4 ? peerIpv4->GetInterfaceForDevice(peerDev) : -1;
                    peerIfIndex =
                        peerIfSigned >= 0 ? static_cast<uint32_t>(peerIfSigned) : peerDev->GetIfIndex();
                    break;
                }
            }

            const std::string deviceType = dev->GetInstanceTypeId().GetName();
            const bool phyConnected = dev->TraceConnectWithoutContext(
                "PhyTxEnd",
                MakeBoundCallback(&RecordMrSourceFirstHopTxTrace,
                                  node->GetId(),
                                  ifIndex,
                                  deviceType,
                                  std::string("PhyTxEnd"),
                                  peerNodeId,
                                  peerIfIndex));
            if (phyConnected)
            {
                ++g_mrSourceFirstHopTraceInstallStats.phyTxEndConnectedCount;
            }

            const bool macConnected = dev->TraceConnectWithoutContext(
                "MacTx",
                MakeBoundCallback(&RecordMrSourceFirstHopTxTrace,
                                  node->GetId(),
                                  ifIndex,
                                  deviceType,
                                  std::string("MacTx"),
                                  peerNodeId,
                                  peerIfIndex));
            if (macConnected)
            {
                ++g_mrSourceFirstHopTraceInstallStats.macTxConnectedCount;
            }
        }
    }

    std::cout << "[MR源端第一跳诊断] installed monitoredNodeCount="
              << g_mrSourceFirstHopTraceInstallStats.monitoredNodeCount
              << " monitoredDeviceCount="
              << g_mrSourceFirstHopTraceInstallStats.monitoredDeviceCount
              << " phyTxEndConnectedCount="
              << g_mrSourceFirstHopTraceInstallStats.phyTxEndConnectedCount
              << " macTxConnectedCount="
              << g_mrSourceFirstHopTraceInstallStats.macTxConnectedCount
              << std::endl;
}

void
WriteMrSourceFirstHopTrace(const std::filesystem::path& csvPath,
                           const std::filesystem::path& summaryPath,
                           bool enableMrRsvp,
                           bool enableTargetedLinkFailure,
                           uint32_t targetFailureSrcNodeId,
                           uint32_t targetFailureDstNodeId,
                           double targetFailureDownSeconds,
                           double targetFailureUpSeconds)
{
    std::ofstream csv(csvPath, std::ios::out | std::ios::trunc);
    if (csv.is_open())
    {
        csv << "time,nodeId,ifIndex,deviceType,event,flowId,packetUid,srcIp,dstIp,"
               "peerNodeId,peerIfIndex,expectedPathId,expectedNextHopNodeId,"
               "matchedExpectedFirstHop,isTargetFailedLink,packetSize\n";
        csv << std::fixed << std::setprecision(9);
        for (const auto& r : g_mrSourceFirstHopTraceRecords)
        {
            csv << r.timeSeconds << ',' << r.nodeId << ',' << r.ifIndex << ','
                << r.deviceType << ',' << r.event << ',' << r.flowId << ','
                << r.packetUid << ',' << r.srcIp << ',' << r.dstIp << ','
                << (r.peerNodeId == UINT32_MAX ? std::string("none") : std::to_string(r.peerNodeId))
                << ','
                << (r.peerIfIndex == UINT32_MAX ? std::string("none") : std::to_string(r.peerIfIndex))
                << ',' << r.expectedPathId << ','
                << (r.expectedNextHopNodeId == UINT32_MAX ? std::string("none") : std::to_string(r.expectedNextHopNodeId))
                << ',' << (r.matchedExpectedFirstHop ? "true" : "false")
                << ',' << (r.isTargetFailedLink ? "true" : "false")
                << ',' << r.packetSize << '\n';
        }
    }

    struct FlowSummary
    {
        uint64_t txFromNode158{0};
        std::set<uint32_t> ifIndexes;
        std::set<uint32_t> peerNodes;
        bool matchedExpectedFirstHop{false};
    };
    std::map<uint32_t, FlowSummary> summaries;
    for (uint32_t flowId : {30001u, 30002u, 30003u})
    {
        summaries[flowId] = FlowSummary{};
    }
    for (const auto& r : g_mrSourceFirstHopTraceRecords)
    {
        auto it = summaries.find(r.flowId);
        if (it == summaries.end() || r.nodeId != 158)
        {
            continue;
        }
        it->second.txFromNode158++;
        it->second.ifIndexes.insert(r.ifIndex);
        if (r.peerNodeId != UINT32_MAX)
        {
            it->second.peerNodes.insert(r.peerNodeId);
        }
        it->second.matchedExpectedFirstHop =
            it->second.matchedExpectedFirstHop || r.matchedExpectedFirstHop;
    }
    uint64_t unknownHighPriorityTraceCount = 0;
    for (const auto& r : g_mrSourceFirstHopTraceRecords)
    {
        if (r.flowId == 9999999)
        {
            ++unknownHighPriorityTraceCount;
        }
    }

    std::string diagnosisConclusion = "no_source_first_hop_trace_records_need_routeoutput_or_socket_diagnostics";
    const uint64_t totalMrSourceTx =
        summaries[30001].txFromNode158 + summaries[30002].txFromNode158 + summaries[30003].txFromNode158;
    if (totalMrSourceTx > 0)
    {
        if (summaries[30002].txFromNode158 == 0 && summaries[30003].txFromNode158 == 0)
        {
            diagnosisConclusion = "mr_replicas_not_emitted_to_netdevice_or_unobservable_before_netdevice";
        }
        else if (!summaries[30002].peerNodes.empty() && !summaries[30003].peerNodes.empty() &&
                 summaries[30002].peerNodes.size() == 1 && summaries[30003].peerNodes.size() == 1 &&
                 *summaries[30002].peerNodes.begin() == 143 &&
                 *summaries[30003].peerNodes.begin() == 143)
        {
            diagnosisConclusion = "mr_replicas_emitted_but_source_first_hop_not_split";
        }
        else if (summaries[30002].matchedExpectedFirstHop &&
                 summaries[30003].matchedExpectedFirstHop)
        {
            diagnosisConclusion = "source_first_hop_split_ok_need_downstream_drop_diagnosis";
        }
        else
        {
            diagnosisConclusion = "source_first_hop_trace_inconclusive_need_routeoutput_or_socket_diagnostics";
        }
    }

    std::ofstream summary(summaryPath, std::ios::out | std::ios::trunc);
    if (!summary.is_open())
    {
        return;
    }
    summary << "[MR源端第一跳诊断]\n";
    summary << "enableMrRsvp=" << (enableMrRsvp ? "true" : "false") << "\n";
    summary << "enableTargetedLinkFailure=" << (enableTargetedLinkFailure ? "true" : "false")
            << "\n";
    summary << "targetFailureSrcNodeId=" << targetFailureSrcNodeId << "\n";
    summary << "targetFailureDstNodeId=" << targetFailureDstNodeId << "\n";
    summary << "targetFailureDownSeconds=" << targetFailureDownSeconds << "\n";
    summary << "targetFailureUpSeconds=" << targetFailureUpSeconds << "\n";
    summary << "sourceNodeId=158\n";
    summary << "expectedFlow30001FirstHop=143\n";
    summary << "expectedFlow30002FirstHop=159\n";
    summary << "expectedFlow30003FirstHop=172\n";
    summary << "monitoredNodeCount=" << g_mrSourceFirstHopTraceInstallStats.monitoredNodeCount << "\n";
    summary << "monitoredDeviceCount=" << g_mrSourceFirstHopTraceInstallStats.monitoredDeviceCount << "\n";
    summary << "phyTxEndConnectedCount=" << g_mrSourceFirstHopTraceInstallStats.phyTxEndConnectedCount << "\n";
    summary << "macTxConnectedCount=" << g_mrSourceFirstHopTraceInstallStats.macTxConnectedCount << "\n";
    summary << "traceRecordCount=" << g_mrSourceFirstHopTraceRecords.size() << "\n";
    summary << "unknownHighPriorityUdpTraceCount=" << unknownHighPriorityTraceCount << "\n";
    summary << "observedFlow30001TxCountFromNode158=" << summaries[30001].txFromNode158 << "\n";
    summary << "observedFlow30002TxCountFromNode158=" << summaries[30002].txFromNode158 << "\n";
    summary << "observedFlow30003TxCountFromNode158=" << summaries[30003].txFromNode158 << "\n";
    summary << "observedFlow30001IfIndexes=" << JoinUint32Set(summaries[30001].ifIndexes) << "\n";
    summary << "observedFlow30002IfIndexes=" << JoinUint32Set(summaries[30002].ifIndexes) << "\n";
    summary << "observedFlow30003IfIndexes=" << JoinUint32Set(summaries[30003].ifIndexes) << "\n";
    summary << "observedFlow30001PeerNodes=" << JoinUint32Set(summaries[30001].peerNodes) << "\n";
    summary << "observedFlow30002PeerNodes=" << JoinUint32Set(summaries[30002].peerNodes) << "\n";
    summary << "observedFlow30003PeerNodes=" << JoinUint32Set(summaries[30003].peerNodes) << "\n";
    summary << "flow30001MatchedExpectedFirstHop="
            << (summaries[30001].matchedExpectedFirstHop ? "true" : "false") << "\n";
    summary << "flow30002MatchedExpectedFirstHop="
            << (summaries[30002].matchedExpectedFirstHop ? "true" : "false") << "\n";
    summary << "flow30003MatchedExpectedFirstHop="
            << (summaries[30003].matchedExpectedFirstHop ? "true" : "false") << "\n";
    summary << "diagnosisConclusion=" << diagnosisConclusion << "\n";
}

void
WriteHighPriorityForwardTrace(
    const std::filesystem::path& csvPath,
    const std::filesystem::path& summaryPath,
    const std::vector<HighPriorityForwardTraceRecord>& records)
{
    std::ofstream csv(csvPath, std::ios::out | std::ios::trunc);
    if (csv.is_open())
    {
        csv << "time,flowId,sequence,packetUid,currentNodeId,srcIp,dstIp,deviceType,action,reason,outputPort,nextHopIp\n";
        for (const auto& r : records)
        {
            csv << std::fixed << std::setprecision(9) << r.timeSeconds << ","
                << r.flowId << ","
                << (r.hasSequence ? std::to_string(r.sequence) : "") << ","
                << r.packetUid << ","
                << r.currentNodeId << ","
                << r.srcIp << ","
                << r.dstIp << ","
                << r.deviceType << ","
                << r.action << ","
                << r.reason << ","
                << r.outputPort << ","
                << r.nextHopIp << "\n";
        }
    }

    std::unordered_map<std::string, uint64_t> reasonCounts;
    std::unordered_map<std::string, uint64_t> actionCounts;
    for (const auto& r : records)
    {
        reasonCounts[r.reason]++;
        actionCounts[r.action]++;
    }

    std::ofstream summary(summaryPath, std::ios::out | std::ios::trunc);
    if (summary.is_open())
    {
        summary << "[高优先级转发跟踪汇总]\n";
        summary << "记录数量 recordCount=" << records.size() << "\n";
        for (const auto& [action, count] : actionCounts)
        {
            summary << "action[" << action << "]=" << count << "\n";
        }
        for (const auto& [reason, count] : reasonCounts)
        {
            summary << "reason[" << reason << "]=" << count << "\n";
        }
    }
}

void
WriteHighPriorityQdiscQueueTrace(
    const std::filesystem::path& csvPath,
    const std::filesystem::path& summaryPath,
    const std::map<std::pair<uint32_t, uint32_t>, HighPriorityQdiscQueueTraceStats>& hopStatsMap)
{
    uint64_t totalSessionEnqueuedPackets = 0;
    uint64_t totalSessionDequeuedPackets = 0;
    uint64_t totalBestEffortEnqueuedPackets = 0;
    uint64_t totalBestEffortDequeuedPackets = 0;

    std::ofstream csv(csvPath, std::ios::out | std::ios::trunc);
    if (csv.is_open())
    {
        csv << "nodeId,interfaceIndex,sessionEnqueuedPackets,sessionEnqueuedBytes,sessionDequeuedPackets,sessionDequeuedBytes,bestEffortEnqueuedPackets,bestEffortEnqueuedBytes,bestEffortDequeuedPackets,bestEffortDequeuedBytes\n";
        for (const auto& [hop, stats] : hopStatsMap)
        {
            csv << hop.first << ","
                << hop.second << ","
                << stats.sessionEnqueuedPackets << ","
                << stats.sessionEnqueuedBytes << ","
                << stats.sessionDequeuedPackets << ","
                << stats.sessionDequeuedBytes << ","
                << stats.bestEffortEnqueuedPackets << ","
                << stats.bestEffortEnqueuedBytes << ","
                << stats.bestEffortDequeuedPackets << ","
                << stats.bestEffortDequeuedBytes << "\n";
        }
    }

    for (const auto& [hop, stats] : hopStatsMap)
    {
        (void)hop;
        totalSessionEnqueuedPackets += stats.sessionEnqueuedPackets;
        totalSessionDequeuedPackets += stats.sessionDequeuedPackets;
        totalBestEffortEnqueuedPackets += stats.bestEffortEnqueuedPackets;
        totalBestEffortDequeuedPackets += stats.bestEffortDequeuedPackets;
    }

    std::ofstream summary(summaryPath, std::ios::out | std::ios::trunc);
    if (summary.is_open())
    {
        summary << "[高优先级队列规则跟踪汇总]\n";
        summary << "跟踪跳数 trackedHopCount=" << hopStatsMap.size() << "\n";
        summary << "sessionEnqueuedPackets=" << totalSessionEnqueuedPackets << "\n";
        summary << "sessionDequeuedPackets=" << totalSessionDequeuedPackets << "\n";
        summary << "bestEffortEnqueuedPackets=" << totalBestEffortEnqueuedPackets << "\n";
        summary << "bestEffortDequeuedPackets=" << totalBestEffortDequeuedPackets << "\n";
    }
}

uint32_t
GetMrChildSessionIdLocal(uint32_t baseSessionId, uint32_t pathId)
{
    return baseSessionId * 100u + pathId;
}

uint32_t
GetMrDataPlaneFlowIdLocal(uint32_t baseFlowId, uint32_t pathId)
{
    return baseFlowId * 100u + pathId;
}

Ipv4Address
GetFirstNonLoopbackAddressLocal(Ptr<Node> node)
{
    Ptr<Ipv4> ipv4 = node ? node->GetObject<Ipv4>() : nullptr;
    if (!ipv4)
    {
        return Ipv4Address::GetAny();
    }

    for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
    {
        for (uint32_t addrIndex = 0; addrIndex < ipv4->GetNAddresses(ifIndex); ++addrIndex)
        {
            const Ipv4Address addr = ipv4->GetAddress(ifIndex, addrIndex).GetLocal();
            if (addr != Ipv4Address::GetAny() && addr != Ipv4Address::GetLoopback())
            {
                return addr;
            }
        }
    }
    return Ipv4Address::GetAny();
}

uint32_t
FindOutgoingInterfaceForNextHopLocal(Ptr<Node> node, Ipv4Address nextHop)
{
    Ptr<Ipv4> ipv4 = node ? node->GetObject<Ipv4>() : nullptr;
    if (!ipv4 || nextHop == Ipv4Address::GetAny())
    {
        return RsvpApp::RSVP_INVALID_INTERFACE;
    }

    // Find the interface by matching the nextHop IP against peer nodes' addresses.
    // Iterate through each NetDevice + Channel + peer, look up the peer's Ipv4
    // addresses, and return the interface whose peer owns the nextHop IP.
    for (uint32_t devIdx = 0; devIdx < node->GetNDevices(); ++devIdx)
    {
        Ptr<NetDevice> dev = node->GetDevice(devIdx);
        if (!dev) continue;
        Ptr<Channel> ch = dev->GetChannel();
        if (!ch) continue;
        for (uint32_t p = 0; p < ch->GetNDevices(); ++p)
        {
            Ptr<NetDevice> peerDev = ch->GetDevice(p);
            if (!peerDev || peerDev == dev) continue;
            Ptr<Node> peerNode = peerDev->GetNode();
            if (!peerNode) continue;
            Ptr<Ipv4> peerIpv4 = peerNode->GetObject<Ipv4>();
            if (!peerIpv4) continue;
            for (uint32_t ifIdx = 1; ifIdx < peerIpv4->GetNInterfaces(); ++ifIdx)
            {
                for (uint32_t a = 0; a < peerIpv4->GetNAddresses(ifIdx); ++a)
                {
                    if (peerIpv4->GetAddress(ifIdx, a).GetLocal() == nextHop)
                    {
                        int32_t localIf = ipv4->GetInterfaceForDevice(dev);
                        if (localIf >= 0) return static_cast<uint32_t>(localIf);
                    }
                }
            }
        }
    }

    // Fallback: longest-prefix subnet matching
    uint32_t bestIfIndex = RsvpApp::RSVP_INVALID_INTERFACE;
    uint32_t bestPrefixLen = 0;
    for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
    {
        for (uint32_t addrIndex = 0; addrIndex < ipv4->GetNAddresses(ifIndex); ++addrIndex)
        {
            Ipv4InterfaceAddress ifAddr = ipv4->GetAddress(ifIndex, addrIndex);
            Ipv4Address local = ifAddr.GetLocal();
            Ipv4Mask mask = ifAddr.GetMask();
            if (local.CombineMask(mask) == nextHop.CombineMask(mask))
            {
                uint32_t maskVal = mask.Get();
                uint32_t prefixLen = 0;
                while (maskVal & 0x80000000u) { ++prefixLen; maskVal <<= 1; }
                if (prefixLen > bestPrefixLen)
                {
                    bestPrefixLen = prefixLen;
                    bestIfIndex = ifIndex;
                }
            }
        }
    }
    return bestIfIndex;
}

bool
ResolveNextHopAddressOnLinkLocal(Ptr<Node> currentNode,
                                 Ptr<Node> nextNode,
                                 Ipv4Address& nextHopAddress)
{
    nextHopAddress = Ipv4Address::GetAny();
    if (!currentNode || !nextNode)
    {
        return false;
    }

    Ptr<Ipv4> nextIpv4 = nextNode->GetObject<Ipv4>();
    if (!nextIpv4)
    {
        return false;
    }

    for (uint32_t devIdx = 0; devIdx < currentNode->GetNDevices(); ++devIdx)
    {
        Ptr<NetDevice> currentDev = currentNode->GetDevice(devIdx);
        if (!currentDev)
        {
            continue;
        }

        Ptr<Channel> channel = currentDev->GetChannel();
        if (!channel)
        {
            continue;
        }

        for (uint32_t j = 0; j < channel->GetNDevices(); ++j)
        {
            Ptr<NetDevice> remoteDev = channel->GetDevice(j);
            if (!remoteDev || remoteDev == currentDev || remoteDev->GetNode() != nextNode)
            {
                continue;
            }

            const int32_t remoteIfIndexSigned = nextIpv4->GetInterfaceForDevice(remoteDev);
            if (remoteIfIndexSigned < 0)
            {
                continue;
            }

            const uint32_t remoteIfIndex = static_cast<uint32_t>(remoteIfIndexSigned);
            if (remoteIfIndex >= nextIpv4->GetNInterfaces())
            {
                continue;
            }

            for (uint32_t addrIndex = 0; addrIndex < nextIpv4->GetNAddresses(remoteIfIndex);
                 ++addrIndex)
            {
                const Ipv4Address candidate =
                    nextIpv4->GetAddress(remoteIfIndex, addrIndex).GetLocal();
                if (candidate != Ipv4Address::GetAny() &&
                    candidate != Ipv4Address::GetLoopback())
                {
                    nextHopAddress = candidate;
                    return true;
                }
            }
        }
    }

    return false;
}

bool
ResolveNextHopAddressAndOutInterfaceOnLinkLocal(Ptr<Node> currentNode,
                                                Ptr<Node> nextNode,
                                                Ipv4Address& nextHopAddress,
                                                uint32_t& outInterface)
{
    nextHopAddress = Ipv4Address::GetAny();
    outInterface = RsvpApp::RSVP_INVALID_INTERFACE;
    if (!currentNode || !nextNode)
    {
        return false;
    }

    Ptr<Ipv4> currentIpv4 = currentNode->GetObject<Ipv4>();
    Ptr<Ipv4> nextIpv4 = nextNode->GetObject<Ipv4>();
    if (!currentIpv4 || !nextIpv4)
    {
        return false;
    }

    for (uint32_t devIdx = 0; devIdx < currentNode->GetNDevices(); ++devIdx)
    {
        Ptr<NetDevice> currentDev = currentNode->GetDevice(devIdx);
        if (!currentDev)
        {
            continue;
        }

        const int32_t localIfIndexSigned = currentIpv4->GetInterfaceForDevice(currentDev);
        if (localIfIndexSigned < 0)
        {
            continue;
        }

        Ptr<Channel> channel = currentDev->GetChannel();
        if (!channel)
        {
            continue;
        }

        for (uint32_t j = 0; j < channel->GetNDevices(); ++j)
        {
            Ptr<NetDevice> remoteDev = channel->GetDevice(j);
            if (!remoteDev || remoteDev == currentDev || remoteDev->GetNode() != nextNode)
            {
                continue;
            }

            const int32_t remoteIfIndexSigned = nextIpv4->GetInterfaceForDevice(remoteDev);
            if (remoteIfIndexSigned < 0)
            {
                continue;
            }

            const uint32_t remoteIfIndex = static_cast<uint32_t>(remoteIfIndexSigned);
            if (remoteIfIndex >= nextIpv4->GetNInterfaces())
            {
                continue;
            }

            for (uint32_t addrIndex = 0; addrIndex < nextIpv4->GetNAddresses(remoteIfIndex);
                 ++addrIndex)
            {
                const Ipv4Address candidate =
                    nextIpv4->GetAddress(remoteIfIndex, addrIndex).GetLocal();
                if (candidate != Ipv4Address::GetAny() &&
                    candidate != Ipv4Address::GetLoopback())
                {
                    nextHopAddress = candidate;
                    outInterface = static_cast<uint32_t>(localIfIndexSigned);
                    return true;
                }
            }
        }
    }

    return false;
}

uint32_t
CountQosReservationsForSession(Ptr<RsvpQosState> qosState, uint32_t sessionId)
{
    if (!qosState)
    {
        return 0;
    }
    return qosState->CountReservationsForSession(sessionId);
}

NetDeviceContainer
CollectParticipatingIpv4NetDevices(const NodeContainer& nodes,
                                   const std::vector<std::vector<uint32_t>>& participatingIfs)
{
    NetDeviceContainer devices;
    std::set<Ptr<NetDevice>> seen;

    for (uint32_t nodeIndex = 0; nodeIndex < nodes.GetN() && nodeIndex < participatingIfs.size(); ++nodeIndex)
    {
        Ptr<Node> node = nodes.Get(nodeIndex);
        Ptr<Ipv4> ipv4 = node ? node->GetObject<Ipv4>() : nullptr;
        if (!ipv4)
        {
            continue;
        }

        for (uint32_t ifIndex : participatingIfs[nodeIndex])
        {
            if (ifIndex == 0 || ifIndex >= ipv4->GetNInterfaces())
            {
                continue;
            }

            Ptr<NetDevice> device = ipv4->GetNetDevice(ifIndex);
            if (device && seen.insert(device).second)
            {
                devices.Add(device);
            }
        }
    }

    return devices;
}

NetDeviceContainer
CollectAllIpv4NetDevices(const NodeContainer& nodes)
{
    NetDeviceContainer devices;
    std::set<Ptr<NetDevice>> seen;

    for (uint32_t nodeIndex = 0; nodeIndex < nodes.GetN(); ++nodeIndex)
    {
        Ptr<Node> node = nodes.Get(nodeIndex);
        Ptr<Ipv4> ipv4 = node ? node->GetObject<Ipv4>() : nullptr;
        if (!ipv4)
        {
            continue;
        }

        for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
        {
            Ptr<NetDevice> device = ipv4->GetNetDevice(ifIndex);
            if (device && seen.insert(device).second)
            {
                devices.Add(device);
            }
        }
    }

    return devices;
}

NetDeviceContainer
MergeUniqueNetDevices(const NetDeviceContainer& a, const NetDeviceContainer& b)
{
    NetDeviceContainer merged;
    std::set<Ptr<NetDevice>> seen;

    for (uint32_t i = 0; i < a.GetN(); ++i)
    {
        Ptr<NetDevice> device = a.Get(i);
        if (device && seen.insert(device).second)
        {
            merged.Add(device);
        }
    }

    for (uint32_t i = 0; i < b.GetN(); ++i)
    {
        Ptr<NetDevice> device = b.Get(i);
        if (device && seen.insert(device).second)
        {
            merged.Add(device);
        }
    }

    return merged;
}

struct FifoQueueDiscInstallSummary
{
    bool explicitFifoQueueDiscInstalled{false};
    uint32_t candidateDeviceCount{0};
    uint32_t fifoQueueDiscCount{0};
    uint32_t replacedRootQueueDiscCount{0};
    std::string queueDiscType{"ns3::FifoQueueDisc"};
};

FifoQueueDiscInstallSummary
InstallFifoQueueDiscs(NetDeviceContainer& devices)
{
    FifoQueueDiscInstallSummary summary;
    summary.candidateDeviceCount = devices.GetN();

    for (uint32_t i = 0; i < devices.GetN(); ++i)
    {
        Ptr<NetDevice> device = devices.Get(i);
        Ptr<Node> node = device ? device->GetNode() : nullptr;
        if (!device || !node)
        {
            continue;
        }

        TrafficControlHelper tch;
        Ptr<TrafficControlLayer> tc = node->GetObject<TrafficControlLayer>();
        if (tc && tc->GetRootQueueDiscOnDevice(device))
        {
            tch.Uninstall(device);
            summary.replacedRootQueueDiscCount++;
        }

        tch.SetRootQueueDisc("ns3::FifoQueueDisc",
                             "MaxSize",
                             QueueSizeValue(QueueSize("10000p")));
        QueueDiscContainer qdiscs = tch.Install(device);
        if (qdiscs.GetN() > 0 && qdiscs.Get(0))
        {
            summary.fifoQueueDiscCount++;
        }
    }

    summary.explicitFifoQueueDiscInstalled = summary.fifoQueueDiscCount > 0;
    return summary;
}

uint32_t
InstallRsvpSessionQueueDiscs(NetDeviceContainer& devices,
                             Ptr<RsvpQosState> qosState,
                             const std::string& labelPrefix)
{
    uint32_t installed = 0;

    for (uint32_t i = 0; i < devices.GetN(); ++i)
    {
        Ptr<NetDevice> device = devices.Get(i);
        Ptr<Node> node = device ? device->GetNode() : nullptr;
        Ptr<Ipv4> ipv4 = node ? node->GetObject<Ipv4>() : nullptr;
        if (!device || !node)
        {
            continue;
        }

        uint32_t ifIndex = 0;
        if (ipv4)
        {
            const int32_t signedIfIndex = ipv4->GetInterfaceForDevice(device);
            if (signedIfIndex >= 0)
            {
                ifIndex = static_cast<uint32_t>(signedIfIndex);
            }
        }
        if (ifIndex == 0)
        {
            ifIndex = device->GetIfIndex();
        }
        if (ifIndex == 0)
        {
            continue;
        }

        TrafficControlHelper tch;
        if (node)
        {
            Ptr<TrafficControlLayer> tc = node->GetObject<TrafficControlLayer>();
            if (tc && tc->GetRootQueueDiscOnDevice(device))
            {
                tch.Uninstall(device);
            }
        }
        tch.SetRootQueueDisc("ns3::RsvpSessionQueueDisc",
                             "InterfaceIndex", UintegerValue(ifIndex),
                             "BurstTime", TimeValue(MilliSeconds(100)),
                             "DefaultBucketBytes", UintegerValue(65536),
                             "PerSessionMaxSize", QueueSizeValue(QueueSize("1000p")),
                             "BestEffortMaxSize", QueueSizeValue(QueueSize("10000p")),
                             "EnableBorrowing", BooleanValue(false));

        QueueDiscContainer qdiscs = tch.Install(device);
        Ptr<RsvpSessionQueueDisc> qdisc = DynamicCast<RsvpSessionQueueDisc>(qdiscs.Get(0));
        if (qdisc)
        {
            qdisc->SetQosState(qosState);
            const uint32_t nodeId = node->GetId();
            qdisc->TraceConnectWithoutContext(
                "SessionPacketEnqueued",
                MakeBoundCallback(&RecordHighPrioritySessionPacketEnqueued, nodeId, ifIndex));
            qdisc->TraceConnectWithoutContext(
                "SessionPacketDequeued",
                MakeBoundCallback(&RecordHighPrioritySessionPacketDequeued, nodeId, ifIndex));
            qdisc->TraceConnectWithoutContext(
                "BestEffortPacketEnqueued",
                MakeBoundCallback(&RecordHighPriorityBestEffortPacketEnqueued, nodeId, ifIndex));
            qdisc->TraceConnectWithoutContext(
                "BestEffortPacketDequeued",
                MakeBoundCallback(&RecordHighPriorityBestEffortPacketDequeued, nodeId, ifIndex));
            ++installed;
        }
    }

    (void)labelPrefix;
    return installed;
}

void
ConfigureRsvpInterfaceCapacities(Ptr<RsvpApp> app, Ptr<Node> node, uint32_t capacityKbps)
{
    if (!app)
    {
        return;
    }
    app->SetTotalCapacity(capacityKbps);

    Ptr<Ipv4> ipv4 = node ? node->GetObject<Ipv4>() : nullptr;
    if (!ipv4)
    {
        return;
    }
    for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
    {
        app->SetInterfaceCapacity(ifIndex, capacityKbps);
    }
}

struct StaticRoutingProbe
{
    uint32_t totalSatellites{0};
    uint32_t satellitesWithStatic{0};
    std::vector<uint32_t> missingSatIds;
};


struct OspfDynamicMetricParams
{
    double delayWeight{0.5};
    double bandwidthWeight{0.5};

    uint32_t minMetric{1};
    uint32_t maxMetric{1000};
    uint32_t nonSatMetric{1000};

    double defaultCapacityBps{1e9};
    double minDelayMs{0.0};
    double maxDelayMs{50.0};
    double metricChangeHysteresisRatio{0.10};
    uint32_t metricChangeHysteresisAbsolute{2};
    double bandwidthSensitivityScale{1.0};

    uint32_t tsnSatelliteCount{0};
    uint32_t dgmSatelliteCount{0};
    uint32_t crossConstellationMetricPenalty{100000};

    bool dumpMetricDetails{true};
};

struct DirectedIslKey
{
    uint32_t src{0};
    uint32_t dst{0};

    bool operator==(const DirectedIslKey& other) const
    {
        return src == other.src && dst == other.dst;
    }

    bool operator!=(const DirectedIslKey& other) const
    {
        return !(*this == other);
    }
};

struct DirectedIslKeyHash
{
    std::size_t operator()(const DirectedIslKey& key) const
    {
        return (static_cast<std::size_t>(key.src) << 32) ^ static_cast<std::size_t>(key.dst);
    }
};

struct DirectedIslRuntimeState
{
    Ptr<NetDevice> localDev;
    Ptr<NetDevice> remoteDev;

    double capacityBps{0.0};
    double delayMs{0.0};

    uint64_t txBytesInWindow{0};
    double lastUsedBps{0.0};
    double lastRemainingBps{0.0};
    uint32_t lastMetricPreview{0};
    uint32_t initialMetric{0};
    uint32_t currentMetric{0};
    uint32_t previousMetric{0};
    uint32_t stableMetric{0};
    uint32_t previousStableMetric{0};
};

using DirectedIslStateMap =
    std::unordered_map<DirectedIslKey, DirectedIslRuntimeState, DirectedIslKeyHash>;

using EffectiveDirectedIslSet = std::unordered_set<DirectedIslKey, DirectedIslKeyHash>;

static DirectedIslStateMap g_directedIslStates;
static std::size_t g_expectedDirectedGraphEdges = 0;

struct GatewayAttachmentInfo
{
    uint32_t gatewayNodeId{0};
    uint32_t satelliteNodeId{0};
    Ipv4Address gatewayIp;
    int outputPort{-1};
};

struct UserAttachmentInfo
{
    uint32_t userNodeId{0};
    uint32_t satelliteNodeId{0};
    Ipv4Address userIp;
    int outputPort{-1};
};

struct FullSatelliteFibBuildResult
{
    std::vector<std::vector<std::string>> satelliteFlowtables;
    uint32_t totalSatellites{0};
    uint32_t reachableSatellitePairs{0};
    uint32_t unresolvedSatellitePairs{0};
    uint32_t satelliteDestinationEntries{0};
    uint32_t gatewayProjectionEntries{0};
    uint32_t gatewayProjectionSkipped{0};
    uint32_t userProjectionEntries{0};
    uint32_t userProjectionSkipped{0};
};

struct LiveOspfMetricUpdateProbeResult
{
    double probeStartTimeSeconds{0.0};
    double settleSeconds{0.0};

    uint64_t neighborCountBefore{0};
    uint64_t fullNeighborCountBefore{0};
    uint64_t neighborCountAfter{0};
    uint64_t fullNeighborCountAfter{0};

    uint32_t rawMetricChangedEdgeCount{0};
    uint32_t stableMetricChangedEdgeCount{0};
    uint32_t injectedMetricChangedEdgeCount{0};
    uint32_t acceptedByHysteresisCount{0};
    uint32_t suppressedByHysteresisCount{0};

    double maxUsedMbps{0.0};
    uint32_t maxStableMetric{0};

    bool metricUpdateCalled{false};

    uint32_t interfaceMetricHashChangedCount{0};
    uint32_t routerLsaMetricHashChangedCount{0};
    uint32_t lsdbMetricHashChangedCount{0};
    uint32_t l1SpfMetricHashChangedCount{0};
    uint32_t routingHashChangedCount{0};
    uint32_t exportedRouteHashChangedCount{0};

    uint32_t beforeRouterCount{0};
    uint32_t afterRouterCount{0};
    uint32_t changedRouterCount{0};
    std::vector<uint32_t> changedRouterIds;
};

struct LiveOspfMetricEdgeChangeSample
{
    uint32_t src{0};
    uint32_t dst{0};
    double usedMbps{0.0};
    double remainingMbps{0.0};
    uint32_t initialMetric{0};
    uint32_t rawMetric{0};
    uint32_t stableMetric{0};
    uint32_t previousStableMetric{0};
    uint32_t injectedMetric{0};
};

using LinkStateChangeCallback =
    std::function<void(const std::string&, double, uint32_t, uint32_t)>;

static LinkStateChangeCallback g_linkStateChangeCallback;

struct OspfConvergenceDigest
{
    std::unordered_map<uint32_t, uint64_t> routeSignatures;
    uint64_t controlPlaneHash{0};
    uint64_t totalFullNeighborCount{0};
    uint32_t routerCount{0};
    bool valid{false};
};

struct LinkEventFlowtableRefreshRuntime
{
    uint64_t latestEpoch{0};
    double lastAcceptedEventTimeSeconds{-1.0};
    std::string lastAcceptedEventState;

    uint64_t eventCount{0};
    uint64_t dedupIgnoredCount{0};
    uint64_t convergenceSuccessCount{0};
    uint64_t convergenceTimeoutCount{0};
    uint64_t flowtableApplyCount{0};
    uint64_t flowtableNoChangeSkipCount{0};
    uint64_t flowtableBuildFailureCount{0};

    uint64_t convergenceMeasuredCount{0};
    double sumConvergenceDelaySeconds{0.0};
    double minConvergenceDelaySeconds{std::numeric_limits<double>::infinity()};
    double maxConvergenceDelaySeconds{0.0};
    double lastConvergenceDelaySeconds{-1.0};
    std::vector<double> convergenceDelaySamples;
    std::vector<double> convergenceDelayDownSamples;
    std::vector<double> convergenceDelayUpSamples;

    uint64_t lastAppliedFlowtableHash{0};
    std::unordered_map<uint32_t, uint64_t> lastAppliedRouteSignatures;
};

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

void
NotifyLinkStateChanged(const std::string& state, Ptr<NetDevice> nd)
{
    if (!nd || !g_linkStateChangeCallback)
    {
        return;
    }
    g_linkStateChangeCallback(state,
                              Simulator::Now().GetSeconds(),
                              nd->GetNode()->GetId(),
                              nd->GetIfIndex());
}


// [SCHEDULED-LINK-FAILURE] 模拟 ISL 链路断开并恢复。
// 断开方式模仿 5x5 OSPF 示例：对链路两端 NetDevice 设置 ReceiveErrorModel，
// rate=1.0 表示全部接收错误；rate=0.0 表示恢复接收。
void
SetLinkDown (Ptr<OspfApp> app, Ptr<NetDevice> nd)
{
    if (!nd)
    {
        return;
    }

    Ptr<RateErrorModel> pem = CreateObject<RateErrorModel> ();
    pem->SetRate (1.0);
    nd->SetAttribute ("ReceiveErrorModel", PointerValue (pem));

    if (app)
    {
        app->HandleLLDown (nd);
    }

    // 同步IP层接口状态，使Ipv4StaticRouting能感知L2故障并切换备份路由
    Ptr<Node> node = nd->GetNode ();
    if (node)
    {
        Ptr<Ipv4> ipv4 = node->GetObject<Ipv4> ();
        if (ipv4)
        {
            int32_t ifIdx = ipv4->GetInterfaceForDevice (nd);
            if (ifIdx >= 0)
            {
                ipv4->SetDown (static_cast<uint32_t>(ifIdx));
            }
        }
    }

    std::cout << "[链路故障] 断开  time="
              << Simulator::Now ().GetSeconds ()
              << "s node=" << nd->GetNode ()->GetId ()
              << " devIf=" << nd->GetIfIndex ()
              << std::endl;
    NotifyLinkStateChanged("down", nd);
}

void
SetLinkUp (Ptr<NetDevice> nd)
{
    if (!nd)
    {
        return;
    }

    Ptr<RateErrorModel> pem = CreateObject<RateErrorModel> ();
    pem->SetRate (0.0);
    nd->SetAttribute ("ReceiveErrorModel", PointerValue (pem));

    // 恢复IP层接口状态
    Ptr<Node> node = nd->GetNode ();
    if (node)
    {
        Ptr<Ipv4> ipv4 = node->GetObject<Ipv4> ();
        if (ipv4)
        {
            int32_t ifIdx = ipv4->GetInterfaceForDevice (nd);
            if (ifIdx >= 0)
            {
                ipv4->SetUp (static_cast<uint32_t>(ifIdx));
            }
        }
    }

    std::cout << "[链路故障] 恢复  time="
              << Simulator::Now ().GetSeconds ()
              << "s node=" << nd->GetNode ()->GetId ()
              << " devIf=" << nd->GetIfIndex ()
              << std::endl;
    NotifyLinkStateChanged("up", nd);
}

Ptr<NetDevice>
GetPeerNetDeviceOnSameChannel (Ptr<NetDevice> nd)
{
    if (!nd || !nd->GetChannel ())
    {
        return nullptr;
    }

    Ptr<Channel> channel = nd->GetChannel ();
    for (uint32_t i = 0; i < channel->GetNDevices (); ++i)
    {
        Ptr<NetDevice> peer = channel->GetDevice (i);
        if (peer && peer != nd)
        {
            return peer;
        }
    }

    return nullptr;
}

void
ScheduleLinkUpForIslPair(const std::pair<Ptr<NetDevice>, Ptr<NetDevice>>& linkPair)
{
    Ptr<NetDevice> ndA = linkPair.first;
    Ptr<NetDevice> ndB = linkPair.second;
    if (!ndA || !ndB)
    {
        return;
    }
    SetLinkUp(ndA);
    SetLinkUp(ndB);
}

void
ScheduleLinkDownForIslPair(const std::pair<Ptr<NetDevice>, Ptr<NetDevice>>& linkPair)
{
    Ptr<NetDevice> ndA = linkPair.first;
    Ptr<NetDevice> ndB = linkPair.second;
    if (!ndA || !ndB)
    {
        return;
    }

    Ptr<OspfApp> appA = FindOspfApp(ndA->GetNode());
    Ptr<OspfApp> appB = FindOspfApp(ndB->GetNode());
    SetLinkDown(appA, ndA);
    SetLinkDown(appB, ndB);
}

std::vector<std::pair<Ptr<NetDevice>, Ptr<NetDevice>>>
CollectUniqueIslPairs(const NetDeviceContainer& islDevices, uint32_t* unresolvedPeerCount)
{
    if (unresolvedPeerCount)
    {
        *unresolvedPeerCount = 0;
    }

    std::set<std::pair<std::pair<uint32_t, uint32_t>, std::pair<uint32_t, uint32_t>>> seenLinks;
    std::vector<std::pair<Ptr<NetDevice>, Ptr<NetDevice>>> uniquePairs;
    uniquePairs.reserve(islDevices.GetN() / 2 + 1);

    for (uint32_t i = 0; i < islDevices.GetN (); ++i)
    {
        Ptr<NetDevice> ndA = islDevices.Get (i);
        Ptr<NetDevice> ndB = GetPeerNetDeviceOnSameChannel (ndA);
        if (!ndA || !ndB)
        {
            if (unresolvedPeerCount)
            {
                (*unresolvedPeerCount)++;
            }
            continue;
        }

        const std::pair<uint32_t, uint32_t> endpointA{ndA->GetNode()->GetId(), ndA->GetIfIndex()};
        const std::pair<uint32_t, uint32_t> endpointB{ndB->GetNode()->GetId(), ndB->GetIfIndex()};
        const auto linkKey = endpointA < endpointB ? std::make_pair(endpointA, endpointB)
                                                   : std::make_pair(endpointB, endpointA);
        if (!seenLinks.insert(linkKey).second)
        {
            continue;
        }

        uniquePairs.emplace_back(ndA, ndB);
    }

    return uniquePairs;
}

struct TargetedIslFailureResult
{
    bool found{false};
    bool applied{false};
    uint32_t targetSrcNodeId{0};
    uint32_t targetDstNodeId{0};
    uint32_t matchedSrcNodeId{0};
    uint32_t matchedDstNodeId{0};
    uint32_t matchedSrcIfIndex{UINT32_MAX};
    uint32_t matchedDstIfIndex{UINT32_MAX};
    uint32_t totalResolvedLinks{0};
    uint32_t unresolvedPeerCount{0};
};

TargetedIslFailureResult
FindDirectedIslPairByNodeIds(
    const NetDeviceContainer& islDevices,
    uint32_t targetSrcNodeId,
    uint32_t targetDstNodeId,
    std::pair<Ptr<NetDevice>, Ptr<NetDevice>>* matchedPair)
{
    TargetedIslFailureResult result;
    result.targetSrcNodeId = targetSrcNodeId;
    result.targetDstNodeId = targetDstNodeId;

    uint32_t unresolvedPeerCount = 0;
    auto uniquePairs = CollectUniqueIslPairs(islDevices, &unresolvedPeerCount);
    result.totalResolvedLinks = uniquePairs.size();
    result.unresolvedPeerCount = unresolvedPeerCount;

    for (const auto& linkPair : uniquePairs)
    {
        Ptr<NetDevice> ndA = linkPair.first;
        Ptr<NetDevice> ndB = linkPair.second;
        if (!ndA || !ndB || !ndA->GetNode() || !ndB->GetNode())
        {
            continue;
        }

        const uint32_t nodeA = ndA->GetNode()->GetId();
        const uint32_t nodeB = ndB->GetNode()->GetId();
        const bool forwardMatch = (nodeA == targetSrcNodeId && nodeB == targetDstNodeId);
        const bool reverseMatch = (nodeA == targetDstNodeId && nodeB == targetSrcNodeId);
        if (!forwardMatch && !reverseMatch)
        {
            continue;
        }

        result.found = true;
        if (forwardMatch)
        {
            result.matchedSrcNodeId = nodeA;
            result.matchedDstNodeId = nodeB;
            result.matchedSrcIfIndex = ndA->GetIfIndex();
            result.matchedDstIfIndex = ndB->GetIfIndex();
        }
        else
        {
            result.matchedSrcNodeId = nodeB;
            result.matchedDstNodeId = nodeA;
            result.matchedSrcIfIndex = ndB->GetIfIndex();
            result.matchedDstIfIndex = ndA->GetIfIndex();
        }

        if (matchedPair)
        {
            *matchedPair = linkPair;
        }
        return result;
    }

    return result;
}

void
WriteTargetedFailureSummary(const std::filesystem::path& outputPath,
                            bool enableTargetedLinkFailure,
                            const TargetedIslFailureResult& result,
                            double targetFailureDownSeconds,
                            double targetFailureUpSeconds)
{
    std::filesystem::create_directories(outputPath.parent_path());
    std::ofstream out(outputPath, std::ios::out | std::ios::trunc);
    if (!out.is_open())
    {
        std::cerr << "[定向链路故障][targeted-link-failure] 无法写入总结文件: "
                  << outputPath << std::endl;
        return;
    }

    out << "scenario=multi_mr_rsvp_mgt\n";
    out << "enableTargetedLinkFailure=" << (enableTargetedLinkFailure ? "true" : "false")
        << "\n";
    out << "targetFailureSrcNodeId=" << result.targetSrcNodeId << "\n";
    out << "targetFailureDstNodeId=" << result.targetDstNodeId << "\n";
    out << "targetFailureDownSeconds=" << targetFailureDownSeconds << "\n";
    out << "targetFailureUpSeconds=" << targetFailureUpSeconds << "\n";
    out << "directedFailureFound=" << (result.found ? "true" : "false") << "\n";
    out << "directedFailureApplied=" << (result.applied ? "true" : "false") << "\n";
    out << "matchedSrcNodeId=" << (result.found ? std::to_string(result.matchedSrcNodeId) : "none")
        << "\n";
    out << "matchedDstNodeId=" << (result.found ? std::to_string(result.matchedDstNodeId) : "none")
        << "\n";
    out << "matchedSrcIfIndex="
        << (result.found ? std::to_string(result.matchedSrcIfIndex) : "none") << "\n";
    out << "matchedDstIfIndex="
        << (result.found ? std::to_string(result.matchedDstIfIndex) : "none") << "\n";
    out << "totalResolvedIslLinks=" << result.totalResolvedLinks << "\n";
    out << "unresolvedPeerCount=" << result.unresolvedPeerCount << "\n";
    out << "failureMode=single targeted ISL down/up\n";
    out << "randomFailureDisabled=" << (enableTargetedLinkFailure ? "true" : "false") << "\n";
}

TargetedIslFailureResult
ScheduleTargetedIslLinkFailureAndRecovery(const NetDeviceContainer& islDevices,
                                          uint32_t targetSrcNodeId,
                                          uint32_t targetDstNodeId,
                                          double downSeconds,
                                          double upSeconds)
{
    TargetedIslFailureResult result;
    result.targetSrcNodeId = targetSrcNodeId;
    result.targetDstNodeId = targetDstNodeId;

    if (upSeconds <= downSeconds)
    {
        std::cerr << "[定向链路故障][targeted-link-failure] 非法时间窗口："
                  << " targetFailureUpSeconds=" << upSeconds
                  << " <= targetFailureDownSeconds=" << downSeconds << std::endl;
        return result;
    }

    std::pair<Ptr<NetDevice>, Ptr<NetDevice>> matchedPair;
    result = FindDirectedIslPairByNodeIds(
        islDevices, targetSrcNodeId, targetDstNodeId, &matchedPair);

    std::cout << "[定向链路故障][targeted-link-failure] enableTargetedLinkFailure=true"
              << " targetFailureSrcNodeId=" << targetSrcNodeId
              << " targetFailureDstNodeId=" << targetDstNodeId
              << " targetFailureDownSeconds=" << downSeconds
              << " targetFailureUpSeconds=" << upSeconds
              << " found=" << (result.found ? "true" : "false")
              << " totalResolvedLinks=" << result.totalResolvedLinks
              << " unresolvedPeerCount=" << result.unresolvedPeerCount
              << std::endl;

    if (!result.found)
    {
        std::cerr << "[定向链路故障][targeted-link-failure] warning: 未找到目标物理ISL链路 "
                  << targetSrcNodeId << " -> " << targetDstNodeId
                  << "，不会执行定向断链。" << std::endl;
        return result;
    }

    result.applied = true;
    std::cout << "[定向链路故障][targeted-link-failure] matchedSrcNodeId="
              << result.matchedSrcNodeId
              << " matchedDstNodeId=" << result.matchedDstNodeId
              << " srcIfIndex=" << result.matchedSrcIfIndex
              << " dstIfIndex=" << result.matchedDstIfIndex
              << " applied=true" << std::endl;

    Simulator::Schedule(Seconds(downSeconds), &ScheduleLinkDownForIslPair, matchedPair);
    Simulator::Schedule(Seconds(upSeconds), &ScheduleLinkUpForIslPair, matchedPair);
    return result;
}

struct PeriodicIslFailureRuntime
{
    std::vector<std::pair<Ptr<NetDevice>, Ptr<NetDevice>>> uniqueIslPairs;
    std::set<uint32_t> prevFailedIndices;
    Ptr<UniformRandomVariable> rv;
    double failureProbability{0.0};
    double cyclePeriodSeconds{0.0};
    double stopSeconds{0.0};
    uint64_t cycleIndex{0};
};

void
RunPeriodicIslFailureCycle(const std::shared_ptr<PeriodicIslFailureRuntime>& runtime)
{
    if (!runtime)
    {
        return;
    }

    const double nowSeconds = Simulator::Now().GetSeconds();
    if (nowSeconds >= runtime->stopSeconds - 1e-9)
    {
        return;
    }

    // 增量差异更新：先抽签确定本周期需断开的链路集合，再对比旧集合，
    // 只对状态变化的链路执行 SetLinkUp/SetLinkDown，消除"先恢复再断开"之间的连通窗口。
    std::set<uint32_t> currFailedIndices;
    for (uint32_t idx = 0; idx < runtime->uniqueIslPairs.size(); ++idx)
    {
        const double draw = runtime->rv->GetValue(0.0, 1.0);
        if (draw >= runtime->failureProbability)
        {
            continue;
        }
        currFailedIndices.insert(idx);
    }

    uint32_t recoveredCount = 0;
    uint32_t newlyBrokenCount = 0;
    uint32_t stayedDownCount = 0;

    // 恢复：在旧集合中但不在新集合中的链路
    for (uint32_t index : runtime->prevFailedIndices)
    {
        if (index >= runtime->uniqueIslPairs.size())
        {
            continue;
        }
        if (currFailedIndices.find(index) == currFailedIndices.end())
        {
            ScheduleLinkUpForIslPair(runtime->uniqueIslPairs[index]);
            recoveredCount++;
        }
        else
        {
            stayedDownCount++;
        }
    }

    // 断开：在新集合中但不在旧集合中的链路
    for (uint32_t index : currFailedIndices)
    {
        if (runtime->prevFailedIndices.find(index) == runtime->prevFailedIndices.end())
        {
            ScheduleLinkDownForIslPair(runtime->uniqueIslPairs[index]);
            newlyBrokenCount++;
        }
    }

    std::cout << "[链路故障] 周期 cycle="
              << runtime->cycleIndex
              << " time=" << nowSeconds
              << " 恢复链路数 recoveredLinks=" << recoveredCount
              << " 新断开链路数 newlyBrokenLinks=" << newlyBrokenCount
              << " 保持断开链路数 stayedDownLinks=" << stayedDownCount
              << " 断开链路总数 totalDownLinks=" << currFailedIndices.size()
              << " 链路总数 totalLinks=" << runtime->uniqueIslPairs.size()
              << " 概率 probability=" << runtime->failureProbability
              << std::endl;

    runtime->prevFailedIndices = std::move(currFailedIndices);
    runtime->cycleIndex++;

    const double nextCycleTime = nowSeconds + runtime->cyclePeriodSeconds;
    if (nextCycleTime < runtime->stopSeconds - 1e-9)
    {
        Simulator::Schedule(Seconds(runtime->cyclePeriodSeconds),
                            &RunPeriodicIslFailureCycle,
                            runtime);
    }
}

void
FinalizePeriodicIslFailures(const std::shared_ptr<PeriodicIslFailureRuntime>& runtime)
{
    if (!runtime)
    {
        return;
    }

    uint32_t recoveredCount = 0;
    for (uint32_t index : runtime->prevFailedIndices)
    {
        if (index >= runtime->uniqueIslPairs.size())
        {
            continue;
        }
        ScheduleLinkUpForIslPair(runtime->uniqueIslPairs[index]);
        recoveredCount++;
    }
    runtime->prevFailedIndices.clear();

    std::cout << "[链路故障] 周期结束恢复，time="
              << Simulator::Now().GetSeconds()
              << " 恢复链路数 recoveredLinks=" << recoveredCount
              << std::endl;
}

void
SchedulePeriodicIslLinkFailureAndRecovery(const NetDeviceContainer& islDevices,
                                          double failureProbability,
                                          double cyclePeriodSeconds,
                                          double startSeconds,
                                          double stopSeconds)
{
    if (failureProbability < 0.0 || failureProbability > 1.0)
    {
        std::cerr << "[链路故障] 非法 failureProbability=" << failureProbability
                  << " （必须在[0,1]范围内）" << std::endl;
        return;
    }
    if (cyclePeriodSeconds <= 0.0)
    {
        std::cerr << "[链路故障] 非法 周期秒数 cyclePeriodSeconds=" << cyclePeriodSeconds
                  << " （必须大于0）" << std::endl;
        return;
    }
    if (stopSeconds <= startSeconds)
    {
        std::cerr << "[链路故障] 非法时间窗口：stopSeconds <= startSeconds ("
                  << stopSeconds << " <= " << startSeconds << ")" << std::endl;
        return;
    }

    uint32_t unresolvedPeerCount = 0;
    auto uniquePairs = CollectUniqueIslPairs(islDevices, &unresolvedPeerCount);
    auto runtime = std::make_shared<PeriodicIslFailureRuntime>();
    runtime->uniqueIslPairs = std::move(uniquePairs);
    runtime->rv = CreateObject<UniformRandomVariable>();
    runtime->failureProbability = failureProbability;
    runtime->cyclePeriodSeconds = cyclePeriodSeconds;
    runtime->stopSeconds = stopSeconds;
    runtime->cycleIndex = 0;

    std::cout << "[链路故障] 周期链路故障调度已启用："
              << "已解析链路数 totalResolvedLinks=" << runtime->uniqueIslPairs.size()
              << " 未解析对端数量 unresolvedPeerCount=" << unresolvedPeerCount
              << " 概率 probability=" << failureProbability
              << " 周期秒数 cyclePeriodSeconds=" << cyclePeriodSeconds
              << " 开始时间 startSeconds=" << startSeconds
              << " 停止时间 stopSeconds=" << stopSeconds
              << std::endl;

    if (runtime->uniqueIslPairs.empty())
    {
        std::cout << "[链路故障] 没有解析到ISL链路对，跳过周期性链路故障调度。" << std::endl;
        return;
    }

    Simulator::Schedule(Seconds(startSeconds), &RunPeriodicIslFailureCycle, runtime);
    Simulator::Schedule(Seconds(stopSeconds), &FinalizePeriodicIslFailures, runtime);
}

StaticRoutingProbe
ProbeStaticRoutingAvailability(const NodeContainer& satellites)
{
    StaticRoutingProbe result;
    result.totalSatellites = satellites.GetN();

    Ipv4StaticRoutingHelper helper;
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        Ptr<Ipv4> ipv4 = sat ? sat->GetObject<Ipv4>() : nullptr;
        Ptr<Ipv4StaticRouting> routing = ipv4 ? helper.GetStaticRouting(ipv4) : nullptr;
        if (routing)
        {
            ++result.satellitesWithStatic;
        }
        else if (sat)
        {
            result.missingSatIds.push_back(sat->GetId());
        }
    }
    return result;
}

uint64_t
HashRouteEntries(const std::vector<OspfApp::ExportedRouteEntry>& routes)
{
    std::vector<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, bool, bool>> normalized;
    normalized.reserve(routes.size());
    for (const auto& route : routes)
    {
        normalized.emplace_back(route.dest.Get(),
                                route.mask.Get(),
                                route.gateway.Get(),
                                route.interfaceIndex,
                                route.metric,
                                route.isHost,
                                route.isGateway);
    }
    std::sort(normalized.begin(), normalized.end());

    uint64_t hash = 1469598103934665603ULL;
    for (const auto& item : normalized)
    {
        const uint64_t values[] = {
            static_cast<uint64_t>(std::get<0>(item)),
            static_cast<uint64_t>(std::get<1>(item)),
            static_cast<uint64_t>(std::get<2>(item)),
            static_cast<uint64_t>(std::get<3>(item)),
            static_cast<uint64_t>(std::get<4>(item)),
            static_cast<uint64_t>(std::get<5>(item)),
            static_cast<uint64_t>(std::get<6>(item))};
        for (uint64_t value : values)
        {
            hash ^= value;
            hash *= 1099511628211ULL;
        }
    }
    return hash;
}

void
CaptureRouteSignatures(const NodeContainer& satellites,
                       std::unordered_map<uint32_t, uint64_t>* out)
{
    if (!out)
    {
        return;
    }
    out->clear();
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        Ptr<OspfApp> app = FindOspfApp(sat);
        if (!app)
        {
            continue;
        }
        (*out)[sat->GetId()] = HashRouteEntries(app->ExportRoutes());
    }
}

uint32_t
CountChangedHashes(const std::unordered_map<uint32_t, uint64_t>& before,
                   const std::unordered_map<uint32_t, uint64_t>& after)
{
    uint32_t changed = 0;
    for (const auto& [id, beforeHash] : before)
    {
        auto it = after.find(id);
        if (it == after.end())
        {
            continue;
        }
        if (it->second != beforeHash)
        {
            ++changed;
        }
    }
    return changed;
}

bool
CaptureOspfConvergenceDigest(const NodeContainer& satellites, OspfConvergenceDigest* out)
{
    if (!out)
    {
        return false;
    }

    out->routeSignatures.clear();
    out->controlPlaneHash = 1469598103934665603ULL;
    out->totalFullNeighborCount = 0;
    out->routerCount = 0;
    out->valid = false;

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        Ptr<OspfApp> app = FindOspfApp(sat);
        if (!app || !sat)
        {
            continue;
        }

        const uint32_t satId = sat->GetId();
        const uint64_t routeHash = HashRouteEntries(app->ExportRoutes());
        const auto snapshot = app->GetDebugSnapshot();
        out->routeSignatures[satId] = routeHash;
        out->totalFullNeighborCount += snapshot.fullNeighborCount;
        out->routerCount += 1;

        const uint64_t mixValues[] = {
            static_cast<uint64_t>(satId),
            routeHash,
            snapshot.localMetricHash,
            snapshot.routerLsaType1MetricHash,
            snapshot.lsdbHash,
            snapshot.l1DistanceMetricHash,
            snapshot.routingHash,
            static_cast<uint64_t>(snapshot.neighborCount),
            static_cast<uint64_t>(snapshot.fullNeighborCount)};
        for (uint64_t value : mixValues)
        {
            out->controlPlaneHash ^= value;
            out->controlPlaneHash *= 1099511628211ULL;
        }
    }

    out->valid = !out->routeSignatures.empty();
    return out->valid;
}

bool
IsOspfConvergenceDigestStable(const OspfConvergenceDigest& lhs,
                              const OspfConvergenceDigest& rhs)
{
    if (!lhs.valid || !rhs.valid)
    {
        return false;
    }
    return lhs.routerCount == rhs.routerCount &&
           lhs.totalFullNeighborCount == rhs.totalFullNeighborCount &&
           lhs.controlPlaneHash == rhs.controlPlaneHash &&
           lhs.routeSignatures == rhs.routeSignatures;
}

uint64_t
HashSatelliteFlowtables(const std::vector<std::vector<std::string>>& flowtables)
{
    uint64_t hash = 1469598103934665603ULL;
    for (uint32_t satId = 0; satId < flowtables.size(); ++satId)
    {
        hash ^= satId;
        hash *= 1099511628211ULL;
        for (const auto& entry : flowtables[satId])
        {
            for (unsigned char ch : entry)
            {
                hash ^= static_cast<uint64_t>(ch);
                hash *= 1099511628211ULL;
            }
            hash ^= static_cast<uint64_t>('\n');
            hash *= 1099511628211ULL;
        }
    }
    return hash;
}

std::vector<LiveOspfMetricEdgeChangeSample>
CollectDirectedIslMetricSamples(const OspfApp::MetricsAdjList& injectedMetrics,
                               uint32_t maxSamples)
{
    std::vector<LiveOspfMetricEdgeChangeSample> samples;
    samples.reserve(std::min<uint32_t>(maxSamples, static_cast<uint32_t>(g_directedIslStates.size())));

    for (const auto& [key, state] : g_directedIslStates)
    {
        LiveOspfMetricEdgeChangeSample sample;
        sample.src = key.src;
        sample.dst = key.dst;
        sample.usedMbps = state.lastUsedBps / 1e6;
        sample.remainingMbps = state.lastRemainingBps / 1e6;
        sample.initialMetric = state.initialMetric;
        sample.rawMetric = state.currentMetric;
        sample.stableMetric = state.stableMetric;
        sample.previousStableMetric = state.previousStableMetric;
        sample.injectedMetric = 0;

        if (sample.src < injectedMetrics.size())
        {
            const auto& row = injectedMetrics[sample.src];
            for (const auto& [nbr, metric] : row)
            {
                if (nbr == sample.dst)
                {
                    sample.injectedMetric = metric;
                    break;
                }
            }
        }

        if (sample.rawMetric != sample.initialMetric ||
            sample.stableMetric != sample.initialMetric ||
            (sample.injectedMetric != 0 && sample.injectedMetric != sample.initialMetric))
        {
            samples.push_back(sample);
        }
    }

    std::sort(samples.begin(), samples.end(), [](const auto& a, const auto& b) {
        if (a.src != b.src)
        {
            return a.src < b.src;
        }
        return a.dst < b.dst;
    });

    if (samples.size() > maxSamples)
    {
        samples.resize(maxSamples);
    }

    return samples;
}


std::vector<std::vector<uint32_t>>
BuildParticipatingIslInterfaces(
    const NodeContainer& satellites,
    const Graph& graph,
    const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe)
{
    // multi_mr_rsvp 新版要求 TSN + DGM 都进入 OSPF，并额外安装 TX-YG
    // 跨星座 P2P 链路。跨星座链路不一定存在于旧的 Python/NOCC 图对象中，
    // 因此这里不再用 Graph 过滤接口，而是直接以 OspfProbeHelper 探测到的
    // 实际卫星-卫星 IPv4 邻接作为 OSPF 参与接口。
    (void)graph;

    std::vector<std::vector<uint32_t>> participatingIfs(satellites.GetN());
    std::unordered_set<uint32_t> satelliteNodeIds;
    satelliteNodeIds.reserve(satellites.GetN());
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        if (sat)
        {
            satelliteNodeIds.insert(sat->GetId());
        }
    }

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        if (!sat)
        {
            continue;
        }

        const uint32_t satId = sat->GetId();
        auto ifMapIt = neighborProbe.satIfaceToNeighborSat.find(satId);
        if (ifMapIt == neighborProbe.satIfaceToNeighborSat.end())
        {
            continue;
        }

        for (const auto& [ifIndex, neighborSatId] : ifMapIt->second)
        {
            if (neighborSatId != satId &&
                satelliteNodeIds.find(neighborSatId) != satelliteNodeIds.end())
            {
                participatingIfs[i].push_back(ifIndex);
            }
        }
        std::sort(participatingIfs[i].begin(), participatingIfs[i].end());
        participatingIfs[i].erase(std::unique(participatingIfs[i].begin(),
                                             participatingIfs[i].end()),
                                  participatingIfs[i].end());
    }

    return participatingIfs;
}

double
GetDeviceDataRateBps(Ptr<NetDevice> dev, double fallbackBps)
{
    if (!dev)
    {
        return fallbackBps;
    }

    DataRateValue rateValue;
    if (dev->GetAttributeFailSafe("DataRate", rateValue))
    {
        return static_cast<double>(rateValue.Get().GetBitRate());
    }

    Ptr<PointToPointNetDevice> p2pDev = DynamicCast<PointToPointNetDevice>(dev);
    if (p2pDev)
    {
        p2pDev->GetAttribute("DataRate", rateValue);
        return static_cast<double>(rateValue.Get().GetBitRate());
    }

    return fallbackBps;
}

double
GetChannelDelayMs(Ptr<Channel> channel, double fallbackMs)
{
    if (!channel)
    {
        return fallbackMs;
    }

    TimeValue delayValue;
    if (channel->GetAttributeFailSafe("Delay", delayValue))
    {
        return delayValue.Get().GetSeconds() * 1000.0;
    }

    Ptr<PointToPointChannel> p2pChannel = DynamicCast<PointToPointChannel>(channel);
    if (p2pChannel)
    {
        return p2pChannel->GetDelay().GetSeconds() * 1000.0;
    }

    return fallbackMs;
}

uint32_t
ComputeDelayResidualBandwidthMetric(double delayMs,
                                    double capacityBps,
                                    double remainingBps,
                                    const OspfDynamicMetricParams& params)
{
    if (capacityBps <= 0.0)
    {
        capacityBps = params.defaultCapacityBps;
    }

    const double remainingRatio =
        capacityBps > 0.0 ? std::clamp(remainingBps / capacityBps, 0.0, 1.0) : 0.0;
    const double bandwidthPenalty =
        std::clamp((1.0 - remainingRatio) * params.bandwidthSensitivityScale, 0.0, 1.0);

    double delayNorm = 0.0;
    if (params.maxDelayMs > params.minDelayMs)
    {
        delayNorm = std::clamp((delayMs - params.minDelayMs) /
                                   (params.maxDelayMs - params.minDelayMs),
                               0.0,
                               1.0);
    }

    const double score = params.delayWeight * delayNorm + params.bandwidthWeight * bandwidthPenalty;
    const uint32_t lower = std::min(params.minMetric, params.maxMetric);
    const uint32_t upper = std::max(params.minMetric, params.maxMetric);
    const double span = static_cast<double>(upper - lower);
    const uint32_t metric =
        lower + static_cast<uint32_t>(std::round(std::clamp(score, 0.0, 1.0) * span));

    return std::clamp(metric, lower, upper);
}

bool
ShouldAcceptMetricChange(uint32_t oldMetric,
                         uint32_t newMetric,
                         const OspfDynamicMetricParams& params)
{
    if (oldMetric == 0)
    {
        return true;
    }

    const uint32_t absDiff =
        oldMetric > newMetric ? oldMetric - newMetric : newMetric - oldMetric;
    const double ratio = static_cast<double>(absDiff) / static_cast<double>(oldMetric);

    return absDiff >= params.metricChangeHysteresisAbsolute ||
           ratio >= params.metricChangeHysteresisRatio;
}


bool
IsTsnDgmCrossConstellationEdge(uint32_t srcNodeId,
                               uint32_t dstNodeId,
                               const OspfDynamicMetricParams& params)
{
    if (params.tsnSatelliteCount == 0 || params.dgmSatelliteCount == 0)
    {
        return false;
    }
    const uint32_t tsnBegin = 0;
    const uint32_t tsnEnd = params.tsnSatelliteCount;
    const uint32_t dgmBegin = params.tsnSatelliteCount;
    const uint32_t dgmEnd = params.tsnSatelliteCount + params.dgmSatelliteCount;

    const bool srcIsTsn = srcNodeId >= tsnBegin && srcNodeId < tsnEnd;
    const bool dstIsTsn = dstNodeId >= tsnBegin && dstNodeId < tsnEnd;
    const bool srcIsDgm = srcNodeId >= dgmBegin && srcNodeId < dgmEnd;
    const bool dstIsDgm = dstNodeId >= dgmBegin && dstNodeId < dgmEnd;

    return (srcIsTsn && dstIsDgm) || (srcIsDgm && dstIsTsn);
}

uint32_t
ApplyCrossConstellationMetricPenalty(uint32_t baseMetric,
                                     uint32_t srcNodeId,
                                     uint32_t dstNodeId,
                                     const OspfDynamicMetricParams& params,
                                     bool* penaltyApplied = nullptr)
{
    const bool crossConstellation =
        IsTsnDgmCrossConstellationEdge(srcNodeId, dstNodeId, params);
    if (penaltyApplied)
    {
        *penaltyApplied = crossConstellation && params.crossConstellationMetricPenalty > 0;
    }
    if (!crossConstellation || params.crossConstellationMetricPenalty == 0)
    {
        return baseMetric;
    }

    const uint64_t boostedMetric =
        static_cast<uint64_t>(baseMetric) + params.crossConstellationMetricPenalty;
    return static_cast<uint32_t>(std::min<uint64_t>(boostedMetric,
                                                   std::numeric_limits<uint32_t>::max()));
}

EffectiveDirectedIslSet
BuildEffectiveDirectedIslSet(const NodeContainer& satellites, const Graph& graph)
{
    // 旧版本从 Graph 读取有效 ISL 边；新版删除 Python/NOCC 路由后，
    // Graph 只作为兼容诊断对象，OSPF 有效链路应以真实 P2P NetDevice 邻接为准。
    // 这样新增的 TX-YG 跨星座链路会直接进入 OSPF 度量、监控和动态采样。
    (void)graph;

    std::unordered_set<uint32_t> satelliteNodeIds;
    satelliteNodeIds.reserve(satellites.GetN());
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        if (sat)
        {
            satelliteNodeIds.insert(sat->GetId());
        }
    }

    EffectiveDirectedIslSet effectiveEdges;
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        if (!sat)
        {
            continue;
        }

        const uint32_t satId = sat->GetId();
        for (uint32_t devIdx = 0; devIdx < sat->GetNDevices(); ++devIdx)
        {
            Ptr<NetDevice> dev = sat->GetDevice(devIdx);
            if (!dev)
            {
                continue;
            }
            Ptr<Channel> channel = dev->GetChannel();
            if (!channel || !DynamicCast<PointToPointChannel>(channel))
            {
                continue;
            }
            for (uint32_t peerIdx = 0; peerIdx < channel->GetNDevices(); ++peerIdx)
            {
                Ptr<NetDevice> peerDev = channel->GetDevice(peerIdx);
                if (!peerDev || peerDev == dev)
                {
                    continue;
                }
                Ptr<Node> peerNode = peerDev->GetNode();
                if (!peerNode)
                {
                    continue;
                }
                const uint32_t neighborSatId = peerNode->GetId();
                if (neighborSatId != satId &&
                    satelliteNodeIds.find(neighborSatId) != satelliteNodeIds.end())
                {
                    effectiveEdges.insert(DirectedIslKey{satId, neighborSatId});
                }
            }
        }
    }

    return effectiveEdges;
}

void
BackfillNeighborPortMapsFromPhysicalProbe(
    std::vector<std::unordered_map<uint32_t, uint32_t>>& neighborPortMaps,
    const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe)
{
    // 跨星座 P2P 链路不是由原 SatelliteManagerHelper 生成，
    // 因此旧 neighborPortMaps 中可能没有对应 neighbor->port 记录。
    // BuildBridgeTable 需要 outPort；对缺失项用 IPv4 interfaceIndex 兜底。
    uint32_t inserted = 0;
    for (const auto& [satId, ifToNeighbor] : neighborProbe.satIfaceToNeighborSat)
    {
        if (satId >= neighborPortMaps.size())
        {
            continue;
        }
        for (const auto& [ifIndex, neighborSatId] : ifToNeighbor)
        {
            auto& byNeighbor = neighborPortMaps[satId];
            if (byNeighbor.find(neighborSatId) == byNeighbor.end())
            {
                byNeighbor[neighborSatId] = ifIndex;
                ++inserted;
            }
        }
    }

    std::cout << "[TX-YG跨星座链路] 已根据物理链路探测结果回填 neighborPortMaps："
              << inserted << " 个缺失条目已插入" << std::endl;
}

Ptr<NetDevice>
GetNetDeviceFromIpv4Interface(Ptr<Node> node, uint32_t interfaceIndex)
{
    if (!node)
    {
        return nullptr;
    }

    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    if (!ipv4 || interfaceIndex >= ipv4->GetNInterfaces())
    {
        return nullptr;
    }

    return ipv4->GetNetDevice(interfaceIndex);
}

OspfApp::MetricsAdjList
BuildSatelliteMetricsFromDelayAndResidualBandwidth(const NodeContainer& satellites,
                                                   const Graph& graph,
                                                   const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe,
                                                   const OspfDynamicMetricParams& params,
                                                   const std::filesystem::path& dumpPath)
{
    OspfApp::MetricsAdjList metrics(satellites.GetN());
    const EffectiveDirectedIslSet effectiveDirectedIsls =
        BuildEffectiveDirectedIslSet(satellites, graph);
    uint32_t emittedMetricEdges = 0;

    std::ofstream dump;
    if (params.dumpMetricDetails)
    {
        try
        {
            const auto parent = dumpPath.parent_path();
            if (!parent.empty())
            {
                std::filesystem::create_directories(parent);
            }
            dump.open(dumpPath, std::ios::out | std::ios::trunc);
            if (!dump.is_open())
            {
                std::cerr << "无法打开OSPF动态度量转储文件：" << dumpPath << std::endl;
            }
            else
            {
                dump << "[OSPF动态度量初始转储]\n"
                     << "timeSeconds=0\n"
                     << "delayWeight=" << params.delayWeight << "\n"
                     << "bandwidthWeight=" << params.bandwidthWeight << "\n"
                     << "minMetric=" << params.minMetric << "\n"
                     << "maxMetric=" << params.maxMetric << "\n"
                     << "nonSatMetric=" << params.nonSatMetric << "\n"
                     << "tsnSatelliteCount=" << params.tsnSatelliteCount << "\n"
                     << "dgmSatelliteCount=" << params.dgmSatelliteCount << "\n"
                     << "crossConstellationMetricPenalty=" << params.crossConstellationMetricPenalty << "\n"
                     << "期望有向图边数 expectedDirectedGraphEdges=" << effectiveDirectedIsls.size() << "\n"
                     << "----\n";
                dump << std::fixed << std::setprecision(6);
            }
        }
        catch (const std::exception& e)
        {
            std::cerr << "无法准备OSPF动态度量转储文件 " << dumpPath << ": "
                      << e.what() << std::endl;
        }
    }

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        if (!sat)
        {
            continue;
        }

        const uint32_t satId = sat->GetId();
        if (satId >= metrics.size())
        {
            NS_FATAL_ERROR("卫星nodeId超出度量数组范围：nodeId="
                           << satId << " metrics.size=" << metrics.size());
        }

        std::unordered_set<uint32_t> insertedNeighbors;
        metrics[satId].push_back(std::make_pair(satId, params.nonSatMetric));
        insertedNeighbors.insert(satId);

        auto ifMapIt = neighborProbe.satIfaceToNeighborSat.find(satId);
        if (ifMapIt == neighborProbe.satIfaceToNeighborSat.end())
        {
            continue;
        }

        for (const auto& [ifIndex, neighborSatId] : ifMapIt->second)
        {
            DirectedIslKey key{satId, neighborSatId};
            if (effectiveDirectedIsls.find(key) == effectiveDirectedIsls.end() ||
                insertedNeighbors.find(neighborSatId) != insertedNeighbors.end())
            {
                continue;
            }

            Ptr<NetDevice> localDev = GetNetDeviceFromIpv4Interface(sat, ifIndex);
            double capacityBps = GetDeviceDataRateBps(localDev, params.defaultCapacityBps);
            if (capacityBps <= 0.0)
            {
                capacityBps = params.defaultCapacityBps;
            }
            const double delayMs =
                localDev ? GetChannelDelayMs(localDev->GetChannel(), 0.0) : 0.0;
            const double remainingBps = capacityBps;
            const uint32_t baseMetric =
                ComputeDelayResidualBandwidthMetric(delayMs, capacityBps, remainingBps, params);
            bool crossConstellationPenaltyApplied = false;
            const uint32_t metric = ApplyCrossConstellationMetricPenalty(
                baseMetric, satId, neighborSatId, params, &crossConstellationPenaltyApplied);

            metrics[satId].push_back(std::make_pair(neighborSatId, metric));
            insertedNeighbors.insert(neighborSatId);
            ++emittedMetricEdges;

            if (dump.is_open())
            {
                dump << "src=" << satId << " dst=" << neighborSatId
                     << " ifIndex=" << ifIndex
                     << " delayMs=" << delayMs
                     << " capacityMbps=" << capacityBps / 1e6
                     << " remainingMbps=" << remainingBps / 1e6
                     << " baseMetric=" << baseMetric
                     << " crossConstellationPenaltyApplied="
                     << (crossConstellationPenaltyApplied ? "true" : "false")
                     << " crossConstellationMetricPenalty="
                     << (crossConstellationPenaltyApplied ? params.crossConstellationMetricPenalty : 0)
                     << " metric=" << metric << "\n";
            }
        }
    }

    if (dump.is_open())
    {
        dump << "----\n"
             << "已输出度量边数 emittedMetricEdges=" << emittedMetricEdges << "\n";
    }
    if (emittedMetricEdges != effectiveDirectedIsls.size())
    {
        std::cerr << "[OSPF动态度量初始转储] 警告：已输出度量边数 emittedMetricEdges="
                  << emittedMetricEdges
                  << " 期望有向图边数 expectedDirectedGraphEdges=" << effectiveDirectedIsls.size() << std::endl;
    }

    return metrics;
}

void
OnDirectedIslTx(DirectedIslKey key, Ptr<const Packet> packet)
{
    auto it = g_directedIslStates.find(key);
    if (it == g_directedIslStates.end() || !packet)
    {
        return;
    }

    it->second.txBytesInWindow += packet->GetSize();
}

void
InstallDirectedIslTrafficMonitor(
    const NodeContainer& satellites,
    const Graph& graph,
    const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe,
    const OspfDynamicMetricParams& params,
    const std::filesystem::path& indexDumpPath)
{
    g_directedIslStates.clear();
    const EffectiveDirectedIslSet expectedEdges = BuildEffectiveDirectedIslSet(satellites, graph);
    g_expectedDirectedGraphEdges = expectedEdges.size();

    uint32_t selfLoopSkipped = 0;
    uint32_t notInGraphSkipped = 0;
    uint32_t duplicateSkipped = 0;
    uint32_t missingDeviceSkipped = 0;
    uint32_t traceFailed = 0;
    std::vector<std::string> indexLines;

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        if (!sat)
        {
            continue;
        }

        const uint32_t satId = sat->GetId();
        auto ifMapIt = neighborProbe.satIfaceToNeighborSat.find(satId);
        if (ifMapIt == neighborProbe.satIfaceToNeighborSat.end())
        {
            continue;
        }

        for (const auto& [ifIndex, neighborSatId] : ifMapIt->second)
        {
            if (neighborSatId == satId)
            {
                ++selfLoopSkipped;
                continue;
            }

            DirectedIslKey key{satId, neighborSatId};
            if (expectedEdges.find(key) == expectedEdges.end())
            {
                ++notInGraphSkipped;
                continue;
            }
            if (g_directedIslStates.find(key) != g_directedIslStates.end())
            {
                ++duplicateSkipped;
                continue;
            }

            Ptr<NetDevice> localDev = GetNetDeviceFromIpv4Interface(sat, ifIndex);
            if (!localDev)
            {
                ++missingDeviceSkipped;
                continue;
            }

            DirectedIslRuntimeState state;
            state.localDev = localDev;
            state.capacityBps = GetDeviceDataRateBps(localDev, params.defaultCapacityBps);
            if (state.capacityBps <= 0.0)
            {
                state.capacityBps = params.defaultCapacityBps;
            }
            Ptr<Channel> channel = localDev->GetChannel();
            state.delayMs = channel ? GetChannelDelayMs(channel, 0.0) : 0.0;
            state.lastUsedBps = 0.0;
            state.lastRemainingBps = state.capacityBps;
            const uint32_t baseInitialMetric = ComputeDelayResidualBandwidthMetric(
                state.delayMs, state.capacityBps, state.capacityBps, params);
            state.lastMetricPreview = ApplyCrossConstellationMetricPenalty(
                baseInitialMetric, satId, neighborSatId, params);
            state.initialMetric = state.lastMetricPreview;
            state.currentMetric = state.lastMetricPreview;
            state.previousMetric = state.lastMetricPreview;
            state.stableMetric = state.lastMetricPreview;

            g_directedIslStates.emplace(key, state);

            std::string traceSource = "None";
            bool connected =
                localDev->TraceConnectWithoutContext("PhyTxEnd",
                                                     MakeBoundCallback(&OnDirectedIslTx, key));
            if (connected)
            {
                traceSource = "PhyTxEnd";
            }
            else
            {
                connected =
                    localDev->TraceConnectWithoutContext("MacTx",
                                                         MakeBoundCallback(&OnDirectedIslTx, key));
                if (connected)
                {
                    traceSource = "MacTx";
                }
            }
            if (!connected)
            {
                ++traceFailed;
            }

            std::ostringstream line;
            line << std::fixed << std::setprecision(6)
                 << "src=" << satId << " dst=" << neighborSatId
                 << " ifIndex=" << ifIndex
                 << " delayMs=" << state.delayMs
                 << " capacityMbps=" << state.capacityBps / 1e6
                 << " traceSource=" << traceSource;
            indexLines.push_back(line.str());
        }
    }

    std::cout << "[有向ISL流量监控] 期望有向图边数 expectedDirectedGraphEdges="
              << g_expectedDirectedGraphEdges << std::endl;
    std::cout << "[有向ISL流量监控] 已监控有向ISL数量 monitoredDirectedIslCount="
              << g_directedIslStates.size() << std::endl;
    std::cout << "[有向ISL流量监控] 跳过自环数量 selfLoopSkipped=" << selfLoopSkipped << std::endl;
    std::cout << "[有向ISL流量监控] 跳过不在图中数量 notInGraphSkipped=" << notInGraphSkipped
              << std::endl;
    std::cout << "[有向ISL流量监控] 跳过重复数量 duplicateSkipped=" << duplicateSkipped
              << std::endl;
    std::cout << "[有向ISL流量监控] 跳过缺失设备数量 missingDeviceSkipped=" << missingDeviceSkipped
              << std::endl;
    std::cout << "[有向ISL流量监控] 跟踪挂接失败数量 traceFailed=" << traceFailed << std::endl;

    if (g_directedIslStates.size() != g_expectedDirectedGraphEdges)
    {
        std::cerr << "[有向ISL流量监控] 警告：已监控有向ISL数量 monitoredDirectedIslCount="
                  << g_directedIslStates.size()
                  << " 期望有向图边数 expectedDirectedGraphEdges=" << g_expectedDirectedGraphEdges << std::endl;
    }

    try
    {
        const auto parent = indexDumpPath.parent_path();
        if (!parent.empty())
        {
            std::filesystem::create_directories(parent);
        }

        std::ofstream out(indexDumpPath, std::ios::out | std::ios::trunc);
        if (!out.is_open())
        {
            std::cerr << "[有向ISL流量监控] 无法打开索引转储文件："
                      << indexDumpPath << std::endl;
            return;
        }

        out << "[有向ISL流量监控索引]\n"
            << "期望有向图边数 expectedDirectedGraphEdges=" << g_expectedDirectedGraphEdges << "\n"
            << "已监控有向ISL数量 monitoredDirectedIslCount=" << g_directedIslStates.size() << "\n"
            << "跳过自环数量 selfLoopSkipped=" << selfLoopSkipped << "\n"
            << "跳过不在图中数量 notInGraphSkipped=" << notInGraphSkipped << "\n"
            << "跳过重复数量 duplicateSkipped=" << duplicateSkipped << "\n"
            << "跳过缺失设备数量 missingDeviceSkipped=" << missingDeviceSkipped << "\n"
            << "跟踪挂接失败数量 traceFailed=" << traceFailed << "\n"
            << "----\n";
        for (const auto& line : indexLines)
        {
            out << line << "\n";
        }
    }
    catch (const std::exception& e)
    {
        std::cerr << "[有向ISL流量监控] 无法写入索引转储文件 " << indexDumpPath
                  << ": " << e.what() << std::endl;
    }
}

void
DumpAndResetDirectedIslMetricSamples(const std::filesystem::path& outputPath,
                                     const OspfDynamicMetricParams& params,
                                     double windowSeconds,
                                     bool append)
{
    if (windowSeconds <= 0.0)
    {
        std::cerr << "[有向ISL流量监控] 非法 windowSeconds=" << windowSeconds
                  << std::endl;
        return;
    }

    try
    {
        const auto parent = outputPath.parent_path();
        if (!parent.empty())
        {
            std::filesystem::create_directories(parent);
        }
    }
    catch (const std::exception& e)
    {
        std::cerr << "[有向ISL流量监控] 无法准备输出目录："
                  << outputPath << ": " << e.what() << std::endl;
    }

    std::ofstream out(outputPath,
                      std::ios::out | (append ? std::ios::app : std::ios::trunc));
    if (!out.is_open())
    {
        std::cerr << "[有向ISL流量监控] 无法打开采样输出文件："
                  << outputPath << std::endl;
        return;
    }

    out << std::fixed << std::setprecision(6);
    out << "[OSPF动态度量采样窗口]\n"
        << "timeSeconds=" << Simulator::Now().GetSeconds() << "\n"
        << "windowSeconds=" << windowSeconds << "\n"
        << "期望有向图边数 expectedDirectedGraphEdges=" << g_expectedDirectedGraphEdges << "\n"
        << "已监控有向ISL数量 monitoredDirectedIslCount=" << g_directedIslStates.size() << "\n"
        << "----\n";

    for (auto& [key, state] : g_directedIslStates)
    {
        double capacityBps = state.capacityBps;
        if (capacityBps <= 0.0)
        {
            capacityBps = params.defaultCapacityBps;
        }
        const double usedBps = static_cast<double>(state.txBytesInWindow) * 8.0 / windowSeconds;
        const double remainingBps = std::max(0.0, capacityBps - usedBps);
        const uint32_t metricPreview =
            ComputeDelayResidualBandwidthMetric(state.delayMs, capacityBps, remainingBps, params);

        out << "src=" << key.src << " dst=" << key.dst
            << " delayMs=" << state.delayMs
            << " capacityMbps=" << capacityBps / 1e6
            << " usedMbps=" << usedBps / 1e6
            << " remainingMbps=" << remainingBps / 1e6
            << " metricPreview=" << metricPreview << "\n";

        state.lastUsedBps = usedBps;
        state.lastRemainingBps = remainingBps;
        state.lastMetricPreview = metricPreview;
        state.txBytesInWindow = 0;
    }

    out << "\n";
}


OspfApp::MetricsAdjList
BuildSatelliteMetricsFromCurrentResidualBandwidthPreview(
    const NodeContainer& satellites,
    const Graph& graph,
    const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe,
    const OspfDynamicMetricParams& params,
    const std::filesystem::path& dumpPath)
{
    OspfApp::MetricsAdjList metrics(satellites.GetN());
    const EffectiveDirectedIslSet effectiveDirectedIsls =
        BuildEffectiveDirectedIslSet(satellites, graph);

    uint32_t emittedMetricEdges = 0;
    uint32_t missingRuntimeState = 0;
    uint32_t rawChangedFromInitialCount = 0;
    uint32_t rawChangedFromPreviousCount = 0;
    uint32_t stableChangedFromInitialCount = 0;
    uint32_t acceptedByHysteresisCount = 0;
    uint32_t suppressedByHysteresisCount = 0;
    double maxUsedMbps = 0.0;
    uint32_t minRawMetric = std::numeric_limits<uint32_t>::max();
    uint32_t maxRawMetric = 0;
    uint32_t minStableMetric = std::numeric_limits<uint32_t>::max();
    uint32_t maxStableMetric = 0;

    std::ofstream dump;
    try
    {
        const auto parent = dumpPath.parent_path();
        if (!parent.empty())
        {
            std::filesystem::create_directories(parent);
        }
        dump.open(dumpPath, std::ios::out | std::ios::app);
        if (!dump.is_open())
        {
            std::cerr << "[OSPF动态度量预览] 无法打开转储文件：" << dumpPath
                      << std::endl;
        }
        else
        {
            dump << std::fixed << std::setprecision(6);
        }
    }
    catch (const std::exception& e)
    {
        std::cerr << "[OSPF动态度量预览] 无法准备转储文件 " << dumpPath
                  << ": " << e.what() << std::endl;
    }

    std::vector<std::string> detailLines;
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        if (!sat)
        {
            continue;
        }

        const uint32_t satId = sat->GetId();
        if (satId >= metrics.size())
        {
            NS_FATAL_ERROR("卫星nodeId超出度量数组范围：nodeId="
                           << satId << " metrics.size=" << metrics.size());
        }

        std::unordered_set<uint32_t> insertedNeighbors;
        metrics[satId].push_back(std::make_pair(satId, params.nonSatMetric));
        insertedNeighbors.insert(satId);

        auto ifMapIt = neighborProbe.satIfaceToNeighborSat.find(satId);
        if (ifMapIt == neighborProbe.satIfaceToNeighborSat.end())
        {
            continue;
        }

        for (const auto& [ifIndex, neighborSatId] : ifMapIt->second)
        {
            DirectedIslKey key{satId, neighborSatId};
            if (effectiveDirectedIsls.find(key) == effectiveDirectedIsls.end() ||
                insertedNeighbors.find(neighborSatId) != insertedNeighbors.end())
            {
                continue;
            }

            auto stateIt = g_directedIslStates.find(key);
            const bool hasRuntimeState = stateIt != g_directedIslStates.end();
            if (!hasRuntimeState)
            {
                ++missingRuntimeState;
            }

            Ptr<NetDevice> localDev = hasRuntimeState ? stateIt->second.localDev
                                                      : GetNetDeviceFromIpv4Interface(sat, ifIndex);
            double capacityBps =
                hasRuntimeState ? stateIt->second.capacityBps
                                : GetDeviceDataRateBps(localDev, params.defaultCapacityBps);
            if (capacityBps <= 0.0)
            {
                capacityBps = params.defaultCapacityBps;
            }

            double delayMs =
                hasRuntimeState
                    ? stateIt->second.delayMs
                    : (localDev ? GetChannelDelayMs(localDev->GetChannel(), 0.0) : 0.0);
            double usedBps = hasRuntimeState ? stateIt->second.lastUsedBps : 0.0;
            double remainingBps =
                hasRuntimeState ? stateIt->second.lastRemainingBps : capacityBps;
            if (remainingBps < 0.0)
            {
                remainingBps = 0.0;
            }

            uint32_t initialMetric = 0;
            uint32_t previousMetric = 0;
            uint32_t oldStableMetric = 0;
            if (hasRuntimeState)
            {
                initialMetric = stateIt->second.initialMetric;
                previousMetric = stateIt->second.currentMetric;
                oldStableMetric = stateIt->second.stableMetric;
            }

            const uint32_t rawBaseMetric =
                ComputeDelayResidualBandwidthMetric(delayMs, capacityBps, remainingBps, params);
            bool crossConstellationPenaltyApplied = false;
            const uint32_t rawMetric = ApplyCrossConstellationMetricPenalty(
                rawBaseMetric, satId, neighborSatId, params, &crossConstellationPenaltyApplied);
            const bool accepted = ShouldAcceptMetricChange(oldStableMetric, rawMetric, params);
            const uint32_t stableMetric = accepted ? rawMetric : oldStableMetric;

            if (hasRuntimeState)
            {
                if (rawMetric != stateIt->second.initialMetric)
                {
                    ++rawChangedFromInitialCount;
                }
                if (rawMetric != stateIt->second.currentMetric)
                {
                    ++rawChangedFromPreviousCount;
                }
                if (stableMetric != stateIt->second.initialMetric)
                {
                    ++stableChangedFromInitialCount;
                }
                if (accepted && rawMetric != oldStableMetric)
                {
                    ++acceptedByHysteresisCount;
                }
                if (!accepted && rawMetric != oldStableMetric)
                {
                    ++suppressedByHysteresisCount;
                }

                stateIt->second.previousMetric = stateIt->second.currentMetric;
                stateIt->second.currentMetric = rawMetric;
                stateIt->second.previousStableMetric = oldStableMetric;
                stateIt->second.stableMetric = stableMetric;
                stateIt->second.lastMetricPreview = rawMetric;
            }

            metrics[satId].push_back(std::make_pair(neighborSatId, stableMetric));
            insertedNeighbors.insert(neighborSatId);
            ++emittedMetricEdges;

            const double usedMbps = usedBps / 1e6;
            maxUsedMbps = std::max(maxUsedMbps, usedMbps);
            minRawMetric = std::min(minRawMetric, rawMetric);
            maxRawMetric = std::max(maxRawMetric, rawMetric);
            minStableMetric = std::min(minStableMetric, stableMetric);
            maxStableMetric = std::max(maxStableMetric, stableMetric);

            std::ostringstream line;
            line << std::fixed << std::setprecision(6)
                 << "src=" << satId << " dst=" << neighborSatId
                 << " ifIndex=" << ifIndex
                 << " delayMs=" << delayMs
                 << " capacityMbps=" << capacityBps / 1e6
                 << " usedMbps=" << usedMbps
                 << " remainingMbps=" << remainingBps / 1e6
                 << " initialMetric=" << initialMetric
                 << " previousMetric=" << previousMetric
                 << " rawBaseMetric=" << rawBaseMetric
                 << " crossConstellationPenaltyApplied="
                 << (crossConstellationPenaltyApplied ? "true" : "false")
                 << " crossConstellationMetricPenalty="
                 << (crossConstellationPenaltyApplied ? params.crossConstellationMetricPenalty : 0)
                 << " rawMetric=" << rawMetric
                 << " stableMetric=" << stableMetric
                 << " accepted=" << (accepted ? "true" : "false");
            detailLines.push_back(line.str());
        }
    }

    if (emittedMetricEdges == 0)
    {
        minRawMetric = 0;
        minStableMetric = 0;
    }

    if (dump.is_open())
    {
        dump << "[OSPF动态度量预览]\n"
             << "timeSeconds=" << Simulator::Now().GetSeconds() << "\n"
             << "期望有向图边数 expectedDirectedGraphEdges=" << effectiveDirectedIsls.size() << "\n"
             << "已输出度量边数 emittedMetricEdges=" << emittedMetricEdges << "\n"
             << "missingRuntimeState=" << missingRuntimeState << "\n"
             << "metricChangeHysteresisRatio=" << params.metricChangeHysteresisRatio << "\n"
             << "metricChangeHysteresisAbsolute=" << params.metricChangeHysteresisAbsolute << "\n"
             << "bandwidthSensitivityScale=" << params.bandwidthSensitivityScale << "\n"
             << "rawChangedFromInitialCount=" << rawChangedFromInitialCount << "\n"
             << "rawChangedFromPreviousCount=" << rawChangedFromPreviousCount << "\n"
             << "stableChangedFromInitialCount=" << stableChangedFromInitialCount << "\n"
             << "acceptedByHysteresisCount=" << acceptedByHysteresisCount << "\n"
             << "suppressedByHysteresisCount=" << suppressedByHysteresisCount << "\n"
             << "maxUsedMbps=" << maxUsedMbps << "\n"
             << "minRawMetric=" << minRawMetric << "\n"
             << "maxRawMetric=" << maxRawMetric << "\n"
             << "minStableMetric=" << minStableMetric << "\n"
             << "maxStableMetric=" << maxStableMetric << "\n"
             << "----\n";
        for (const auto& line : detailLines)
        {
            dump << line << "\n";
        }
        dump << "\n";
    }

    if (emittedMetricEdges != effectiveDirectedIsls.size())
    {
        std::cerr << "[OSPF动态度量预览] 警告：已输出度量边数 emittedMetricEdges="
                  << emittedMetricEdges
                  << " 期望有向图边数 expectedDirectedGraphEdges=" << effectiveDirectedIsls.size() << std::endl;
    }

    return metrics;
}

void
ScheduleDirectedIslMetricSamplingAndPreview(
    const NodeContainer& satellites,
    const Graph& graph,
    const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe,
    const std::filesystem::path& sampleOutputPath,
    const std::filesystem::path& previewOutputPath,
    const OspfDynamicMetricParams& params,
    double windowSeconds,
    bool appendSample,
    bool appendPreview)
{
    if (!appendPreview)
    {
        try
        {
            const auto parent = previewOutputPath.parent_path();
            if (!parent.empty())
            {
                std::filesystem::create_directories(parent);
            }
            std::ofstream clearPreview(previewOutputPath, std::ios::out | std::ios::trunc);
            if (!clearPreview.is_open())
            {
                std::cerr << "[OSPF动态度量预览] 无法清空转储文件："
                          << previewOutputPath << std::endl;
            }
        }
        catch (const std::exception& e)
        {
            std::cerr << "[OSPF动态度量预览] 无法清空转储文件 "
                      << previewOutputPath << ": " << e.what() << std::endl;
        }
    }

    DumpAndResetDirectedIslMetricSamples(sampleOutputPath, params, windowSeconds, appendSample);
    (void)BuildSatelliteMetricsFromCurrentResidualBandwidthPreview(satellites,
                                                                   graph,
                                                                   neighborProbe,
                                                                   params,
                                                                   previewOutputPath);
    Simulator::Schedule(Seconds(windowSeconds), [=]() {
        ScheduleDirectedIslMetricSamplingAndPreview(satellites,
                                                    graph,
                                                    neighborProbe,
                                                    sampleOutputPath,
                                                    previewOutputPath,
                                                    params,
                                                    windowSeconds,
                                                    true,
                                                    true);
    });
}


bool
GetNodePrimaryIpv4(Ptr<Node> node, Ipv4Address& address)
{
    if (!node)
    {
        return false;
    }
    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    if (!ipv4 || ipv4->GetNInterfaces() <= 1 || ipv4->GetNAddresses(1) == 0)
    {
        return false;
    }
    address = ipv4->GetAddress(1, 0).GetLocal();
    return true;
}

bool
GetPreferredDestinationIpv4(Ptr<Node> node, Ipv4Address& address)
{
    if (!node)
    {
        return false;
    }

    const uint32_t nodeId = node->GetId();
    auto overrideIt = g_preferredGroundDestinationIpv4.find(nodeId);
    if (overrideIt != g_preferredGroundDestinationIpv4.end())
    {
        address = overrideIt->second;
        return true;
    }

    return GetNodePrimaryIpv4(node, address);
}

bool
GetIpv4AddressForDevice(Ptr<Node> node, Ptr<NetDevice> device, Ipv4Address& address)
{
    if (!node || !device)
    {
        return false;
    }

    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    if (!ipv4)
    {
        return false;
    }

    const int32_t interfaceIndex = ipv4->GetInterfaceForDevice(device);
    if (interfaceIndex < 0 ||
        ipv4->GetNAddresses(static_cast<uint32_t>(interfaceIndex)) == 0)
    {
        return false;
    }

    address = ipv4->GetAddress(static_cast<uint32_t>(interfaceIndex), 0).GetLocal();
    return true;
}

std::unordered_map<uint32_t, GatewayAttachmentInfo>
BuildGatewayAttachmentInfo(const NodeContainer& gateways,
                           const std::unordered_map<int, int>& gatewayToSatelliteMap)
{
    std::unordered_map<uint32_t, GatewayAttachmentInfo> attachments;

    int nextGatewayPort = 4;
    for (uint32_t i = 0; i < gateways.GetN(); ++i)
    {
        Ptr<Node> gateway = gateways.Get(i);
        if (!gateway)
        {
            continue;
        }

        const uint32_t gatewayNodeId = gateway->GetId();
        auto egressIt = gatewayToSatelliteMap.find(static_cast<int>(gatewayNodeId));
        if (egressIt == gatewayToSatelliteMap.end())
        {
            continue;
        }

        Ipv4Address gatewayIp;
        if (!GetPreferredDestinationIpv4(gateway, gatewayIp))
        {
            continue;
        }

        GatewayAttachmentInfo info;
        info.gatewayNodeId = gatewayNodeId;
        info.satelliteNodeId = static_cast<uint32_t>(egressIt->second);
        info.gatewayIp = gatewayIp;
        info.outputPort = nextGatewayPort;
        attachments[gatewayNodeId] = info;

        nextGatewayPort = (nextGatewayPort == 4) ? 5 : 4;
    }

    return attachments;
}


std::unordered_map<uint32_t, UserAttachmentInfo>
BuildUserAttachmentInfo(const NodeContainer& users,
                        const std::unordered_map<int, int>& userToSatelliteMap)
{
    std::unordered_map<uint32_t, UserAttachmentInfo> attachments;

    // outputPort=0..3 对应每颗TSN卫星的4个用户下行GSL端口。
    // 端口分配必须按“接入卫星”局部轮转，而不能按全局用户序号 i%4。
    constexpr int kUserFacingPortBegin = 0;
    constexpr int kUserFacingPortCount = 4;
    std::unordered_map<uint32_t, uint32_t> perSatelliteUserPortCursor;

    for (uint32_t i = 0; i < users.GetN(); ++i)
    {
        Ptr<Node> user = users.Get(i);
        if (!user)
        {
            continue;
        }

        const uint32_t userNodeId = user->GetId();
        auto egressIt = userToSatelliteMap.find(static_cast<int>(userNodeId));
        if (egressIt == userToSatelliteMap.end())
        {
            continue;
        }

        Ipv4Address userIp;
        if (!GetNodePrimaryIpv4(user, userIp))
        {
            continue;
        }

        const uint32_t attachedSatelliteNodeId = static_cast<uint32_t>(egressIt->second);
        const uint32_t localPortCursor = perSatelliteUserPortCursor[attachedSatelliteNodeId]++;

        UserAttachmentInfo info;
        info.userNodeId = userNodeId;
        info.satelliteNodeId = attachedSatelliteNodeId;
        info.userIp = userIp;
        info.outputPort =
            kUserFacingPortBegin + static_cast<int>(localPortCursor % kUserFacingPortCount);
        attachments[userNodeId] = info;
    }

    std::cout << "[TSN用户接入图] userAttachmentCount=" << attachments.size()
              << " perSatelliteUserPortAllocation=local_round_robin"
              << " userFacingPortRange=0..3"
              << std::endl;

    return attachments;
}

FullSatelliteFibBuildResult
BuildFullSatelliteFibFromBridgeTable(
    const NodeContainer& satellites,
    const NodeContainer& gateways,
    const NodeContainer& users,
    const OspfReadonlyBridgeHelper::BridgeTable& bridgeTable,
    const std::unordered_map<int, int>& gatewayToSatelliteMap,
    const std::unordered_map<int, int>& userToSatelliteMap,
    const std::unordered_map<uint32_t, GatewayAttachmentInfo>& gatewayAttachments,
    const std::unordered_map<uint32_t, UserAttachmentInfo>& userAttachments)
{
    FullSatelliteFibBuildResult result;
    result.totalSatellites = satellites.GetN();
    result.satelliteFlowtables.resize(satellites.GetN());

    std::unordered_map<uint32_t, Ipv4Address> satellitePrimaryIps;
    satellitePrimaryIps.reserve(satellites.GetN());
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> satellite = satellites.Get(i);
        Ipv4Address primaryIp;
        if (satellite && GetNodePrimaryIpv4(satellite, primaryIp))
        {
            satellitePrimaryIps[satellite->GetId()] = primaryIp;
        }
    }

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sourceSat = satellites.Get(i);
        if (!sourceSat)
        {
            continue;
        }
        const uint32_t sourceSatId = sourceSat->GetId();
        auto srcIt = bridgeTable.byCurrentSatAndTargetRouter.find(sourceSatId);
        if (srcIt == bridgeTable.byCurrentSatAndTargetRouter.end())
        {
            continue;
        }

        for (uint32_t j = 0; j < satellites.GetN(); ++j)
        {
            Ptr<Node> targetSat = satellites.Get(j);
            if (!targetSat)
            {
                continue;
            }
            const uint32_t targetSatId = targetSat->GetId();
            if (sourceSatId == targetSatId)
            {
                continue;
            }

            auto routerIt = bridgeTable.satIdToRouterId.find(targetSatId);
            auto primaryIpIt = satellitePrimaryIps.find(targetSatId);
            if (routerIt == bridgeTable.satIdToRouterId.end() ||
                primaryIpIt == satellitePrimaryIps.end())
            {
                ++result.unresolvedSatellitePairs;
                continue;
            }

            auto hopIt = srcIt->second.find(routerIt->second.Get());
            if (hopIt == srcIt->second.end() || hopIt->second.outPort < 0)
            {
                ++result.unresolvedSatellitePairs;
                continue;
            }

            const auto& hop = hopIt->second;
            std::ostringstream oss;
            oss << primaryIpIt->second << "," << hop.nextHopIp << ",0,forward," << hop.outPort
                << "," << hop.nextHopNeighborSatId;
            result.satelliteFlowtables[sourceSatId].push_back(oss.str());
            ++result.reachableSatellitePairs;
            ++result.satelliteDestinationEntries;
        }

        for (uint32_t g = 0; g < gateways.GetN(); ++g)
        {
            Ptr<Node> gateway = gateways.Get(g);
            if (!gateway)
            {
                continue;
            }

            const uint32_t gatewayNodeId = gateway->GetId();
            auto attachIt = gatewayAttachments.find(gatewayNodeId);
            auto egressIt = gatewayToSatelliteMap.find(static_cast<int>(gatewayNodeId));
            if (attachIt == gatewayAttachments.end() || egressIt == gatewayToSatelliteMap.end())
            {
                ++result.gatewayProjectionSkipped;
                continue;
            }

            const GatewayAttachmentInfo& attachment = attachIt->second;
            const uint32_t egressSatId = static_cast<uint32_t>(egressIt->second);

            if (attachment.satelliteNodeId != egressSatId)
            {
                ++result.gatewayProjectionSkipped;
                continue;
            }

            Ipv4Address gatewayIp = attachment.gatewayIp;
            Ipv4Address nextHopIp;
            int outPort = -1;
            uint32_t outNodeIndex = gatewayNodeId;

            if (sourceSatId == egressSatId)
            {
                nextHopIp = gatewayIp;
                outPort = attachment.outputPort;
            }
            else
            {
                auto egressRouterIt = bridgeTable.satIdToRouterId.find(egressSatId);
                if (egressRouterIt == bridgeTable.satIdToRouterId.end())
                {
                    ++result.gatewayProjectionSkipped;
                    continue;
                }

                auto hopIt = srcIt->second.find(egressRouterIt->second.Get());
                if (hopIt == srcIt->second.end() || hopIt->second.outPort < 0)
                {
                    ++result.gatewayProjectionSkipped;
                    continue;
                }

                const auto& hop = hopIt->second;
                nextHopIp = hop.nextHopIp;
                outPort = hop.outPort;
                outNodeIndex = hop.nextHopNeighborSatId;
            }

            std::ostringstream oss;
            oss << gatewayIp << "," << nextHopIp << ",0,forward," << outPort << ","
                << outNodeIndex;
            result.satelliteFlowtables[sourceSatId].push_back(oss.str());
            ++result.gatewayProjectionEntries;
        }

        for (uint32_t u = 0; u < users.GetN(); ++u)
        {
            Ptr<Node> user = users.Get(u);
            if (!user)
            {
                continue;
            }

            const uint32_t userNodeId = user->GetId();
            auto attachIt = userAttachments.find(userNodeId);
            auto egressIt = userToSatelliteMap.find(static_cast<int>(userNodeId));
            if (attachIt == userAttachments.end() || egressIt == userToSatelliteMap.end())
            {
                ++result.userProjectionSkipped;
                continue;
            }

            const UserAttachmentInfo& attachment = attachIt->second;
            const uint32_t egressSatId = static_cast<uint32_t>(egressIt->second);
            if (attachment.satelliteNodeId != egressSatId)
            {
                ++result.userProjectionSkipped;
                continue;
            }

            Ipv4Address userIp = attachment.userIp;
            Ipv4Address nextHopIp;
            int outPort = -1;
            uint32_t outNodeIndex = userNodeId;

            if (sourceSatId == egressSatId)
            {
                nextHopIp = userIp;
                outPort = attachment.outputPort;
            }
            else
            {
                auto egressRouterIt = bridgeTable.satIdToRouterId.find(egressSatId);
                if (egressRouterIt == bridgeTable.satIdToRouterId.end())
                {
                    ++result.userProjectionSkipped;
                    continue;
                }

                auto hopIt = srcIt->second.find(egressRouterIt->second.Get());
                if (hopIt == srcIt->second.end() || hopIt->second.outPort < 0)
                {
                    ++result.userProjectionSkipped;
                    continue;
                }

                const auto& hop = hopIt->second;
                nextHopIp = hop.nextHopIp;
                outPort = hop.outPort;
                outNodeIndex = hop.nextHopNeighborSatId;
            }

            std::ostringstream oss;
            oss << userIp << "," << nextHopIp << ",0,forward," << outPort << ","
                << outNodeIndex;
            result.satelliteFlowtables[sourceSatId].push_back(oss.str());
            ++result.userProjectionEntries;
        }
    }

    return result;
}


NetDeviceContainer
CollectSatelliteSwitchDevicesInSatelliteOrder(const NodeContainer& satellites)
{
    NetDeviceContainer switches;
    uint32_t existingSwitchCount = 0;
    uint32_t createdSwitchCount = 0;
    uint32_t registeredPortCount = 0;
    uint32_t skippedPortCount = 0;

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        if (!sat)
        {
            continue;
        }

        Ptr<satelliteNetDevice> switchDev;
        for (uint32_t d = 0; d < sat->GetNDevices(); ++d)
        {
            Ptr<satelliteNetDevice> candidate =
                DynamicCast<satelliteNetDevice>(sat->GetDevice(d));
            if (candidate)
            {
                switchDev = candidate;
                break;
            }
        }

        if (switchDev)
        {
            ++existingSwitchCount;
        }
        else
        {
            switchDev = CreateObject<satelliteNetDevice>();
            switchDev->SetAddress(Mac48Address::Allocate());
            sat->AddDevice(switchDev);
            ++createdSwitchCount;

        }

        // 把该卫星节点上的真实链路设备注册为 satelliteNetDevice 的交换端口。
        // 这些端口包括 TSN-TSN ISL、DGM-DGM ISL、TX-YG 跨星座 P2P 链路以及可能存在的 GSL 设备。
        for (uint32_t d = 0; d < sat->GetNDevices(); ++d)
        {
            Ptr<NetDevice> portDev = sat->GetDevice(d);
            if (!portDev || portDev == switchDev)
            {
                continue;
            }
            if (DynamicCast<satelliteNetDevice>(portDev))
            {
                continue;
            }
            if (!portDev->GetChannel())
            {
                ++skippedPortCount;
                continue;
            }

            const int32_t existingPort = switchDev->LookupPortIndexForNetDevice(portDev);
            if (existingPort >= 0)
            {
                continue;
            }

            switchDev->AddSwitchPort(portDev);
            ++registeredPortCount;
        }

        switches.Add(switchDev);
    }

    std::cout << "[流表] 已收集/确保存在 satelliteNetDevice 交换设备数量="
              << switches.GetN()
              << " 卫星数量 satellites=" << satellites.GetN()
              << " 已有交换设备数 existingSwitchCount=" << existingSwitchCount
              << " 新建交换设备数 createdSwitchCount=" << createdSwitchCount
              << " 注册端口数 registeredPortCount=" << registeredPortCount
              << " 跳过端口数 skippedPortCount=" << skippedPortCount
              << std::endl;

    return switches;
}

void
InstallFullSatelliteFib(const NetDeviceContainer& switches,
                        uint32_t satelliteCount,
                        const std::vector<std::vector<std::string>>& satelliteFlowtables)
{
    uint32_t installedCount = 0;
    uint32_t skippedCount = 0;

    for (uint32_t i = 0; i < switches.GetN(); ++i)
    {
        Ptr<satelliteNetDevice> switchDev = DynamicCast<satelliteNetDevice>(switches.Get(i));
        Ptr<Node> node = switchDev ? switchDev->GetNode() : nullptr;
        if (!switchDev || !node)
        {
            ++skippedCount;
            continue;
        }

        const uint32_t nodeId = node->GetId();
        if (nodeId >= satelliteCount || nodeId >= satelliteFlowtables.size())
        {
            ++skippedCount;
            continue;
        }

        switchDev->SetFlowTable(satelliteFlowtables[nodeId]);
        ++installedCount;
    }

    std::cout << "[流表] 流表已下发：installedSatellites="
              << installedCount
              << " 跳过数量 skipped=" << skippedCount
              << " 交换设备数 switches=" << switches.GetN()
              << " 卫星数量 satelliteCount=" << satelliteCount
              << " 流表向量大小 flowtableVectorSize=" << satelliteFlowtables.size()
              << std::endl;
}


enum class HighPriorityEffectiveMode
{
    DISABLED_OSPF_ONLY,
    THREE_PATH_MR_RSVP,
    TWO_PATH_MR_RSVP_FALLBACK,
    SINGLE_PATH_RSVP_FALLBACK,
    FAILED
};

enum class HighPriorityMrPathSource
{
    OSPF_CANDIDATE_PATH,
    OSPF_RSVP_PROVIDER,
    PROVIDER_TOPOLOGY_FALLBACK,
    ISL_BFS_FALLBACK,
    UNKNOWN
};

std::string
ToString(HighPriorityEffectiveMode mode)
{
    switch (mode)
    {
    case HighPriorityEffectiveMode::DISABLED_OSPF_ONLY:
        return "DISABLED_OSPF_ONLY";
    case HighPriorityEffectiveMode::THREE_PATH_MR_RSVP:
        return "THREE_PATH_MR_RSVP";
    case HighPriorityEffectiveMode::TWO_PATH_MR_RSVP_FALLBACK:
        return "TWO_PATH_MR_RSVP_FALLBACK";
    case HighPriorityEffectiveMode::SINGLE_PATH_RSVP_FALLBACK:
        return "SINGLE_PATH_RSVP_FALLBACK";
    case HighPriorityEffectiveMode::FAILED:
        return "FAILED";
    }
    return "UNKNOWN";
}

std::string
ToString(HighPriorityMrPathSource source)
{
    switch (source)
    {
    case HighPriorityMrPathSource::OSPF_CANDIDATE_PATH:
        return "OSPF_CANDIDATE_PATH";
    case HighPriorityMrPathSource::OSPF_RSVP_PROVIDER:
        return "OSPF_RSVP_PROVIDER";
    case HighPriorityMrPathSource::PROVIDER_TOPOLOGY_FALLBACK:
        return "PROVIDER_TOPOLOGY_FALLBACK";
    case HighPriorityMrPathSource::ISL_BFS_FALLBACK:
        return "ISL_BFS_FALLBACK";
    case HighPriorityMrPathSource::UNKNOWN:
        return "UNKNOWN";
    }
    return "UNKNOWN";
}

HighPriorityEffectiveMode
GetHighPriorityEffectiveModeForInstalledPathCount(uint32_t installedPathCount)
{
    if (installedPathCount >= 3)
    {
        return HighPriorityEffectiveMode::THREE_PATH_MR_RSVP;
    }
    if (installedPathCount == 2)
    {
        return HighPriorityEffectiveMode::TWO_PATH_MR_RSVP_FALLBACK;
    }
    if (installedPathCount == 1)
    {
        return HighPriorityEffectiveMode::SINGLE_PATH_RSVP_FALLBACK;
    }
    return HighPriorityEffectiveMode::FAILED;
}

bool
IsStrictThreePathRequested(uint32_t requestedPathCount)
{
    return requestedPathCount == 3;
}

bool
IsStrictThreePathSatisfied(uint32_t requestedPathCount, uint32_t installedPathCount)
{
    return IsStrictThreePathRequested(requestedPathCount) && installedPathCount == requestedPathCount;
}

bool
ShouldCountAsThreePathProtection(HighPriorityEffectiveMode effectiveMode,
                                 uint32_t requestedPathCount,
                                 uint32_t installedPathCount)
{
    return effectiveMode == HighPriorityEffectiveMode::THREE_PATH_MR_RSVP &&
           IsStrictThreePathSatisfied(requestedPathCount, installedPathCount);
}

std::string
GetHighPriorityEffectiveModeReason(HighPriorityEffectiveMode mode)
{
    switch (mode)
    {
    case HighPriorityEffectiveMode::DISABLED_OSPF_ONLY:
        return "MR-RSVP关闭：仅安装RsvpTaggedUdpClient/RsvpMrUdpReceiver数据应用，数据按OSPF路由转发";
    case HighPriorityEffectiveMode::THREE_PATH_MR_RSVP:
        return "3路MR-RSVP路径/QoS状态安装成功";
    case HighPriorityEffectiveMode::TWO_PATH_MR_RSVP_FALLBACK:
        return "仅找到2条可用路径，回退为2路MR-RSVP";
    case HighPriorityEffectiveMode::SINGLE_PATH_RSVP_FALLBACK:
        return "仅找到1条可用路径，回退为单路径RSVP";
    case HighPriorityEffectiveMode::FAILED:
        return "未找到可用路径，RSVP/MR-RSVP安装失败";
    }
    return "未知高优先级有效模式";
}

struct HighPriorityMrPathCandidateRecord
{
    uint32_t pathId{0};
    HighPriorityMrPathSource pathSource{HighPriorityMrPathSource::UNKNOWN};
    std::string providerInternalSource{"UNKNOWN"};
    std::string providerBuildReason;
    std::vector<uint32_t> nodes;
    bool acceptedForDataPlane{false};
    std::string rejectReason;
};

struct HighPriorityRsvpFlowContext
{
    uint32_t businessId{0};
    uint32_t flowId{0};
    uint32_t highPriorityIndex{0};
    uint32_t srcNodeId{0};
    uint32_t dstNodeId{0};
    Ipv4Address srcAddress{Ipv4Address::GetAny()};
    Ipv4Address dstAddress{Ipv4Address::GetAny()};
    uint32_t sessionId{0};
    uint16_t controlPort{0};
    uint16_t dataPort{0};
    uint32_t mrGroupId{0};
    uint32_t pathCount{1};
    uint32_t reservedBandwidthKbps{0};
    double startSeconds{0.0};
    double stopSeconds{0.0};
    uint32_t packetSizeBytes{g_highPriorityPacketSizeBytes};
    uint32_t maxPackets{0};
    double intervalSeconds{1.0};
    double deadlineSeconds{0.0};
    Ptr<OspfRsvpRouteProvider> provider;
    Ptr<RsvpApp> senderRsvp;
    Ptr<RsvpApp> receiverRsvp;
    Ptr<RsvpTaggedUdpClient> client;
    Ptr<RsvpMrUdpReceiver> receiver;
    std::set<uint32_t> qosNodeIds;
    MrPathInstallResult installResult;
    HighPriorityEffectiveMode effectiveMode{HighPriorityEffectiveMode::FAILED};
    bool initialInstallEvaluated{false};
    bool initialInstallSuccess{false};
    uint32_t initialInstalledPathCount{0};
    HighPriorityEffectiveMode initialEffectiveMode{HighPriorityEffectiveMode::FAILED};
    std::map<uint32_t, std::vector<uint32_t>> pathNodesById;
    std::map<uint32_t, HighPriorityMrPathSource> pathSourceById;
    std::map<uint32_t, OspfRsvpPathSource> providerInternalSourceById;
    std::map<uint32_t, std::string> providerBuildReasonById;
    std::vector<HighPriorityMrPathCandidateRecord> pathCandidates;
};

struct MixedBusinessApps
{
    ApplicationContainer rsvpControlApps;
    ApplicationContainer rsvpClientApps;
    ApplicationContainer rsvpReceiverApps;
    std::vector<HighPriorityRsvpFlowContext> highPriorityFlows;
};

enum class ExternalMrState
{
    DISABLED,
    WAITING_INSTALL_TIME,
    IDLE,
    BUILDING_MR_RSVP,
    ACTIVE,
    TEARING_DOWN,
    FAILED
};


enum class ExternalMgtDestinationType
{
    GATEWAY,
    USER
};

ExternalMgtDestinationType
ParseExternalMgtDestinationType(const std::string& text)
{
    std::string lower = text;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    if (lower == "gateway" || lower == "ground" || lower == "groundstation")
    {
        return ExternalMgtDestinationType::GATEWAY;
    }
    if (lower == "user")
    {
        return ExternalMgtDestinationType::USER;
    }
    NS_FATAL_ERROR("外部MGT目的类型非法：mgtExternalDestinationType 必须为 gateway 或 user，当前值=" << text);
    return ExternalMgtDestinationType::GATEWAY;
}

std::string
ExternalMgtDestinationTypeToText(ExternalMgtDestinationType type)
{
    switch (type)
    {
    case ExternalMgtDestinationType::GATEWAY:
        return "gateway";
    case ExternalMgtDestinationType::USER:
        return "user";
    }
    return "unknown";
}

std::string
ExternalMgtDestinationTypeToChinese(ExternalMgtDestinationType type)
{
    switch (type)
    {
    case ExternalMgtDestinationType::GATEWAY:
        return "地面站";
    case ExternalMgtDestinationType::USER:
        return "用户";
    }
    return "未知";
}

std::string
ToString(ExternalMrState state)
{
    switch (state)
    {
    case ExternalMrState::DISABLED:
        return "DISABLED";
    case ExternalMrState::WAITING_INSTALL_TIME:
        return "WAITING_INSTALL_TIME";
    case ExternalMrState::IDLE:
        return "IDLE";
    case ExternalMrState::BUILDING_MR_RSVP:
        return "BUILDING_MR_RSVP";
    case ExternalMrState::ACTIVE:
        return "ACTIVE";
    case ExternalMrState::TEARING_DOWN:
        return "TEARING_DOWN";
    case ExternalMrState::FAILED:
        return "FAILED";
    }
    return "UNKNOWN";
}


std::string
ExternalMrStateToChinese(ExternalMrState state)
{
    switch (state)
    {
    case ExternalMrState::DISABLED:
        return "关闭";
    case ExternalMrState::WAITING_INSTALL_TIME:
        return "等待安装时刻";
    case ExternalMrState::IDLE:
        return "空闲待触发";
    case ExternalMrState::BUILDING_MR_RSVP:
        return "正在建立MR-RSVP";
    case ExternalMrState::ACTIVE:
        return "已激活";
    case ExternalMrState::TEARING_DOWN:
        return "正在拆链";
    case ExternalMrState::FAILED:
        return "失败";
    }
    return "未知";
}

std::string
AddressToMac48TextOrNa(const Address& address)
{
    if (!Mac48Address::IsMatchingType(address))
    {
        return "NA";
    }
    std::ostringstream oss;
    oss << Mac48Address::ConvertFrom(address);
    return oss.str();
}

bool
TryGetMac48Address(const Address& address, Mac48Address& mac)
{
    if (!Mac48Address::IsMatchingType(address))
    {
        return false;
    }
    mac = Mac48Address::ConvertFrom(address);
    return true;
}

std::string
Mac48ToText(const Mac48Address& address)
{
    std::ostringstream oss;
    oss << address;
    return oss.str();
}

std::string
PacketTypeToString(NetDevice::PacketType packetType)
{
    switch (packetType)
    {
    case NetDevice::PACKET_HOST:
        return "HOST";
    case NetDevice::PACKET_BROADCAST:
        return "BROADCAST";
    case NetDevice::PACKET_MULTICAST:
        return "MULTICAST";
    case NetDevice::PACKET_OTHERHOST:
        return "OTHERHOST";
    }
    return "UNKNOWN";
}

std::string
Ipv4ToText(const Ipv4Address& address)
{
    std::ostringstream oss;
    oss << address;
    return oss.str();
}

struct ExternalRawIpv4Packet
{
    uint64_t globalSeq{1};
    double ingressTimeSeconds{0.0};

    Ipv4Address originalSrcIp{Ipv4Address::GetZero()};
    Ipv4Address originalDstIp{Ipv4Address::GetZero()};
    uint16_t originalSrcPort{0};
    uint16_t originalDstPort{0};

    std::vector<uint8_t> originalIpv4PacketBytes;
    std::vector<uint8_t> originalUdpPayloadBytes;
};

struct ExternalEmuMrRuntime
{
    ExternalMrState state{ExternalMrState::DISABLED};

    Ptr<Node> sourceSatelliteNode;
    // destinationGatewayNode 保留旧字段名以兼容原有地面站外部流逻辑；
    // 当 mgtExternalDestinationType=user 时，它实际保存目的用户节点。
    Ptr<Node> destinationGatewayNode;
    ExternalMgtDestinationType destinationType{ExternalMgtDestinationType::GATEWAY};
    uint32_t destinationIndex{0};

    Ptr<NetDevice> ingressEmuDev;
    Ptr<NetDevice> egressEmuDev;

    Mac48Address ingressEmuMac;
    Mac48Address egressEmuMac;
    Mac48Address egressDstMac;

    Ipv4Address recommendedTargetGroundIp{Ipv4Address::GetAny()};
    Ipv4Address egressSrcIp{Ipv4Address::GetAny()};
    Ipv4Address egressDstIp{Ipv4Address::GetAny()};
    uint16_t egressSrcPortOverride{0};
    uint16_t egressDstPortOverride{0};

    MixedBusinessApps mixedApps;
    HighPriorityRsvpFlowContext* externalFlow{nullptr};

    std::deque<ExternalRawIpv4Packet> pendingQueue;

    uint64_t nextGlobalSeq{1};

    uint64_t ingressRxPackets{0};
    uint64_t ingressAcceptedPackets{0};
    uint64_t ingressDroppedPackets{0};
    uint64_t ingressDropDetailedLogCount{0};
    uint64_t dropEthernetDstMismatch{0};
    uint64_t dropNotIpv4{0};
    uint64_t dropNotUdp{0};
    uint64_t dropTargetIpMismatch{0};
    uint64_t dropUdpDstPortMismatch{0};
    uint64_t dropFrameTooLarge{0};
    uint64_t dropQueueFull{0};

    uint64_t mrBuildCount{0};
    uint64_t mrTeardownCount{0};
    uint64_t mrOriginalTxPackets{0};
    uint64_t mrReplicaTxPackets{0};
    uint64_t mrPayloadBuildDropPackets{0};
    EventId pendingFlushRetryEvent;
    uint64_t pendingFlushDeferredCount{0};
    uint64_t destinationUniqueRxPackets{0};
    uint64_t destinationInvalidPayloadPackets{0};
    uint64_t egressTxPackets{0};
    uint64_t egressTxFailedPackets{0};
    uint64_t egressBuildFailedPackets{0};

    double lastDestinationUniqueRxTimeSeconds{-1.0};
};

static const char*
ExternalMgtDestinationTypeToChineseText(ExternalMgtDestinationType type)
{
    switch (type)
    {
    case ExternalMgtDestinationType::GATEWAY:
        return "地面站";
    case ExternalMgtDestinationType::USER:
        return "用户";
    default:
        return "未知";
    }
}


// [简洁终端日志] 仅用于控制台输出整形，不参与任何协议、路由、收发包或统计逻辑。
class MgtNullStreamBuffer : public std::streambuf
{
  protected:
    int overflow(int c) override
    {
        return traits_type::not_eof(c);
    }
};

std::ostream&
MgtConsole()
{
    static std::ostream out(std::cout.rdbuf());
    return out;
}

void
EnableMgtConciseConsoleOutput()
{
    (void)MgtConsole();
    static MgtNullStreamBuffer nullBuffer;
    std::cout.rdbuf(&nullBuffer);
}

static std::unordered_map<uint32_t, std::string> g_mgtConciseNodeLabels;

std::string
FormatMgtNodeLabel(uint32_t nodeId)
{
    auto it = g_mgtConciseNodeLabels.find(nodeId);
    if (it != g_mgtConciseNodeLabels.end())
    {
        return it->second;
    }
    if (nodeId == UINT32_MAX || nodeId == std::numeric_limits<uint32_t>::max())
    {
        return "未知节点";
    }
    return "节点" + std::to_string(nodeId);
}

std::string
FormatMgtNodeLabel(Ptr<Node> node)
{
    return node ? FormatMgtNodeLabel(node->GetId()) : std::string("未知节点");
}

void
RegisterMgtConciseNodeLabels(const NodeContainer& tsnSatellites,
                             const NodeContainer& dgmSatellites,
                             const NodeContainer& users,
                             const NodeContainer& gateways)
{
    g_mgtConciseNodeLabels.clear();
    for (uint32_t i = 0; i < tsnSatellites.GetN(); ++i)
    {
        Ptr<Node> node = tsnSatellites.Get(i);
        if (node)
        {
            g_mgtConciseNodeLabels[node->GetId()] = "中轨TX-" + std::to_string(i);
        }
    }
    for (uint32_t i = 0; i < dgmSatellites.GetN(); ++i)
    {
        Ptr<Node> node = dgmSatellites.Get(i);
        if (node)
        {
            g_mgtConciseNodeLabels[node->GetId()] = "低轨YG-" + std::to_string(i);
        }
    }
    for (uint32_t i = 0; i < users.GetN(); ++i)
    {
        Ptr<Node> node = users.Get(i);
        if (node)
        {
            g_mgtConciseNodeLabels[node->GetId()] = "用户" + std::to_string(i);
        }
    }
    for (uint32_t i = 0; i < gateways.GetN(); ++i)
    {
        Ptr<Node> node = gateways.Get(i);
        if (node)
        {
            g_mgtConciseNodeLabels[node->GetId()] = "地面站" + std::to_string(i);
        }
    }
}

std::string
JoinMgtConstellationGatewayNodes(const std::string& constellationPrefix,
                                 const std::vector<int>& positions)
{
    if (positions.empty())
    {
        return "无";
    }
    std::ostringstream oss;
    for (size_t i = 0; i < positions.size(); ++i)
    {
        if (i != 0)
        {
            oss << ",";
        }
        oss << constellationPrefix << "-" << positions[i];
    }
    return oss.str();
}

template <typename BandwidthVector>
std::string
JoinMgtGatewayBandwidths(const BandwidthVector& bandwidths)
{
    if (bandwidths.empty())
    {
        return "无";
    }
    std::ostringstream oss;
    for (size_t i = 0; i < bandwidths.size(); ++i)
    {
        if (i != 0)
        {
            oss << ",";
        }
        oss << (bandwidths[i] / 1000000) << "Mbps";
    }
    return oss.str();
}


std::string
FormatMgtPath(const std::vector<uint32_t>& path)
{
    if (path.empty())
    {
        return "无";
    }
    std::ostringstream oss;
    for (size_t i = 0; i < path.size(); ++i)
    {
        if (i != 0)
        {
            oss << " -> ";
        }
        oss << FormatMgtNodeLabel(path[i]);
    }
    return oss.str();
}

std::string
FormatMgtFlowName(const ExternalEmuMrRuntime& runtime)
{
    switch (runtime.destinationType)
    {
    case ExternalMgtDestinationType::USER:
        return "用户业务流";
    case ExternalMgtDestinationType::GATEWAY:
        return "地面站业务流";
    }
    return "未知业务流";
}

std::string
FormatMgtFlowBrief(const ExternalEmuMrRuntime& runtime,
                   const HighPriorityRsvpFlowContext& flow)
{
    std::ostringstream oss;
    oss << "业务流=" << FormatMgtFlowName(runtime)
        << "，目标类型=" << ExternalMgtDestinationTypeToChinese(runtime.destinationType)
        << "，业务ID=" << flow.businessId
        << "，流ID=" << flow.flowId
        << "，会话ID=" << flow.sessionId
        << "，MR组ID=" << flow.mrGroupId;
    return oss.str();
}

std::string
JoinMgtChildSessionIds(uint32_t baseSessionId,
                       const std::vector<uint32_t>& pathIds)
{
    if (pathIds.empty())
    {
        return "无";
    }
    std::ostringstream oss;
    for (size_t i = 0; i < pathIds.size(); ++i)
    {
        if (i != 0)
        {
            oss << ",";
        }
        oss << GetMrChildSessionIdLocal(baseSessionId, pathIds[i]);
    }
    return oss.str();
}

std::string
JoinMgtDataPlaneFlowIds(uint32_t baseFlowId,
                        const std::vector<uint32_t>& pathIds)
{
    if (pathIds.empty())
    {
        return "无";
    }
    std::ostringstream oss;
    for (size_t i = 0; i < pathIds.size(); ++i)
    {
        if (i != 0)
        {
            oss << ",";
        }
        oss << GetMrDataPlaneFlowIdLocal(baseFlowId, pathIds[i]);
    }
    return oss.str();
}

std::vector<uint32_t>
GetExternalMrResvCompletedPathIds(const ExternalEmuMrRuntime& runtime);

void
PrintMgtTopologyInitSummary(const ConstellationConfig& tsn,
                            const ConstellationConfig& dgm,
                            uint32_t tsnSatelliteCount,
                            uint32_t dgmSatelliteCount,
                            uint32_t gatewayCount,
                            uint32_t userCount,
                            uint32_t crossLinkCount,
                            const std::string& crossLinkSummary)
{
    MgtConsole() << "[系统初始化] 卫星拓扑建立完成：已读取卫星图文件="
                 << dgm.tle << "," << tsn.tle
                 << "，星座=低轨YG星座 + 中轨TX星座" << std::endl;
    MgtConsole() << "[系统初始化] 低轨YG星座：卫星数量=" << dgmSatelliteCount
                 << "，轨道面数量=" << dgm.orbitNum
                 << "，每轨卫星数量=" << dgm.orbitSat
                 << "，内部编号范围=0-" << (dgmSatelliteCount == 0 ? 0 : dgmSatelliteCount - 1)
                 << std::endl;
    MgtConsole() << "[系统初始化] 中轨TX星座：卫星数量=" << tsnSatelliteCount
                 << "，轨道面数量=" << tsn.orbitNum
                 << "，每轨卫星数量=" << tsn.orbitSat
                 << "，内部编号范围=0-" << (tsnSatelliteCount == 0 ? 0 : tsnSatelliteCount - 1)
                 << std::endl;
    MgtConsole() << "[系统初始化] 跨域网关：YG跨域网关数量="
                 << dgm.crossGateway.positions.size()
                 << "，对应节点="
                 << JoinMgtConstellationGatewayNodes("YG", dgm.crossGateway.positions)
                 << std::endl;
    MgtConsole() << "[系统初始化] 跨域网关：TX跨域网关数量="
                 << tsn.crossGateway.positions.size()
                 << "，对应节点="
                 << JoinMgtConstellationGatewayNodes("TX", tsn.crossGateway.positions)
                 << std::endl;
    MgtConsole() << "[系统初始化] 跨域网关速率：YG="
                 << JoinMgtGatewayBandwidths(dgm.crossGateway.bandwidths)
                 << "，TX=" << JoinMgtGatewayBandwidths(tsn.crossGateway.bandwidths)
                 << std::endl;
    MgtConsole() << "[系统初始化] 星座间跨域链路：TX-YG链路数量=" << crossLinkCount
                 << "，链路速率=300Mbps，对应节点=" << crossLinkSummary
                 << std::endl;
    MgtConsole() << "[系统初始化] 星地链路速率：YG-地面站=500Mbps，TX-地面站=5Gbps，TX-用户=5Gbps"
                 << "，地面站数量=" << gatewayCount
                 << "，用户数量=" << userCount
                 << std::endl;
}

void
PrintMgtProtocolInstallSummary(bool enableMrRsvp)
{
    MgtConsole() << "[协议安装] OSPF v2 已安装：负责星座内/跨域分布式路由计算与转发表生成。"
                 << std::endl;
    if (enableMrRsvp)
    {
        MgtConsole() << "[协议安装] MR-RSVP v1 已安装：负责强优先级任务的多路径资源预留与保护传输。"
                     << std::endl;
    }
    else
    {
        MgtConsole() << "[协议安装] MR-RSVP v1 未启用：强优先级任务不建立资源预留通道。"
                     << std::endl;
    }
}

void
PrintMgtExternalBuildStart(const ExternalEmuMrRuntime& runtime,
                           uint32_t businessId,
                           uint32_t flowId,
                           uint32_t sessionId,
                           uint32_t mrGroupId,
                           double reservedBandwidthKbps,
                           uint32_t requestedPathCount)
{
    MgtConsole() << "[MR-RSVP建链开始] 时间=" << Simulator::Now().GetSeconds() << "s"
                 << "，业务流=" << FormatMgtFlowName(runtime)
                 << "，目标类型=" << ExternalMgtDestinationTypeToChinese(runtime.destinationType)
                 << "，源节点=" << FormatMgtNodeLabel(runtime.sourceSatelliteNode)
                 << "，目标节点=" << FormatMgtNodeLabel(runtime.destinationGatewayNode)
                 << "，业务ID=" << businessId
                 << "，流ID=" << flowId
                 << "，会话ID=" << sessionId
                 << "，MR组ID=" << mrGroupId
                 << "，带宽需求=" << static_cast<uint32_t>(std::max(1.0, reservedBandwidthKbps)) << "Kbps"
                 << "，请求路径数=" << requestedPathCount
                 << std::endl;
}

void
PrintMgtExternalBuildComplete(const ExternalEmuMrRuntime& runtime,
                              uint32_t installedPathCount)
{
    if (!runtime.externalFlow)
    {
        MgtConsole() << "[MR-RSVP建链失败] 时间=" << Simulator::Now().GetSeconds()
                     << "s，原因=外部业务流不存在" << std::endl;
        return;
    }
    const HighPriorityRsvpFlowContext& flow = *runtime.externalFlow;
    MgtConsole() << "[MR-RSVP路径准备] 时间=" << Simulator::Now().GetSeconds() << "s"
                 << "，业务流=" << FormatMgtFlowName(runtime)
                 << "，目标类型=" << ExternalMgtDestinationTypeToChinese(runtime.destinationType)
                 << "，源节点=" << FormatMgtNodeLabel(flow.srcNodeId)
                 << "，目标节点=" << FormatMgtNodeLabel(flow.dstNodeId)
                 << "，业务ID=" << flow.businessId
                 << "，流ID=" << flow.flowId
                 << "，会话ID=" << flow.sessionId
                 << "，MR组ID=" << flow.mrGroupId
                 << "，带宽需求=" << flow.reservedBandwidthKbps << "Kbps"
                 << "，已生成显式路径数=" << installedPathCount
                 << "，完成标志=等待PATH/RESV逐跳资源预留完成"
                 << std::endl;

    uint32_t printedPathIndex = 1;
    for (uint32_t pathId : flow.installResult.installedPathIds)
    {
        auto pathIt = flow.pathNodesById.find(pathId);
        MgtConsole() << "[MR-RSVP路径] 时间=" << Simulator::Now().GetSeconds() << "s"
                     << "，路径" << printedPathIndex++
                     << "，" << FormatMgtFlowBrief(runtime, flow)
                     << "，源节点=" << FormatMgtNodeLabel(flow.srcNodeId)
                     << "，目标节点=" << FormatMgtNodeLabel(flow.dstNodeId)
                     << "，子路径ID=" << pathId
                     << "，子会话ID=" << GetMrChildSessionIdLocal(flow.sessionId, pathId)
                     << "，数据面流ID=" << GetMrDataPlaneFlowIdLocal(flow.flowId, pathId)
                     << "，路径=" << (pathIt == flow.pathNodesById.end() ? std::string("无")
                                                                           : FormatMgtPath(pathIt->second))
                     << std::endl;
    }
}

std::string
JoinMgtPathIds(const std::vector<uint32_t>& pathIds)
{
    if (pathIds.empty())
    {
        return "无";
    }
    std::ostringstream oss;
    for (size_t i = 0; i < pathIds.size(); ++i)
    {
        if (i != 0)
        {
            oss << ",";
        }
        oss << pathIds[i];
    }
    return oss.str();
}

void
PrintMgtExternalPathSignalStart(const ExternalEmuMrRuntime& runtime)
{
    if (!runtime.externalFlow)
    {
        return;
    }
    const HighPriorityRsvpFlowContext& flow = *runtime.externalFlow;
    MgtConsole() << "[MR-RSVP PATH] 时间=" << Simulator::Now().GetSeconds() << "s"
                 << "，" << FormatMgtFlowBrief(runtime, flow)
                 << "，源节点=" << FormatMgtNodeLabel(flow.srcNodeId)
                 << "，目标节点=" << FormatMgtNodeLabel(flow.dstNodeId)
                 << "，PATH集合=" << flow.installResult.installedPathIds.size()
                 << "条子路径逐跳发送"
                 << std::endl;
    for (uint32_t pathId : flow.installResult.installedPathIds)
    {
        auto pathIt = flow.pathNodesById.find(pathId);
        MgtConsole() << "[MR-RSVP PATH-子路径] 时间=" << Simulator::Now().GetSeconds() << "s"
                     << "，" << FormatMgtFlowBrief(runtime, flow)
                     << "，源节点=" << FormatMgtNodeLabel(flow.srcNodeId)
                     << "，目标节点=" << FormatMgtNodeLabel(flow.dstNodeId)
                     << "，子路径ID=" << pathId
                     << "，子会话ID=" << GetMrChildSessionIdLocal(flow.sessionId, pathId)
                     << "，数据面流ID=" << GetMrDataPlaneFlowIdLocal(flow.flowId, pathId)
                     << "，PATH发送路径=" << (pathIt == flow.pathNodesById.end() ? std::string("无")
                                                                                   : FormatMgtPath(pathIt->second))
                     << std::endl;
    }
}

void
PrintMgtExternalResvProgress(const ExternalEmuMrRuntime& runtime,
                             uint32_t receivedResvCount,
                             uint32_t expectedResvCount,
                             const std::vector<uint32_t>& receivedPathIds)
{
    if (!runtime.externalFlow)
    {
        return;
    }
    const HighPriorityRsvpFlowContext& flow = *runtime.externalFlow;
    MgtConsole() << "[MR-RSVP RESV] 时间=" << Simulator::Now().GetSeconds() << "s"
                 << "，" << FormatMgtFlowBrief(runtime, flow)
                 << "，源节点=" << FormatMgtNodeLabel(flow.srcNodeId)
                 << "，目标节点=" << FormatMgtNodeLabel(flow.dstNodeId)
                 << "，源端已收到RESV路径数=" << receivedResvCount << "/" << expectedResvCount
                 << "，累计完成子路径ID=" << JoinMgtPathIds(receivedPathIds)
                 << "，累计完成子会话ID=" << JoinMgtChildSessionIds(flow.sessionId, receivedPathIds)
                 << "，累计完成数据面流ID=" << JoinMgtDataPlaneFlowIds(flow.flowId, receivedPathIds)
                 << std::endl;
}

void
PrintMgtExternalNewResvPathComplete(const ExternalEmuMrRuntime& runtime,
                                    const std::vector<uint32_t>& newlyCompletedPathIds)
{
    if (!runtime.externalFlow)
    {
        return;
    }
    const HighPriorityRsvpFlowContext& flow = *runtime.externalFlow;
    for (uint32_t pathId : newlyCompletedPathIds)
    {
        std::string forwardPath = "无";
        std::string reversePath = "无";
        auto pathIt = flow.pathNodesById.find(pathId);
        if (pathIt != flow.pathNodesById.end())
        {
            forwardPath = FormatMgtPath(pathIt->second);
            std::vector<uint32_t> reversedPath = pathIt->second;
            std::reverse(reversedPath.begin(), reversedPath.end());
            reversePath = FormatMgtPath(reversedPath);
        }
        MgtConsole() << "[MR-RSVP RESV-新完成子路径] 时间=" << Simulator::Now().GetSeconds() << "s"
                     << "，" << FormatMgtFlowBrief(runtime, flow)
                     << "，源节点=" << FormatMgtNodeLabel(flow.srcNodeId)
                     << "，目标节点=" << FormatMgtNodeLabel(flow.dstNodeId)
                     << "，子路径ID=" << pathId
                     << "，子会话ID=" << GetMrChildSessionIdLocal(flow.sessionId, pathId)
                     << "，数据面流ID=" << GetMrDataPlaneFlowIdLocal(flow.flowId, pathId)
                     << "，RESV方向=目标节点返回源节点"
                     << "，PATH正向路径=" << forwardPath
                     << "，RESV返回路径=" << reversePath
                     << std::endl;
    }
}

void
PrintMgtExternalSignalBuildComplete(const ExternalEmuMrRuntime& runtime,
                                    uint32_t receivedResvCount,
                                    uint32_t expectedResvCount)
{
    if (!runtime.externalFlow)
    {
        return;
    }
    const HighPriorityRsvpFlowContext& flow = *runtime.externalFlow;
    std::vector<uint32_t> completedPathIds = GetExternalMrResvCompletedPathIds(runtime);
    if (completedPathIds.empty())
    {
        completedPathIds = flow.installResult.installedPathIds;
        std::sort(completedPathIds.begin(), completedPathIds.end());
    }
    MgtConsole() << "[MR-RSVP建链完成] 时间=" << Simulator::Now().GetSeconds() << "s"
                 << "，" << FormatMgtFlowBrief(runtime, flow)
                 << "，源节点=" << FormatMgtNodeLabel(flow.srcNodeId)
                 << "，目标节点=" << FormatMgtNodeLabel(flow.dstNodeId)
                 << "，带宽需求=" << flow.reservedBandwidthKbps << "Kbps"
                 << "，完成标志=源端已收到" << receivedResvCount << "/" << expectedResvCount
                 << "条路径RESV"
                 << "，累计完成子路径ID=" << JoinMgtPathIds(completedPathIds)
                 << "，累计完成子会话ID=" << JoinMgtChildSessionIds(flow.sessionId, completedPathIds)
                 << "，累计完成数据面流ID=" << JoinMgtDataPlaneFlowIds(flow.flowId, completedPathIds)
                 << std::endl;
}

void
PrintMgtExternalRxProgress(const ExternalEmuMrRuntime& runtime)
{
    if (!runtime.externalFlow)
    {
        return;
    }
    const HighPriorityRsvpFlowContext& flow = *runtime.externalFlow;
    MgtConsole() << "[业务收包] 业务ID=" << flow.businessId
                 << "，流ID=" << flow.flowId
                 << "，源节点=" << FormatMgtNodeLabel(flow.srcNodeId)
                 << "，目标节点=" << FormatMgtNodeLabel(flow.dstNodeId)
                 << "，目标已收包数=" << runtime.destinationUniqueRxPackets
                 << std::endl;
}

void
PrintMgtExternalInputReceiveStopNotice(const ExternalEmuMrRuntime& groundRuntime,
                                       const ExternalEmuMrRuntime& userRuntime,
                                       double externalReceiveStopTimeSeconds,
                                       bool finalNotice)
{
    const uint64_t groundIngressRx = groundRuntime.ingressRxPackets;
    const uint64_t groundAccepted = groundRuntime.ingressAcceptedPackets;
    const uint64_t groundDropped = groundRuntime.ingressDroppedPackets;

    const uint64_t userIngressRx = userRuntime.ingressRxPackets;
    const uint64_t userAccepted = userRuntime.ingressAcceptedPackets;
    const uint64_t userDropped = userRuntime.ingressDroppedPackets;

    const uint64_t totalIngressRx = groundIngressRx + userIngressRx;
    const uint64_t totalAccepted = groundAccepted + userAccepted;
    const uint64_t totalDropped = groundDropped + userDropped;

    MgtConsole() << "[外部输入收包提示] 时间=" << Simulator::Now().GetSeconds() << "s"
                 << "，提示=" << (finalNotice ? "结束收包" : "即将结束收包");
    if (!finalNotice)
    {
        MgtConsole() << "，剩余时间=10s";
    }
    MgtConsole() << "，外部输入接收停止时间=" << externalReceiveStopTimeSeconds << "s"
                 << "，业务流=总体"
                 << "，地面站业务流外部入口总包数=" << groundIngressRx
                 << "，地面站业务流外部入口接收成功包数=" << groundAccepted
                 << "，地面站业务流外部入口丢弃包数=" << groundDropped
                 << "，用户业务流外部入口总包数=" << userIngressRx
                 << "，用户业务流外部入口接收成功包数=" << userAccepted
                 << "，用户业务流外部入口丢弃包数=" << userDropped
                 << "，总体外部入口总包数=" << totalIngressRx
                 << "，总体外部入口接收成功包数=" << totalAccepted
                 << "，总体外部入口丢弃包数=" << totalDropped
                 << std::endl;
}

void
PrintMgtExternalPacketReady(const ExternalEmuMrRuntime& runtime,
                            const std::string& ingressDeviceName,
                            uint16_t ingressUdpDstPort,
                            uint32_t ingressMaxFrameBytes)
{
    MgtConsole() << "[外部业务输入] 已就绪：可以接收外部包进行仿真"
                 << "，入口节点=" << FormatMgtNodeLabel(runtime.sourceSatelliteNode)
                 << "，入口网卡=" << ingressDeviceName
                 << "，入口MAC=" << runtime.ingressEmuMac
                 << "，目标节点=" << FormatMgtNodeLabel(runtime.destinationGatewayNode)
                 << "，目标IP=" << runtime.recommendedTargetGroundIp
                 << "，UDP目的端口=" << ingressUdpDstPort
                 << "，最大入口帧长=" << ingressMaxFrameBytes << "B"
                 << std::endl;
}

static void
PrintExternalMrRuntimeFinalSummary(const std::string& name, const ExternalEmuMrRuntime& runtime)
{
    MgtConsole() << "[强化优先级任务统计] 业务流=" << name
                 << "，源节点=" << FormatMgtNodeLabel(runtime.sourceSatelliteNode)
                 << "，目标节点=" << FormatMgtNodeLabel(runtime.destinationGatewayNode)
                 << "，源节点发包数=" << runtime.mrOriginalTxPackets
                 << "，目标节点收包数=" << runtime.destinationUniqueRxPackets
                 << std::endl;
}

static void
PrintExternalMrOverallFinalSummary(const ExternalEmuMrRuntime& a,
                                   const ExternalEmuMrRuntime& b)
{
    MgtConsole() << "[强化优先级任务统计] 业务流=总体"
                 << "，源节点发包数=" << (a.mrOriginalTxPackets + b.mrOriginalTxPackets)
                 << "，目标节点收包数=" << (a.destinationUniqueRxPackets + b.destinationUniqueRxPackets)
                 << std::endl;
}

void
FlushExternalPendingQueueToMr(ExternalEmuMrRuntime* runtime);

void
ScheduleExternalPendingFlush(ExternalEmuMrRuntime* runtime, Time delay)
{
    if (!runtime)
    {
        return;
    }
    if (runtime->pendingFlushRetryEvent.IsRunning())
    {
        return;
    }
    runtime->pendingFlushRetryEvent =
        Simulator::Schedule(delay, &FlushExternalPendingQueueToMr, runtime);
}


static std::map<ExternalEmuMrRuntime*, uint32_t> g_mgtExternalLastResvCount;
static std::map<ExternalEmuMrRuntime*, std::set<uint32_t>> g_mgtExternalLastPrintedResvPathIds;
static std::set<ExternalEmuMrRuntime*> g_mgtExternalResvCompletionLogged;

std::vector<uint32_t>
GetExternalMrResvCompletedPathIds(const ExternalEmuMrRuntime& runtime)
{
    std::vector<uint32_t> completed;
    if (!runtime.externalFlow || !runtime.externalFlow->senderRsvp)
    {
        return completed;
    }
    const HighPriorityRsvpFlowContext& flow = *runtime.externalFlow;
    for (uint32_t pathId : flow.installResult.installedPathIds)
    {
        const uint32_t childSessionId = GetMrChildSessionIdLocal(flow.sessionId, pathId);
        if (flow.senderRsvp->HasResvState(childSessionId))
        {
            completed.push_back(pathId);
        }
    }
    std::sort(completed.begin(), completed.end());
    return completed;
}

void
PollExternalMrRsvpSignalCompletion(ExternalEmuMrRuntime* runtime)
{
    if (!runtime || !runtime->externalFlow || !runtime->externalFlow->senderRsvp)
    {
        return;
    }

    HighPriorityRsvpFlowContext& flow = *runtime->externalFlow;
    const uint32_t expectedResvCount = static_cast<uint32_t>(flow.installResult.installedPathIds.size());
    if (expectedResvCount == 0)
    {
        return;
    }

    const std::vector<uint32_t> completedPathIds = GetExternalMrResvCompletedPathIds(*runtime);
    const uint32_t completedCount = static_cast<uint32_t>(completedPathIds.size());
    std::vector<uint32_t> newlyCompletedPathIds;
    auto& lastPrintedSet = g_mgtExternalLastPrintedResvPathIds[runtime];
    for (uint32_t pathId : completedPathIds)
    {
        if (lastPrintedSet.find(pathId) == lastPrintedSet.end())
        {
            newlyCompletedPathIds.push_back(pathId);
        }
    }
    for (uint32_t pathId : newlyCompletedPathIds)
    {
        lastPrintedSet.insert(pathId);
    }

    uint32_t& lastCount = g_mgtExternalLastResvCount[runtime];
    if (completedCount != lastCount)
    {
        lastCount = completedCount;
        PrintMgtExternalResvProgress(*runtime, completedCount, expectedResvCount, completedPathIds);
    }
    if (!newlyCompletedPathIds.empty())
    {
        PrintMgtExternalNewResvPathComplete(*runtime, newlyCompletedPathIds);
    }

    if (completedCount >= expectedResvCount)
    {
        if (g_mgtExternalResvCompletionLogged.insert(runtime).second)
        {
            runtime->state = ExternalMrState::ACTIVE;
            PrintMgtExternalSignalBuildComplete(*runtime, completedCount, expectedResvCount);
            ScheduleExternalPendingFlush(runtime, MilliSeconds(1));
        }
        return;
    }

    if (runtime->state == ExternalMrState::BUILDING_MR_RSVP)
    {
        Simulator::Schedule(MilliSeconds(10), &PollExternalMrRsvpSignalCompletion, runtime);
    }
}

void
TriggerExternalMrPathSetAfterAppsReady(ExternalEmuMrRuntime* runtime)
{
    if (!runtime || !runtime->externalFlow || !runtime->externalFlow->senderRsvp)
    {
        return;
    }
    PrintMgtExternalPathSignalStart(*runtime);
    runtime->externalFlow->senderRsvp->SendMrPathSet(runtime->externalFlow->sessionId);
    Simulator::Schedule(MilliSeconds(10), &PollExternalMrRsvpSignalCompletion, runtime);
}

struct ExternalMrBuildContext
{
    NodeContainer* allNodes{nullptr};
    NodeContainer* satellites{nullptr};
    NodeContainer* gateways{nullptr};
    NodeContainer* users{nullptr};

    Ptr<RsvpQosState> qosState;

    std::vector<std::vector<std::string>>* satelliteFlowtables{nullptr};
    NetDeviceContainer* satelliteSwitches{nullptr};
    uint32_t satelliteCount{0};

    std::unordered_map<int, std::vector<int>>* externalOspfBusinessPaths{nullptr};

    std::filesystem::path resultsDir;
    bool allowTopologyFallbackMrPaths{false};

    std::vector<OspfRsvpRouteProvider::OspfAlternateGraphEdge> aggregatedOspfGraphEdges;
    const OspfReadonlyBridgeHelper::BridgeTable* bridgeTable{nullptr};
};

void
RefreshHighPriorityMrDataPlaneFromExplicitPaths(
    MixedBusinessApps& mixedApps,
    const std::unordered_map<int, std::vector<int>>& ospfBusinessPaths,
    NodeContainer& allNodes,
    Ptr<RsvpQosState> qosState,
    std::vector<std::vector<std::string>>& satelliteFlowtables,
    const std::filesystem::path& detailPath,
    bool allowTopologyFallbackMrPaths);

std::string
JoinExternalIntPath(const std::vector<int>& path)
{
    if (path.empty())
    {
        return "none";
    }
    std::ostringstream oss;
    for (size_t i = 0; i < path.size(); ++i)
    {
        if (i != 0)
        {
            oss << "->";
        }
        oss << path[i];
    }
    return oss.str();
}

std::string
JoinExternalPathIds(const std::vector<uint32_t>& pathIds)
{
    if (pathIds.empty())
    {
        return "none";
    }
    std::ostringstream oss;
    for (size_t i = 0; i < pathIds.size(); ++i)
    {
        if (i != 0)
        {
            oss << ",";
        }
        oss << pathIds[i];
    }
    return oss.str();
}

std::string
JoinExternalUintPath(const std::vector<uint32_t>& path)
{
    if (path.empty())
    {
        return "none";
    }
    std::ostringstream oss;
    for (size_t i = 0; i < path.size(); ++i)
    {
        if (i != 0)
        {
            oss << "->";
        }
        oss << path[i];
    }
    return oss.str();
}

Ptr<Node>
FindNodeByIdLocal(const NodeContainer& nodes, uint32_t nodeId);

Ptr<TargetMrSourceRoutingProtocol>
GetOrInstallTargetMrSourceRoutingProtocol(Ptr<Node> node,
                                          int16_t priority,
                                          const std::string& reason);

static constexpr uint32_t kExternalMrPayloadMagic = 0x4d475445;
static constexpr uint16_t kExternalMrPayloadVersion = 1;
static constexpr uint16_t kExternalMrPayloadHeaderLength = 32;

void
AppendBe16(std::vector<uint8_t>& out, uint16_t v)
{
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xffu));
    out.push_back(static_cast<uint8_t>(v & 0xffu));
}

void
AppendBe32(std::vector<uint8_t>& out, uint32_t v)
{
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xffu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xffu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xffu));
    out.push_back(static_cast<uint8_t>(v & 0xffu));
}

void
AppendBe64(std::vector<uint8_t>& out, uint64_t v)
{
    for (int shift = 56; shift >= 0; shift -= 8)
    {
        out.push_back(static_cast<uint8_t>((v >> shift) & 0xffull));
    }
}

bool
ReadBe16(const std::vector<uint8_t>& bytes, size_t& offset, uint16_t& out)
{
    if (offset + 2 > bytes.size())
    {
        return false;
    }
    out = (static_cast<uint16_t>(bytes[offset]) << 8) |
          static_cast<uint16_t>(bytes[offset + 1]);
    offset += 2;
    return true;
}

bool
ReadBe32(const std::vector<uint8_t>& bytes, size_t& offset, uint32_t& out)
{
    if (offset + 4 > bytes.size())
    {
        return false;
    }
    out = (static_cast<uint32_t>(bytes[offset]) << 24) |
          (static_cast<uint32_t>(bytes[offset + 1]) << 16) |
          (static_cast<uint32_t>(bytes[offset + 2]) << 8) |
          static_cast<uint32_t>(bytes[offset + 3]);
    offset += 4;
    return true;
}

bool
ReadBe64(const std::vector<uint8_t>& bytes, size_t& offset, uint64_t& out)
{
    if (offset + 8 > bytes.size())
    {
        return false;
    }
    out = 0;
    for (uint32_t i = 0; i < 8; ++i)
    {
        out = (out << 8) | static_cast<uint64_t>(bytes[offset + i]);
    }
    offset += 8;
    return true;
}

bool
IsValidIpv4Text(const std::string& text)
{
    in_addr addr;
    return inet_pton(AF_INET, text.c_str(), &addr) == 1;
}

bool
IsValidMac48Text(const std::string& text)
{
    if (text.size() != 17)
    {
        return false;
    }
    for (size_t i = 0; i < text.size(); ++i)
    {
        if ((i + 1) % 3 == 0)
        {
            if (text[i] != ':')
            {
                return false;
            }
        }
        else if (!std::isxdigit(static_cast<unsigned char>(text[i])))
        {
            return false;
        }
    }
    return true;
}


Ptr<Node>
GetExternalMgtDestinationNode(const ExternalEmuMrRuntime& runtime)
{
    return runtime.destinationGatewayNode;
}

std::string
GetExternalMgtDestinationLabel(const ExternalEmuMrRuntime& runtime)
{
    return ExternalMgtDestinationTypeToChinese(runtime.destinationType);
}

bool
GetExternalMgtDestinationAttachedSatelliteId(const ExternalEmuMrRuntime& runtime,
                                             uint32_t destinationNodeId,
                                             uint32_t& attachedSatelliteId,
                                             std::string& reason)
{
    if (runtime.destinationType == ExternalMgtDestinationType::USER)
    {
        auto egressIt = UserToSatelliteMap.find(static_cast<int>(destinationNodeId));
        if (egressIt == UserToSatelliteMap.end() || egressIt->second < 0)
        {
            reason = "user_to_satellite_mapping_missing";
            return false;
        }
        attachedSatelliteId = static_cast<uint32_t>(egressIt->second);
        reason = "user_to_satellite_mapping_ok";
        return true;
    }

    auto egressIt = GatewayToSatelliteMap.find(static_cast<int>(destinationNodeId));
    if (egressIt == GatewayToSatelliteMap.end() || egressIt->second < 0)
    {
        reason = "gateway_to_satellite_mapping_missing";
        return false;
    }
    attachedSatelliteId = static_cast<uint32_t>(egressIt->second);
    reason = "gateway_to_satellite_mapping_ok";
    return true;
}

double
ResolveExternalInstallTimeSeconds(double mgtExternalInstallTimeSeconds,
                                  double businessTrafficStartSeconds,
                                  double businessStartOffsetSeconds)
{
    if (mgtExternalInstallTimeSeconds >= 0.0)
    {
        return mgtExternalInstallTimeSeconds;
    }
    if (businessTrafficStartSeconds >= 0.0)
    {
        return businessTrafficStartSeconds;
    }
    return businessStartOffsetSeconds;
}

bool
BuildExternalOspfPrimaryPathForMr(const ExternalEmuMrRuntime& runtime,
                                  const ExternalMrBuildContext& context,
                                  uint32_t businessId,
                                  std::vector<int>& outPath,
                                  std::string& reason)
{
    outPath.clear();
    Ptr<Node> destinationNode = GetExternalMgtDestinationNode(runtime);
    if (!runtime.sourceSatelliteNode || !destinationNode)
    {
        reason = "source_or_destination_node_missing";
        return false;
    }
    if (!context.bridgeTable)
    {
        reason = "bridge_table_not_ready";
        return false;
    }

    const uint32_t sourceSatId = runtime.sourceSatelliteNode->GetId();
    const uint32_t destinationNodeId = destinationNode->GetId();
    uint32_t egressSatId = 0;
    std::string mappingReason;
    if (!GetExternalMgtDestinationAttachedSatelliteId(runtime,
                                                      destinationNodeId,
                                                      egressSatId,
                                                      mappingReason))
    {
        reason = mappingReason;
        return false;
    }

    const uint32_t maxHops = context.satelliteCount == 0 ? 4096u : context.satelliteCount + 8u;
    auto recovered = OspfReadonlyBridgeHelper::RecoverSatellitePath(*context.bridgeTable,
                                                                    sourceSatId,
                                                                    egressSatId,
                                                                    maxHops);
    if (!recovered.success || recovered.satellitePath.empty())
    {
        reason = "recover_satellite_path_failed businessId=" + std::to_string(businessId) +
                 " destinationType=" + ExternalMgtDestinationTypeToText(runtime.destinationType) +
                 " sourceSatId=" + std::to_string(sourceSatId) +
                 " egressSatId=" + std::to_string(egressSatId) +
                 " destinationNodeId=" + std::to_string(destinationNodeId) +
                 " failureReason=" + recovered.failureReason +
                 " failureDetail=" + recovered.failureDetail;
        return false;
    }

    if (recovered.satellitePath.front() != static_cast<int>(sourceSatId))
    {
        reason = "recovered_path_source_mismatch";
        return false;
    }
    if (recovered.satellitePath.back() != static_cast<int>(egressSatId))
    {
        reason = "recovered_path_egress_mismatch";
        return false;
    }

    outPath = recovered.satellitePath;
    outPath.push_back(static_cast<int>(destinationNodeId));
    reason = "source=OspfReadonlyBridgeHelper::RecoverSatellitePath destinationType=" +
             ExternalMgtDestinationTypeToText(runtime.destinationType) +
             " mappingReason=" + mappingReason;
    return true;
}

bool
CreateExternalHighPriorityFlow(ExternalEmuMrRuntime& runtime,
                               uint32_t businessId,
                               uint32_t flowId,
                               uint32_t sessionId,
                               uint32_t mrGroupId,
                               uint16_t controlPort,
                               uint16_t dataPort,
                               uint32_t requestedPathCount,
                               double reservedBandwidthKbps,
                               double startSeconds,
                               double stopSeconds,
                               std::string& reason)
{
    Ptr<Node> destinationNode = GetExternalMgtDestinationNode(runtime);
    if (!runtime.sourceSatelliteNode || !destinationNode)
    {
        reason = "source_or_destination_node_missing";
        return false;
    }

    Ipv4Address srcAddress = GetFirstNonLoopbackAddressLocal(runtime.sourceSatelliteNode);
    if (srcAddress == Ipv4Address::GetAny())
    {
        reason = "source_ipv4_unavailable";
        return false;
    }
    if (runtime.recommendedTargetGroundIp == Ipv4Address::GetAny() ||
        runtime.recommendedTargetGroundIp == Ipv4Address::GetZero())
    {
        reason = "recommended_target_ip_unavailable";
        return false;
    }

    const uint32_t pathCount = std::max<uint32_t>(1u, std::min<uint32_t>(requestedPathCount, 3u));
    const uint32_t reservedKbps =
        static_cast<uint32_t>(std::max(1.0, reservedBandwidthKbps));

    auto applyFlowFields = [&](HighPriorityRsvpFlowContext& flow) {
        flow.businessId = businessId;
        flow.flowId = flowId;
        flow.highPriorityIndex = 0;
        flow.srcNodeId = runtime.sourceSatelliteNode->GetId();
        flow.dstNodeId = destinationNode->GetId();
        flow.srcAddress = srcAddress;
        flow.dstAddress = runtime.recommendedTargetGroundIp;
        flow.sessionId = sessionId;
        flow.controlPort = controlPort;
        flow.dataPort = dataPort;
        flow.mrGroupId = mrGroupId;
        flow.pathCount = pathCount;
        flow.reservedBandwidthKbps = reservedKbps;
        flow.startSeconds = startSeconds;
        flow.stopSeconds = stopSeconds;
        flow.packetSizeBytes =
            g_highPriorityPacketSizeBytes > 0 ? g_highPriorityPacketSizeBytes : 1000u;
        flow.maxPackets = 0;
        flow.intervalSeconds = 1.0;
        flow.deadlineSeconds = std::max(0.0, flow.stopSeconds - flow.startSeconds);
        flow.installResult.requestedPathCount = flow.pathCount;
    };

    if (runtime.externalFlow)
    {
        HighPriorityRsvpFlowContext& flow = *runtime.externalFlow;
        if (flow.businessId == businessId && flow.flowId == flowId &&
            flow.sessionId == sessionId && flow.mrGroupId == mrGroupId)
        {
            applyFlowFields(flow);
            reason = "reused_existing_external_flow";
            return true;
        }
        reason = "external_flow_identity_mismatch";
        return false;
    }

    for (auto& flow : runtime.mixedApps.highPriorityFlows)
    {
        if (flow.businessId == businessId && flow.flowId == flowId &&
            flow.sessionId == sessionId && flow.mrGroupId == mrGroupId)
        {
            runtime.externalFlow = &flow;
            applyFlowFields(flow);
            reason = "reused_existing_external_flow";
            return true;
        }
    }

    HighPriorityRsvpFlowContext flow;
    applyFlowFields(flow);

    runtime.mixedApps.highPriorityFlows.push_back(flow);
    runtime.externalFlow = &runtime.mixedApps.highPriorityFlows.back();
    reason = "created";
    return true;
}

Ptr<Packet>
BuildExternalMrPayloadPacket(const ExternalRawIpv4Packet& item, std::string& reason)
{
    if (item.originalIpv4PacketBytes.empty())
    {
        reason = "original_ipv4_packet_empty";
        return nullptr;
    }
    const uint32_t originalIpv4Length =
        static_cast<uint32_t>(item.originalIpv4PacketBytes.size());
    std::vector<uint8_t> bytes;
    bytes.reserve(kExternalMrPayloadHeaderLength + originalIpv4Length);
    AppendBe32(bytes, kExternalMrPayloadMagic);
    AppendBe16(bytes, kExternalMrPayloadVersion);
    AppendBe16(bytes, kExternalMrPayloadHeaderLength);
    AppendBe64(bytes, item.globalSeq);
    AppendBe32(bytes, originalIpv4Length);
    AppendBe32(bytes, item.originalSrcIp.Get());
    AppendBe32(bytes, item.originalDstIp.Get());
    AppendBe16(bytes, item.originalSrcPort);
    AppendBe16(bytes, item.originalDstPort);
    bytes.insert(bytes.end(),
                 item.originalIpv4PacketBytes.begin(),
                 item.originalIpv4PacketBytes.end());
    if (bytes.size() != kExternalMrPayloadHeaderLength + originalIpv4Length)
    {
        reason = "encoded_length_mismatch";
        return nullptr;
    }
    reason = "ok";
    return Create<Packet>(bytes.data(), bytes.size());
}

bool
ParseExternalMrPayloadPacket(Ptr<const Packet> packet,
                             ExternalRawIpv4Packet& out,
                             std::string& reason)
{
    if (!packet)
    {
        reason = "packet_null";
        return false;
    }
    std::vector<uint8_t> bytes(packet->GetSize());
    if (!bytes.empty())
    {
        packet->CopyData(bytes.data(), bytes.size());
    }
    if (bytes.size() < kExternalMrPayloadHeaderLength)
    {
        reason = "packet_too_short";
        return false;
    }

    size_t offset = 0;
    uint32_t magic = 0;
    uint16_t version = 0;
    uint16_t headerLength = 0;
    uint64_t globalSeq = 0;
    uint32_t originalIpv4Length = 0;
    uint32_t originalSrcIp = 0;
    uint32_t originalDstIp = 0;
    uint16_t originalSrcPort = 0;
    uint16_t originalDstPort = 0;
    if (!ReadBe32(bytes, offset, magic) ||
        !ReadBe16(bytes, offset, version) ||
        !ReadBe16(bytes, offset, headerLength) ||
        !ReadBe64(bytes, offset, globalSeq) ||
        !ReadBe32(bytes, offset, originalIpv4Length) ||
        !ReadBe32(bytes, offset, originalSrcIp) ||
        !ReadBe32(bytes, offset, originalDstIp) ||
        !ReadBe16(bytes, offset, originalSrcPort) ||
        !ReadBe16(bytes, offset, originalDstPort))
    {
        reason = "header_read_failed";
        return false;
    }
    if (magic != kExternalMrPayloadMagic)
    {
        reason = "magic_mismatch";
        return false;
    }
    if (version != kExternalMrPayloadVersion)
    {
        reason = "version_mismatch";
        return false;
    }
    if (headerLength != kExternalMrPayloadHeaderLength)
    {
        reason = "header_length_mismatch";
        return false;
    }
    if (bytes.size() < static_cast<size_t>(headerLength) + originalIpv4Length)
    {
        reason = "original_ipv4_length_exceeds_payload";
        return false;
    }

    out = ExternalRawIpv4Packet{};
    out.globalSeq = globalSeq;
    out.ingressTimeSeconds = Simulator::Now().GetSeconds();
    out.originalSrcIp = Ipv4Address(originalSrcIp);
    out.originalDstIp = Ipv4Address(originalDstIp);
    out.originalSrcPort = originalSrcPort;
    out.originalDstPort = originalDstPort;
    out.originalIpv4PacketBytes.assign(bytes.begin() + headerLength,
                                       bytes.begin() + headerLength + originalIpv4Length);

    if (!out.originalIpv4PacketBytes.empty())
    {
        Ptr<Packet> ipPacket =
            Create<Packet>(out.originalIpv4PacketBytes.data(), out.originalIpv4PacketBytes.size());
        Ipv4Header ipHeader;
        if (ipPacket->RemoveHeader(ipHeader) != 0 &&
            ipHeader.GetProtocol() == UdpL4Protocol::PROT_NUMBER)
        {
            UdpHeader udpHeader;
            if (ipPacket->RemoveHeader(udpHeader) != 0)
            {
                const uint32_t payloadBytes = ipPacket->GetSize();
                out.originalUdpPayloadBytes.resize(payloadBytes);
                if (payloadBytes != 0)
                {
                    ipPacket->CopyData(out.originalUdpPayloadBytes.data(), payloadBytes);
                }
            }
        }
    }

    reason = "ok";
    return true;
}

Ptr<Packet>
BuildExternalEgressUdpPacket(const ExternalRawIpv4Packet& item,
                             Ipv4Address egressSrcIp,
                             Ipv4Address egressDstIp,
                             uint16_t egressSrcPortOverride,
                             uint16_t egressDstPortOverride,
                             std::string& reason)
{
    const uint16_t srcPort =
        egressSrcPortOverride != 0 ? egressSrcPortOverride : item.originalDstPort;
    const uint16_t dstPort =
        egressDstPortOverride != 0 ? egressDstPortOverride : item.originalSrcPort;
    if (egressSrcIp == Ipv4Address::GetAny() || egressSrcIp == Ipv4Address::GetZero() ||
        egressDstIp == Ipv4Address::GetAny() || egressDstIp == Ipv4Address::GetZero())
    {
        reason = "egress_ip_unavailable";
        return nullptr;
    }
    if (srcPort == 0 || dstPort == 0)
    {
        reason = "egress_port_unavailable";
        return nullptr;
    }

    Ptr<Packet> packet = item.originalUdpPayloadBytes.empty()
                             ? Create<Packet>()
                             : Create<Packet>(item.originalUdpPayloadBytes.data(),
                                              item.originalUdpPayloadBytes.size());

    UdpHeader udpHeader;
    udpHeader.SetSourcePort(srcPort);
    udpHeader.SetDestinationPort(dstPort);
    udpHeader.InitializeChecksum(egressSrcIp, egressDstIp, UdpL4Protocol::PROT_NUMBER);
    packet->AddHeader(udpHeader);

    if (packet->GetSize() > std::numeric_limits<uint16_t>::max())
    {
        reason = "ipv4_payload_too_large";
        return nullptr;
    }

    Ipv4Header ipHeader;
    ipHeader.SetSource(egressSrcIp);
    ipHeader.SetDestination(egressDstIp);
    ipHeader.SetProtocol(UdpL4Protocol::PROT_NUMBER);
    ipHeader.SetPayloadSize(static_cast<uint16_t>(packet->GetSize()));
    ipHeader.SetTtl(64);
    ipHeader.SetIdentification(0);
    ipHeader.EnableChecksum();
    packet->AddHeader(ipHeader);

    reason = "ok";
    return packet;
}

bool
SendExternalEgressPacket(ExternalEmuMrRuntime* runtime,
                         const ExternalRawIpv4Packet& item,
                         std::string& reason)
{
    if (!runtime)
    {
        reason = "runtime_null";
        return false;
    }
    if (!runtime->egressEmuDev)
    {
        reason = "egress_emu_device_missing";
        runtime->egressTxFailedPackets++;
        return false;
    }
    if (runtime->egressSrcIp == Ipv4Address::GetAny() ||
        runtime->egressSrcIp == Ipv4Address::GetZero() ||
        runtime->egressDstIp == Ipv4Address::GetAny() ||
        runtime->egressDstIp == Ipv4Address::GetZero())
    {
        reason = "egress_ip_unavailable";
        runtime->egressBuildFailedPackets++;
        return false;
    }

    Ptr<Packet> packet = BuildExternalEgressUdpPacket(item,
                                                      runtime->egressSrcIp,
                                                      runtime->egressDstIp,
                                                      runtime->egressSrcPortOverride,
                                                      runtime->egressDstPortOverride,
                                                      reason);
    if (!packet)
    {
        runtime->egressBuildFailedPackets++;
        return false;
    }

    const uint16_t srcPort = runtime->egressSrcPortOverride != 0
                                 ? runtime->egressSrcPortOverride
                                 : item.originalDstPort;
    const uint16_t dstPort = runtime->egressDstPortOverride != 0
                                 ? runtime->egressDstPortOverride
                                 : item.originalSrcPort;
    const uint32_t packetBytes = packet->GetSize();
    const bool ok = runtime->egressEmuDev->Send(packet,
                                                runtime->egressDstMac,
                                                Ipv4L3Protocol::PROT_NUMBER);
    if (ok)
    {
        runtime->egressTxPackets++;
        if (runtime->egressTxPackets <= 10)
        {
            std::cout << "[MGT外部回发] 已回发 序号=" << item.globalSeq
                      << " 源=" << runtime->egressSrcIp << ":" << srcPort
                      << " 目的=" << runtime->egressDstIp << ":" << dstPort
                      << " UDP净荷字节数=" << item.originalUdpPayloadBytes.size()
                      << " IPv4包字节数=" << packetBytes
                      << " 目的MAC=" << runtime->egressDstMac << std::endl;
        }
        reason = "ok";
        return true;
    }

    runtime->egressTxFailedPackets++;
    reason = "egress_send_failed";
    if (runtime->egressTxFailedPackets <= 10)
    {
        std::cerr << "[MGT外部回发][WARN] tx failed seq=" << item.globalSeq
                  << " reason=" << reason << std::endl;
    }
    return false;
}

void
FlushExternalPendingQueueToMr(ExternalEmuMrRuntime* runtime)
{
    if (!runtime || runtime->state != ExternalMrState::ACTIVE)
    {
        return;
    }
    if (!runtime->externalFlow || !runtime->externalFlow->client)
    {
        std::cerr << "[MGT外部MR][WARN] flush skipped reason=external_client_missing" << std::endl;
        return;
    }

    while (!runtime->pendingQueue.empty())
    {
        const ExternalRawIpv4Packet& item = runtime->pendingQueue.front();

        std::string reason;
        Ptr<Packet> payload = BuildExternalMrPayloadPacket(item, reason);
        if (!payload)
        {
            runtime->mrPayloadBuildDropPackets++;
            std::cerr << "[MGT外部MR][WARN] payload build failed seq=" << item.globalSeq
                      << " reason=" << reason << std::endl;
            runtime->pendingQueue.pop_front();
            continue;
        }

        const uint32_t payloadBytes = payload->GetSize();
        HighPriorityRsvpFlowContext& flow = *runtime->externalFlow;
        const uint64_t beforeOriginal = flow.client->GetOriginalTxPackets();
        const uint64_t beforeReplica = flow.client->GetReplicaTxPackets();

        flow.client->SendExternalPayload(payload, item.globalSeq);

        const uint64_t afterOriginal = flow.client->GetOriginalTxPackets();
        const uint64_t afterReplica = flow.client->GetReplicaTxPackets();
        const uint64_t originalDelta = afterOriginal - beforeOriginal;
        const uint64_t replicaDelta = afterReplica - beforeReplica;
        if (afterOriginal <= beforeOriginal)
        {
            runtime->pendingFlushDeferredCount++;
            if (runtime->pendingFlushDeferredCount <= 10 ||
                (g_mgtDropLogInterval != 0 && runtime->pendingFlushDeferredCount % g_mgtDropLogInterval == 0))
            {
                std::cout << "[MGT外部MR][延迟重试] 序号=" << item.globalSeq
                          << " 原因=客户端未就绪或发送失败"
                          << " 队列长度=" << runtime->pendingQueue.size()
                          << " 延迟次数=" << runtime->pendingFlushDeferredCount
                          << " 打印策略=前10次及按汇总间隔打印"
                          << std::endl;
            }
            ScheduleExternalPendingFlush(runtime, MilliSeconds(100));
            return;
        }

        runtime->mrOriginalTxPackets += originalDelta;
        runtime->mrReplicaTxPackets = afterReplica;
        if (runtime->mrOriginalTxPackets <= 10)
        {
            std::cout << "[MGT外部MR] 已发送外部包 序号=" << item.globalSeq
                      << " 封装净荷字节数=" << payloadBytes
                      << " 原始IPv4字节数=" << item.originalIpv4PacketBytes.size()
                      << " 原始包发送增量=" << originalDelta
                      << " 副本发送增量=" << replicaDelta
                      << std::endl;
        }
        runtime->pendingQueue.pop_front();
    }
}

void
HandleExternalDestinationUniquePacket(ExternalEmuMrRuntime* runtime,
                                 Ptr<const Packet> packet,
                                 Address from,
                                 uint32_t sessionId,
                                 uint32_t flowId,
                                 uint64_t mrSequence)
{
    (void)from;
    if (!runtime)
    {
        return;
    }
    runtime->destinationUniqueRxPackets++;
    runtime->lastDestinationUniqueRxTimeSeconds = Simulator::Now().GetSeconds();

    ExternalRawIpv4Packet decoded;
    std::string reason;
    if (!ParseExternalMrPayloadPacket(packet, decoded, reason))
    {
        runtime->destinationInvalidPayloadPackets++;
        if (runtime->destinationInvalidPayloadPackets <= 10)
        {
            std::cerr << "[MGT外部MR][警告] 目的端去重包净荷无效"
                      << " RSVP会话ID=" << sessionId
                      << " 流ID=" << flowId
                      << " MR序号=" << mrSequence
                      << " 原因=" << reason << std::endl;
        }
        return;
    }

    if (runtime->destinationUniqueRxPackets != 0 &&
        runtime->destinationUniqueRxPackets % 1000 == 0)
    {
        PrintMgtExternalRxProgress(*runtime);
    }

    if (runtime->destinationUniqueRxPackets <= 10)
    {
        std::cout << "[MGT外部MR] 目的端去重接收 序号=" << decoded.globalSeq
                  << " RSVP会话ID=" << sessionId
                  << " 流ID=" << flowId
                  << " MR序号=" << mrSequence
                  << " 原始五元组=" << decoded.originalSrcIp << ":" << decoded.originalSrcPort
                  << "->" << decoded.originalDstIp << ":" << decoded.originalDstPort
                  << " 原始IPv4字节数=" << decoded.originalIpv4PacketBytes.size()
                  << " UDP净荷字节数=" << decoded.originalUdpPayloadBytes.size()
                  << std::endl;
    }

    std::string egressReason;
    if (!SendExternalEgressPacket(runtime, decoded, egressReason) &&
        (runtime->egressTxFailedPackets + runtime->egressBuildFailedPackets) <= 10)
    {
        std::cerr << "[MGT外部回发][WARN] skipped seq=" << decoded.globalSeq
                  << " reason=" << egressReason << std::endl;
    }
}

bool
InstallExternalMrRsvpApplications(ExternalEmuMrRuntime& runtime,
                                  ExternalMrBuildContext& context,
                                  double startSeconds,
                                  double stopSeconds,
                                  std::string& reason)
{
    if (!context.allNodes)
    {
        reason = "all_nodes_not_ready";
        return false;
    }
    if (!runtime.externalFlow)
    {
        reason = "external_flow_missing";
        return false;
    }

    HighPriorityRsvpFlowContext& flow = *runtime.externalFlow;
    if (flow.client && flow.receiver && flow.senderRsvp && flow.receiverRsvp)
    {
        std::cout << "[MGT外部MR] external apps already installed; reuse" << std::endl;
        reason = "external_apps_already_installed";
        return true;
    }
    if (flow.client || flow.receiver || flow.senderRsvp || flow.receiverRsvp)
    {
        reason = "external_apps_partially_installed";
        return false;
    }

    Ptr<Node> srcNode = FindNodeByIdLocal(*context.allNodes, flow.srcNodeId);
    Ptr<Node> dstNode = FindNodeByIdLocal(*context.allNodes, flow.dstNodeId);
    if (!srcNode || !dstNode)
    {
        reason = "source_or_destination_node_missing";
        return false;
    }

    Ptr<OspfApp> srcOspf = FindOspfApp(srcNode);
    if (!srcOspf)
    {
        reason = "source_ospf_app_missing";
        return false;
    }

    flow.effectiveMode = HighPriorityEffectiveMode::FAILED;
    flow.installResult.requestedPathCount = flow.pathCount;
    flow.qosNodeIds.clear();
    flow.qosNodeIds.insert(flow.srcNodeId);
    flow.qosNodeIds.insert(flow.dstNodeId);
    flow.provider = CreateObject<OspfRsvpRouteProvider>();
    flow.provider->SetNode(srcNode);
    flow.provider->SetOspfApp(srcOspf);
    flow.provider->SetAggregatedOspfControlPlaneGraph(context.aggregatedOspfGraphEdges);
    flow.provider->SetEnableTopologyFallback(context.allowTopologyFallbackMrPaths);

    const uint32_t rsvpCapacityKbps = std::max<uint32_t>(
        flow.reservedBandwidthKbps * std::max<uint32_t>(1u, flow.pathCount) * 4u,
        flow.reservedBandwidthKbps + 1u);
    const double now = Simulator::Now().GetSeconds();
    const bool runtimeInstall = now > 1e-9;
    double absoluteStartSeconds = startSeconds;
    if (absoluteStartSeconds <= now)
    {
        absoluteStartSeconds = now + 0.001;
        std::cerr << "[MGT外部MR][WARN] external apps requested startTime is not in future"
                  << " requestedStartTime=" << startSeconds
                  << " now=" << now
                  << " adjustedStartTime=" << absoluteStartSeconds << std::endl;
    }
    const double absoluteStopSeconds = std::max(absoluteStartSeconds + 1.0, stopSeconds);
    const double startDelaySeconds =
        runtimeInstall ? std::max(0.001, absoluteStartSeconds - now) : absoluteStartSeconds;
    const double stopDelaySeconds =
        runtimeInstall ? std::max(startDelaySeconds + 0.001, absoluteStopSeconds - now)
                       : absoluteStopSeconds;
    std::cout << "[MGT外部MR] external apps timing"
              << " time=" << now
              << "s runtimeInstall=" << (runtimeInstall ? "true" : "false")
              << " absoluteStartTime=" << absoluteStartSeconds
              << "s absoluteStopTime=" << absoluteStopSeconds
              << "s startDelay=" << startDelaySeconds
              << "s stopDelay=" << stopDelaySeconds
              << "s ExternalDrivenMode=true" << std::endl;

    flow.senderRsvp = CreateObject<RsvpApp>();
    flow.senderRsvp->SetRole(RsvpApp::SENDER);
    flow.senderRsvp->SetSessionId(flow.sessionId);
    flow.senderRsvp->SetReceiverAddress(flow.dstAddress);
    flow.senderRsvp->SetRequestedBandwidth(flow.reservedBandwidthKbps);
    flow.senderRsvp->SetEnableMrRsvp(true);
    flow.senderRsvp->SetMrSetupMode(RsvpApp::SIGNAL_PER_PATH);
    flow.senderRsvp->SetAttribute("Port", UintegerValue(flow.controlPort));
    flow.senderRsvp->SetMrGroupId(flow.mrGroupId);
    flow.senderRsvp->SetMrTargetPathCount(flow.pathCount);
    flow.senderRsvp->SetMrMinActivePaths(1);
    flow.senderRsvp->SetMrStrictPathCount(false);
    flow.senderRsvp->SetPathRefreshEnabled(false);
    flow.senderRsvp->SetRouteProvider(flow.provider);
    flow.senderRsvp->SetQosState(context.qosState);
    flow.senderRsvp->AddSenderSession(flow.sessionId,
                                      flow.srcAddress,
                                      flow.dstAddress,
                                      flow.reservedBandwidthKbps);
    ConfigureRsvpInterfaceCapacities(flow.senderRsvp, srcNode, rsvpCapacityKbps);
    srcNode->AddApplication(flow.senderRsvp);
    flow.senderRsvp->SetStartTime(Seconds(startDelaySeconds));
    flow.senderRsvp->SetStopTime(Seconds(stopDelaySeconds));
    runtime.mixedApps.rsvpControlApps.Add(flow.senderRsvp);

    flow.receiverRsvp = CreateObject<RsvpApp>();
    flow.receiverRsvp->SetRole(RsvpApp::RECEIVER);
    flow.receiverRsvp->SetSessionId(flow.sessionId);
    flow.receiverRsvp->SetReceiverAddress(flow.dstAddress);
    flow.receiverRsvp->SetRequestedBandwidth(flow.reservedBandwidthKbps);
    flow.receiverRsvp->SetEnableMrRsvp(true);
    flow.receiverRsvp->SetMrSetupMode(RsvpApp::SIGNAL_PER_PATH);
    flow.receiverRsvp->SetAttribute("Port", UintegerValue(flow.controlPort));
    flow.receiverRsvp->SetMrGroupId(flow.mrGroupId);
    flow.receiverRsvp->SetMrTargetPathCount(flow.pathCount);
    flow.receiverRsvp->SetMrMinActivePaths(1);
    flow.receiverRsvp->SetMrStrictPathCount(false);
    flow.receiverRsvp->SetPathRefreshEnabled(false);
    flow.receiverRsvp->SetQosState(context.qosState);
    flow.receiverRsvp->AddReceiverReservation(flow.sessionId,
                                              flow.srcAddress,
                                              flow.dstAddress,
                                              flow.reservedBandwidthKbps);
    ConfigureRsvpInterfaceCapacities(flow.receiverRsvp, dstNode, rsvpCapacityKbps);
    dstNode->AddApplication(flow.receiverRsvp);
    flow.receiverRsvp->SetStartTime(Seconds(startDelaySeconds));
    flow.receiverRsvp->SetStopTime(Seconds(stopDelaySeconds));
    runtime.mixedApps.rsvpControlApps.Add(flow.receiverRsvp);

    uint32_t externalRouterAppCount = 0;
    if (context.satellites)
    {
        for (uint32_t i = 0; i < context.satellites->GetN(); ++i)
        {
            Ptr<Node> routerNode = context.satellites->Get(i);
            if (!routerNode)
            {
                continue;
            }
            const uint32_t routerNodeId = routerNode->GetId();
            if (routerNodeId == flow.srcNodeId || routerNodeId == flow.dstNodeId)
            {
                continue;
            }

            Ptr<RsvpApp> routerRsvp = CreateObject<RsvpApp>();
            routerRsvp->SetRole(RsvpApp::ROUTER);
            routerRsvp->SetSessionId(flow.sessionId);
            routerRsvp->SetReceiverAddress(flow.dstAddress);
            routerRsvp->SetRequestedBandwidth(flow.reservedBandwidthKbps);
            routerRsvp->SetEnableMrRsvp(true);
            routerRsvp->SetMrSetupMode(RsvpApp::SIGNAL_PER_PATH);
            routerRsvp->SetAttribute("Port", UintegerValue(flow.controlPort));
            routerRsvp->SetMrGroupId(flow.mrGroupId);
            routerRsvp->SetMrTargetPathCount(flow.pathCount);
            routerRsvp->SetMrMinActivePaths(1);
            routerRsvp->SetMrStrictPathCount(false);
            routerRsvp->SetPathRefreshEnabled(false);
            routerRsvp->SetRouteProvider(flow.provider);
            routerRsvp->SetQosState(context.qosState);
            ConfigureRsvpInterfaceCapacities(routerRsvp, routerNode, rsvpCapacityKbps);
            routerNode->AddApplication(routerRsvp);
            routerRsvp->SetStartTime(Seconds(startDelaySeconds));
            routerRsvp->SetStopTime(Seconds(stopDelaySeconds));
            runtime.mixedApps.rsvpControlApps.Add(routerRsvp);
            ++externalRouterAppCount;
        }
    }
    std::cout << "[MGT外部MR] SIGNAL_PER_PATH router RSVP apps installed count="
              << externalRouterAppCount
              << " controlPort=" << flow.controlPort << std::endl;

    flow.receiver = CreateObject<RsvpMrUdpReceiver>();
    flow.receiver->SetAttribute("ListenPort", UintegerValue(flow.dataPort));
    flow.receiver->SetAttribute("WindowSize", UintegerValue(10000));
    flow.receiver->TraceConnectWithoutContext(
        "UniquePacketReceived",
        MakeBoundCallback(&HandleExternalDestinationUniquePacket, &runtime));
    dstNode->AddApplication(flow.receiver);
    flow.receiver->SetStartTime(Seconds(startDelaySeconds));
    flow.receiver->SetStopTime(Seconds(stopDelaySeconds));
    runtime.mixedApps.rsvpReceiverApps.Add(flow.receiver);

    flow.client = CreateObject<RsvpTaggedUdpClient>();
    flow.client->SetAttribute("RemoteAddress",
                              AddressValue(InetSocketAddress(flow.dstAddress, flow.dataPort)));
    flow.client->SetAttribute("RemotePort", UintegerValue(flow.dataPort));
    flow.client->SetAttribute("PacketSize", UintegerValue(flow.packetSizeBytes));
    flow.client->SetAttribute("DataRate",
                              DataRateValue(DataRate(std::to_string(flow.reservedBandwidthKbps) + "Kbps")));
    flow.client->SetAttribute("MaxPackets", UintegerValue(0));
    flow.client->SetAttribute("ExternalDrivenMode", BooleanValue(true));
    flow.client->SetAttribute("SessionId", UintegerValue(flow.sessionId));
    flow.client->SetAttribute("FlowId", UintegerValue(flow.flowId));
    flow.client->SetAttribute("IsReserved", BooleanValue(true));
    flow.client->SetAttribute("EnableMrRsvp", BooleanValue(true));
    flow.client->SetAttribute("MrGroupId", UintegerValue(flow.mrGroupId));
    flow.client->SetAttribute("MrReplicaCount", UintegerValue(0));
    flow.client->SetAttribute("EnableSendJitter", BooleanValue(false));
    flow.client->SetAttribute("SendJitterFraction", DoubleValue(0.0));
    flow.client->SetRsvpApp(flow.senderRsvp);
    srcNode->AddApplication(flow.client);
    flow.client->SetStartTime(Seconds(startDelaySeconds));
    flow.client->SetStopTime(Seconds(stopDelaySeconds));
    runtime.mixedApps.rsvpClientApps.Add(flow.client);

    flow.initialInstallEvaluated = true;
    flow.initialInstallSuccess = false;
    flow.initialInstalledPathCount = 0;
    flow.initialEffectiveMode = HighPriorityEffectiveMode::FAILED;
    std::cout << "[MGT外部MR] external apps installed time=" << now
              << "s absoluteStartTime=" << absoluteStartSeconds
              << "s absoluteStopTime=" << absoluteStopSeconds
              << "s startDelay=" << startDelaySeconds
              << "s stopDelay=" << stopDelaySeconds
              << "s ExternalDrivenMode=true" << std::endl;
    reason = "installed_external_driven_apps";
    return true;
}

struct ExternalMrSourceRouteInstallSummary
{
    uint32_t candidateFlowCount{0};
    uint32_t installedFlowCount{0};
    uint32_t failedFlowCount{0};
};

ExternalMrSourceRouteInstallSummary
InstallExternalMrSourceFlowRoutes(ExternalEmuMrRuntime& runtime,
                                  ExternalMrBuildContext& context,
                                  uint32_t priority)
{
    ExternalMrSourceRouteInstallSummary summary;
    const double now = Simulator::Now().GetSeconds();

    if (!runtime.externalFlow)
    {
        ++summary.failedFlowCount;
        std::cerr << "[MGT外部MR][SOURCE-ROUTE][ERROR] external flow missing"
                  << " time=" << now << "s" << std::endl;
        return summary;
    }
    if (!context.allNodes)
    {
        ++summary.failedFlowCount;
        std::cerr << "[MGT外部MR][SOURCE-ROUTE][ERROR] allNodes not ready"
                  << " time=" << now << "s" << std::endl;
        return summary;
    }

    const HighPriorityRsvpFlowContext& flow = *runtime.externalFlow;
    if (flow.client)
    {
        flow.client->ClearMrPathSourceOutInterfaces();
    }

    Ptr<Node> sourceNode = FindNodeByIdLocal(*context.allNodes, flow.srcNodeId);
    if (!sourceNode)
    {
        ++summary.failedFlowCount;
        std::cerr << "[MGT外部MR][SOURCE-ROUTE][ERROR] source node missing"
                  << " time=" << now
                  << "s sourceNodeId=" << flow.srcNodeId
                  << " baseFlowId=" << flow.flowId << std::endl;
        return summary;
    }

    Ptr<TargetMrSourceRoutingProtocol> protocol =
        GetOrInstallTargetMrSourceRoutingProtocol(sourceNode,
                                                  static_cast<int16_t>(priority),
                                                  "external-mgt-mr-child-flow");
    if (!protocol)
    {
        ++summary.failedFlowCount;
        std::cerr << "[MGT外部MR][SOURCE-ROUTE][ERROR] source routing protocol install failed"
                  << " time=" << now
                  << "s sourceNodeId=" << flow.srcNodeId
                  << " baseFlowId=" << flow.flowId
                  << " priority=" << priority << std::endl;
        return summary;
    }

    auto resolveDirectFirstHopInterface =
        [](Ptr<Node> srcNode,
           Ptr<Node> hopNode,
           Ipv4Address& resolvedNextHop,
           uint32_t& resolvedOutInterface) -> bool
    {
        if (!srcNode || !hopNode)
        {
            return false;
        }

        Ptr<Ipv4> srcIpv4 = srcNode->GetObject<Ipv4>();
        Ptr<Ipv4> hopIpv4 = hopNode->GetObject<Ipv4>();
        if (!srcIpv4 || !hopIpv4)
        {
            return false;
        }

        for (uint32_t devIndex = 0; devIndex < srcNode->GetNDevices(); ++devIndex)
        {
            Ptr<NetDevice> srcDev = srcNode->GetDevice(devIndex);
            if (!srcDev)
            {
                continue;
            }

            const std::string typeName = srcDev->GetInstanceTypeId().GetName();
            if (typeName.find("LoopbackNetDevice") != std::string::npos ||
                typeName.find("EmuFdNetDevice") != std::string::npos ||
                typeName.find("GSLNetDevice") != std::string::npos)
            {
                continue;
            }

            Ptr<Channel> channel = srcDev->GetChannel();
            if (!channel)
            {
                continue;
            }

            const int32_t srcIf = srcIpv4->GetInterfaceForDevice(srcDev);
            if (srcIf < 0)
            {
                continue;
            }

            for (uint32_t chIndex = 0; chIndex < channel->GetNDevices(); ++chIndex)
            {
                Ptr<NetDevice> remoteDev = channel->GetDevice(chIndex);
                if (!remoteDev || remoteDev == srcDev || remoteDev->GetNode() != hopNode)
                {
                    continue;
                }

                const int32_t hopIf = hopIpv4->GetInterfaceForDevice(remoteDev);
                if (hopIf < 0)
                {
                    continue;
                }

                for (uint32_t addrIndex = 0;
                     addrIndex < hopIpv4->GetNAddresses(static_cast<uint32_t>(hopIf));
                     ++addrIndex)
                {
                    Ipv4InterfaceAddress addr =
                        hopIpv4->GetAddress(static_cast<uint32_t>(hopIf), addrIndex);
                    Ipv4Address local = addr.GetLocal();
                    if (local != Ipv4Address::GetAny() &&
                        local != Ipv4Address("127.0.0.1"))
                    {
                        resolvedNextHop = local;
                        resolvedOutInterface = static_cast<uint32_t>(srcIf);
                        return true;
                    }
                }
            }
        }

        return false;
    };

    for (uint32_t pathId : flow.installResult.installedPathIds)
    {
        ++summary.candidateFlowCount;
        const uint32_t dataPlaneFlowId = GetMrDataPlaneFlowIdLocal(flow.flowId, pathId);

        auto pathIt = flow.pathNodesById.find(pathId);
        if (pathIt == flow.pathNodesById.end())
        {
            ++summary.failedFlowCount;
            std::cerr << "[MGT外部MR][SOURCE-ROUTE][ERROR] missing explicit path"
                      << " time=" << now
                      << "s sourceNodeId=" << flow.srcNodeId
                      << " baseFlowId=" << flow.flowId
                      << " pathId=" << pathId
                      << " dataPlaneFlowId=" << dataPlaneFlowId << std::endl;
            continue;
        }

        const std::vector<uint32_t>& path = pathIt->second;
        if (path.size() < 2)
        {
            ++summary.failedFlowCount;
            std::cerr << "[MGT外部MR][SOURCE-ROUTE][ERROR] explicit path too short"
                      << " time=" << now
                      << "s sourceNodeId=" << flow.srcNodeId
                      << " baseFlowId=" << flow.flowId
                      << " pathId=" << pathId
                      << " dataPlaneFlowId=" << dataPlaneFlowId
                      << " pathSize=" << path.size() << std::endl;
            continue;
        }

        if (path.front() != flow.srcNodeId)
        {
            ++summary.failedFlowCount;
            std::cerr << "[MGT外部MR][SOURCE-ROUTE][ERROR] explicit path source mismatch"
                      << " time=" << now
                      << "s expectedSourceNodeId=" << flow.srcNodeId
                      << " actualSourceNodeId=" << path.front()
                      << " baseFlowId=" << flow.flowId
                      << " pathId=" << pathId
                      << " dataPlaneFlowId=" << dataPlaneFlowId << std::endl;
            continue;
        }

        bool pathRouteInstalled = true;

        for (uint32_t hopIndex = 0; hopIndex + 1 < path.size(); ++hopIndex)
        {
            const uint32_t currentNodeId = path[hopIndex];
            const uint32_t nextNodeId = path[hopIndex + 1];

            if (nextNodeId == flow.dstNodeId)
            {
                std::cout << "[MGT外部MR][SOURCE-ROUTE] skip-destination-hop"
                          << " time=" << now
                          << "s baseFlowId=" << flow.flowId
                          << " pathId=" << pathId
                          << " dataPlaneFlowId=" << dataPlaneFlowId
                          << " hopIndex=" << hopIndex
                          << " hopTotal=" << (path.size() - 1)
                          << " currentNodeId=" << currentNodeId
                          << " nextNodeId=" << nextNodeId
                          << " reason=use-normal-gsl-routing-for-final-user-hop"
                          << std::endl;
                continue;
            }

            Ptr<Node> currentNode = FindNodeByIdLocal(*context.allNodes, currentNodeId);
            Ptr<Node> nextNode = FindNodeByIdLocal(*context.allNodes, nextNodeId);
            if (!currentNode || !nextNode)
            {
                pathRouteInstalled = false;
                ++summary.failedFlowCount;
                std::cerr << "[MGT外部MR][SOURCE-ROUTE][ERROR] hop node missing"
                          << " time=" << now
                          << "s baseFlowId=" << flow.flowId
                          << " pathId=" << pathId
                          << " dataPlaneFlowId=" << dataPlaneFlowId
                          << " hopIndex=" << hopIndex
                          << " currentNodeId=" << currentNodeId
                          << " nextNodeId=" << nextNodeId << std::endl;
                break;
            }

            Ipv4Address nextHop = Ipv4Address::GetAny();
            uint32_t outInterface = RsvpApp::RSVP_INVALID_INTERFACE;
            bool resolved = resolveDirectFirstHopInterface(currentNode,
                                                           nextNode,
                                                           nextHop,
                                                           outInterface);
            if (!resolved)
            {
                resolved = ResolveNextHopAddressAndOutInterfaceOnLinkLocal(currentNode,
                                                                           nextNode,
                                                                           nextHop,
                                                                           outInterface);
            }
            if (!resolved)
            {
                pathRouteInstalled = false;
                ++summary.failedFlowCount;
                std::cerr << "[MGT外部MR][SOURCE-ROUTE][ERROR] hop next hop unresolved"
                          << " time=" << now
                          << "s baseFlowId=" << flow.flowId
                          << " pathId=" << pathId
                          << " dataPlaneFlowId=" << dataPlaneFlowId
                          << " hopIndex=" << hopIndex
                          << " currentNodeId=" << currentNodeId
                          << " nextNodeId=" << nextNodeId
                          << " nextHop=" << nextHop
                          << " outInterface=" << outInterface << std::endl;
                break;
            }

            Ptr<TargetMrSourceRoutingProtocol> hopProtocol =
                GetOrInstallTargetMrSourceRoutingProtocol(currentNode,
                                                          static_cast<int16_t>(priority),
                                                          "external-mgt-mr-child-flow-hop");
            if (!hopProtocol)
            {
                pathRouteInstalled = false;
                ++summary.failedFlowCount;
                std::cerr << "[MGT外部MR][SOURCE-ROUTE][ERROR] hop routing protocol install failed"
                          << " time=" << now
                          << "s baseFlowId=" << flow.flowId
                          << " pathId=" << pathId
                          << " dataPlaneFlowId=" << dataPlaneFlowId
                          << " hopIndex=" << hopIndex
                          << " currentNodeId=" << currentNodeId
                          << " nextNodeId=" << nextNodeId
                          << " priority=" << priority << std::endl;
                break;
            }

            hopProtocol->AddFlowRoute(dataPlaneFlowId, outInterface, nextHop, nextNodeId);

            if (hopIndex == 0 && flow.client)
            {
                flow.client->SetMrPathSourceOutInterface(pathId, outInterface);
            }

            std::cout << "[MGT外部MR][SOURCE-ROUTE] installed"
                      << " time=" << now
                      << "s baseFlowId=" << flow.flowId
                      << " pathId=" << pathId
                      << " dataPlaneFlowId=" << dataPlaneFlowId
                      << " hopIndex=" << hopIndex
                      << " hopTotal=" << (path.size() - 1)
                      << " currentNodeId=" << currentNodeId
                      << " nextNodeId=" << nextNodeId
                      << " outInterface=" << outInterface
                      << " nextHop=" << nextHop
                      << std::endl;
        }

        if (pathRouteInstalled)
        {
            ++summary.installedFlowCount;
        }

    }

    std::cout << "[MGT外部MR][SOURCE-ROUTE] summary"
              << " time=" << now
              << "s sourceNodeId=" << flow.srcNodeId
              << " baseFlowId=" << flow.flowId
              << " candidateFlowCount=" << summary.candidateFlowCount
              << " installedFlowCount=" << summary.installedFlowCount
              << " failedFlowCount=" << summary.failedFlowCount
              << std::endl;
    return summary;
}

void
DumpExternalMrInstalledExplicitPaths(const ExternalEmuMrRuntime& runtime)
{
    const double now = Simulator::Now().GetSeconds();
    if (!runtime.externalFlow)
    {
        std::cerr << "[MGT外部MR][PATH-DUMP][ERROR] external flow missing"
                  << " time=" << now << "s" << std::endl;
        return;
    }

    const HighPriorityRsvpFlowContext& flow = *runtime.externalFlow;
    Ptr<Node> destinationNode = GetExternalMgtDestinationNode(runtime);
    const uint32_t destinationNodeId = destinationNode ? destinationNode->GetId() : flow.dstNodeId;
    for (uint32_t pathId : flow.installResult.installedPathIds)
    {
        const uint32_t dataPlaneFlowId = GetMrDataPlaneFlowIdLocal(flow.flowId, pathId);
        auto pathIt = flow.pathNodesById.find(pathId);
        if (pathIt == flow.pathNodesById.end())
        {
            std::cerr << "[MGT外部MR][PATH-DUMP][ERROR] missing pathNodes"
                      << " time=" << now
                      << "s baseFlowId=" << flow.flowId
                      << " pathId=" << pathId
                      << " dataPlaneFlowId=" << dataPlaneFlowId << std::endl;
            continue;
        }

        const std::vector<uint32_t>& path = pathIt->second;
        std::cout << "[MGT外部MR][PATH-DUMP]"
                  << " time=" << now
                  << "s baseFlowId=" << flow.flowId
                  << " pathId=" << pathId
                  << " dataPlaneFlowId=" << dataPlaneFlowId
                  << " nodeCount=" << path.size()
                  << " nodes=" << JoinExternalUintPath(path) << std::endl;
        if (path.size() < 2)
        {
            std::cerr << "[MGT外部MR][PATH-DUMP][ERROR] path too short"
                      << " time=" << now
                      << "s baseFlowId=" << flow.flowId
                      << " pathId=" << pathId
                      << " dataPlaneFlowId=" << dataPlaneFlowId
                      << " nodeCount=" << path.size() << std::endl;
            continue;
        }
        if (path.front() != flow.srcNodeId)
        {
            std::cerr << "[MGT外部MR][PATH-DUMP][ERROR] source mismatch"
                      << " time=" << now
                      << "s baseFlowId=" << flow.flowId
                      << " pathId=" << pathId
                      << " dataPlaneFlowId=" << dataPlaneFlowId
                      << " expectedSourceNodeId=" << flow.srcNodeId
                      << " actualSourceNodeId=" << path.front() << std::endl;
        }
        if (path.back() != flow.dstNodeId || path.back() != destinationNodeId)
        {
            std::cerr << "[MGT外部MR][PATH-DUMP][WARN] destination mismatch"
                      << " time=" << now
                      << "s baseFlowId=" << flow.flowId
                      << " pathId=" << pathId
                      << " dataPlaneFlowId=" << dataPlaneFlowId
                      << " destinationType=" << ExternalMgtDestinationTypeToText(runtime.destinationType)
                      << " expectedFlowDstNodeId=" << flow.dstNodeId
                      << " expectedDestinationNodeId=" << destinationNodeId
                      << " actualDstNodeId=" << path.back() << std::endl;
        }
    }
}

bool
ResolveFlowtableOutPortForNodeHop(Ptr<Node> currentNode,
                                  Ptr<Node> nextNode,
                                  uint32_t& outPort,
                                  Ipv4Address& nextHopAddress,
                                  std::string& reason)
{
    outPort = RsvpApp::RSVP_INVALID_INTERFACE;
    nextHopAddress = Ipv4Address::GetAny();
    if (!currentNode || !nextNode)
    {
        reason = "node_missing";
        return false;
    }
    if (!ResolveNextHopAddressOnLinkLocal(currentNode, nextNode, nextHopAddress))
    {
        reason = "next_hop_address_unresolved";
        return false;
    }

    Ptr<NetDevice> matchedDev;
    auto findPeerDev = [&](bool p2pOnly) -> bool {
        for (uint32_t devIdx = 0; devIdx < currentNode->GetNDevices(); ++devIdx)
        {
            Ptr<NetDevice> dev = currentNode->GetDevice(devIdx);
            if (!dev)
            {
                continue;
            }
            Ptr<Channel> ch = dev->GetChannel();
            if (!ch)
            {
                continue;
            }
            const bool isP2P = DynamicCast<PointToPointChannel>(ch) != nullptr;
            if (p2pOnly && !isP2P)
            {
                continue;
            }
            if (!p2pOnly && isP2P)
            {
                continue;
            }
            for (uint32_t p = 0; p < ch->GetNDevices(); ++p)
            {
                Ptr<NetDevice> peerDev = ch->GetDevice(p);
                if (!peerDev || peerDev == dev)
                {
                    continue;
                }
                Ptr<Node> peerNode = peerDev->GetNode();
                if (peerNode && peerNode->GetId() == nextNode->GetId())
                {
                    matchedDev = dev;
                    return true;
                }
            }
        }
        return false;
    };

    if (!(findPeerDev(true) || findPeerDev(false)))
    {
        reason = "peer_device_not_found";
        return false;
    }

    for (uint32_t devIdx = 0; devIdx < currentNode->GetNDevices(); ++devIdx)
    {
        Ptr<satelliteNetDevice> satDev =
            DynamicCast<satelliteNetDevice>(currentNode->GetDevice(devIdx));
        if (!satDev)
        {
            continue;
        }
        const int32_t portSigned = satDev->LookupPortIndexForNetDevice(matchedDev);
        if (portSigned < 0)
        {
            reason = "outport_not_found";
            return false;
        }
        outPort = static_cast<uint32_t>(portSigned);
        reason = "ok";
        return true;
    }

    reason = "satellite_switch_missing";
    return false;
}

struct ParsedFlowtableEntryLocal
{
    bool valid{false};
    uint32_t outPort{RsvpApp::RSVP_INVALID_INTERFACE};
    uint32_t nextNodeId{0};
    uint32_t flowId{0};
};

ParsedFlowtableEntryLocal
ParseFlowtableEntryLocal(const std::string& entry)
{
    ParsedFlowtableEntryLocal parsed;
    std::vector<std::string> fields;
    std::stringstream ss(entry);
    std::string field;
    while (std::getline(ss, field, ','))
    {
        fields.push_back(field);
    }
    if (fields.size() < 7)
    {
        return parsed;
    }
    try
    {
        parsed.outPort = static_cast<uint32_t>(std::stoul(fields[4]));
        parsed.nextNodeId = static_cast<uint32_t>(std::stoul(fields[5]));
        parsed.flowId = static_cast<uint32_t>(std::stoul(fields[6]));
        parsed.valid = true;
    }
    catch (const std::exception&)
    {
        parsed.valid = false;
    }
    return parsed;
}

void
VerifyExternalMrFlowtableAlongInstalledPaths(const ExternalEmuMrRuntime& runtime,
                                             const ExternalMrBuildContext& context)
{
    const double now = Simulator::Now().GetSeconds();
    if (!runtime.externalFlow)
    {
        std::cerr << "[MGT外部MR][流表校验][错误] 外部流上下文缺失"
                  << " 时间=" << now << "s" << std::endl;
        return;
    }
    if (!context.allNodes || !context.satelliteFlowtables)
    {
        std::cerr << "[MGT外部MR][流表校验][警告] 无法读取流表项"
                  << " 时间=" << now
                  << "s 原因=上下文未就绪" << std::endl;
        return;
    }

    const HighPriorityRsvpFlowContext& flow = *runtime.externalFlow;
    for (uint32_t pathId : flow.installResult.installedPathIds)
    {
        const uint32_t dataPlaneFlowId = GetMrDataPlaneFlowIdLocal(flow.flowId, pathId);
        auto pathIt = flow.pathNodesById.find(pathId);
        if (pathIt == flow.pathNodesById.end())
        {
            std::cerr << "[MGT外部MR][流表校验][错误] 显式路径缺失"
                      << " 时间=" << now
                      << "s 路径ID=" << pathId
                      << " 数据面流ID=" << dataPlaneFlowId << std::endl;
            continue;
        }

        const std::vector<uint32_t>& path = pathIt->second;
        for (size_t hopIndex = 0; hopIndex + 1 < path.size(); ++hopIndex)
        {
            const uint32_t nodeId = path[hopIndex];
            const uint32_t nextNodeId = path[hopIndex + 1];
            if (nodeId >= context.satelliteFlowtables->size())
            {
                if (MgtLogEnabled(MgtLogLevel::DEBUG))
                {
                    std::cout << "[MGT外部MR][流表校验]"
                              << " 时间=" << now
                              << "s 路径ID=" << pathId
                              << " 数据面流ID=" << dataPlaneFlowId
                              << " 跳序号=" << hopIndex
                              << " 当前节点=" << nodeId
                              << " 下一跳节点=" << nextNodeId
                              << " 期望出端口=NA"
                              << " 是否已安装=否"
                              << " 已安装出端口=NA"
                              << " 结果=跳过非卫星节点" << std::endl;
                }
                continue;
            }

            Ptr<Node> currentNode = FindNodeByIdLocal(*context.allNodes, nodeId);
            Ptr<Node> nextNode = FindNodeByIdLocal(*context.allNodes, nextNodeId);
            uint32_t expectedOutport = RsvpApp::RSVP_INVALID_INTERFACE;
            Ipv4Address nextHopAddress;
            std::string resolveReason;
            const bool expectedResolved = ResolveFlowtableOutPortForNodeHop(currentNode,
                                                                            nextNode,
                                                                            expectedOutport,
                                                                            nextHopAddress,
                                                                            resolveReason);
            if (!expectedResolved)
            {
                std::cerr << "[MGT外部MR][流表校验][警告] 无法读取流表项"
                          << " 时间=" << now
                          << "s 路径ID=" << pathId
                          << " 数据面流ID=" << dataPlaneFlowId
                          << " 当前节点=" << nodeId
                          << " 下一跳节点=" << nextNodeId
                          << " 期望出端口=NA"
                          << " 原因=" << resolveReason << std::endl;
                continue;
            }

            bool foundFlowId = false;
            uint32_t installedOutport = RsvpApp::RSVP_INVALID_INTERFACE;
            uint32_t installedNextNodeId = 0;
            std::string result = "MISSING";
            const auto& entries = (*context.satelliteFlowtables)[nodeId];
            for (const std::string& entry : entries)
            {
                const ParsedFlowtableEntryLocal parsed = ParseFlowtableEntryLocal(entry);
                if (!parsed.valid || parsed.flowId != dataPlaneFlowId)
                {
                    continue;
                }
                foundFlowId = true;
                installedOutport = parsed.outPort;
                installedNextNodeId = parsed.nextNodeId;
                if (parsed.outPort == expectedOutport && parsed.nextNodeId == nextNodeId)
                {
                    result = "OK";
                    break;
                }
                result = "MISMATCH";
            }

            if (MgtLogEnabled(MgtLogLevel::DEBUG))
            {
                std::cout << "[MGT外部MR][流表校验]"
                          << " 时间=" << now
                          << "s 路径ID=" << pathId
                          << " 数据面流ID=" << dataPlaneFlowId
                          << " 跳序号=" << hopIndex
                          << " 当前节点=" << nodeId
                          << " 下一跳节点=" << nextNodeId
                          << " 期望出端口=" << expectedOutport
                          << " 是否已安装=" << (foundFlowId ? "是" : "否")
                          << " 已安装出端口="
                          << (foundFlowId ? std::to_string(installedOutport) : "NA")
                          << " 已安装下一跳="
                          << (foundFlowId ? std::to_string(installedNextNodeId) : "NA")
                          << " 结果=" << result << std::endl;
            }
        }
    }
}


bool
EnsureExternalMrSourceMyRoutingProtocolFirst(Ptr<Node> sourceNode, const std::string& reason)
{
    if (!sourceNode)
    {
        std::cerr << "[MGT外部MR][路由修复失败]"
                  << " 原因=" << reason
                  << " sourceNode=null" << std::endl;
        return false;
    }

    Ptr<Ipv4> ipv4 = sourceNode->GetObject<Ipv4>();
    if (!ipv4)
    {
        std::cerr << "[MGT外部MR][路由修复失败]"
                  << " 原因=" << reason
                  << " 源节点=" << sourceNode->GetId()
                  << " ipv4=null" << std::endl;
        return false;
    }

    Ptr<Ipv4RoutingProtocol> topRouting = ipv4->GetRoutingProtocol();
    const std::string topType =
        topRouting ? topRouting->GetInstanceTypeId().GetName() : std::string("none");

    if (DynamicCast<MyRoutingProtocol>(topRouting))
    {
        std::cout << "[MGT外部MR][路由修复]"
                  << " 源节点=" << sourceNode->GetId()
                  << " 顶层路由协议=" << topType
                  << " 结果=已是MyRoutingProtocol"
                  << std::endl;
        return true;
    }

    Ipv4StaticRoutingHelper staticHelper;
    Ptr<Ipv4StaticRouting> staticRouting = staticHelper.GetStaticRouting(ipv4);

    Ptr<Ipv4ListRouting> listRouting = DynamicCast<Ipv4ListRouting>(topRouting);
    Ptr<MyRoutingProtocol> myRouting = CreateObject<MyRoutingProtocol>();
    if (staticRouting)
    {
        myRouting->SetStaticRoutingFallback(staticRouting);
    }

    if (listRouting)
    {
        const uint32_t childCount = listRouting->GetNRoutingProtocols();
        for (uint32_t i = 0; i < childCount; ++i)
        {
            int16_t priority = 0;
            Ptr<Ipv4RoutingProtocol> child = listRouting->GetRoutingProtocol(i, priority);
            if (DynamicCast<MyRoutingProtocol>(child) && priority >= 300)
            {
                std::cout << "[MGT外部MR][路由修复]"
                          << " 源节点=" << sourceNode->GetId()
                          << " 顶层路由协议=" << topType
                          << " 结果=已存在高优先级MyRoutingProtocol"
                          << " 优先级=" << priority
                          << std::endl;
                return true;
            }
        }

        listRouting->AddRoutingProtocol(myRouting, 300);
        std::cout << "[MGT外部MR][路由修复]"
                  << " 源节点=" << sourceNode->GetId()
                  << " 顶层路由协议=" << topType
                  << " 操作=插入MyRoutingProtocol到Ipv4ListRouting"
                  << " 优先级=300"
                  << " 静态路由兜底=" << (staticRouting ? "是" : "否")
                  << std::endl;
        return true;
    }

    ipv4->SetRoutingProtocol(myRouting);
    std::cout << "[MGT外部MR][路由修复]"
              << " 源节点=" << sourceNode->GetId()
              << " 原顶层路由协议=" << topType
              << " 操作=替换为MyRoutingProtocol"
              << " 静态路由兜底=" << (staticRouting ? "是" : "否")
              << std::endl;
    return true;
}

bool
TriggerExternalMrRsvpBuild(ExternalEmuMrRuntime* runtime,
                           ExternalMrBuildContext* context,
                           uint32_t businessId,
                           uint32_t flowId,
                           uint32_t sessionId,
                           uint32_t mrGroupId,
                           uint16_t controlPort,
                           uint16_t dataPort,
                           uint32_t requestedPathCount,
                           double reservedBandwidthKbps,
                           double mrStopTime,
                           std::string& reason)
{
    if (!runtime || !context)
    {
        reason = "runtime_or_context_null";
        return false;
    }
    if (runtime->state != ExternalMrState::IDLE)
    {
        reason = "state_not_idle";
        return true;
    }
    if (runtime->pendingQueue.empty())
    {
        reason = "pending_queue_empty";
        return false;
    }
    if (!context->allNodes || !context->externalOspfBusinessPaths ||
        !context->satelliteFlowtables || !context->satelliteSwitches)
    {
        runtime->state = ExternalMrState::FAILED;
        reason = "build_context_not_ready";
        return false;
    }

    runtime->state = ExternalMrState::BUILDING_MR_RSVP;
    const double now = Simulator::Now().GetSeconds();
    if (!runtime->externalFlow)
    {
        std::cerr << "[MGT外部MR][WARN] external flow missing at trigger; creating fallback"
                  << std::endl;
        if (!CreateExternalHighPriorityFlow(*runtime,
                                            businessId,
                                            flowId,
                                            sessionId,
                                            mrGroupId,
                                            controlPort,
                                            dataPort,
                                            requestedPathCount,
                                            reservedBandwidthKbps,
                                            now,
                                            mrStopTime,
                                            reason))
        {
            runtime->state = ExternalMrState::FAILED;
            return false;
        }
    }

    if (!runtime->externalFlow->client || !runtime->externalFlow->receiver ||
        !runtime->externalFlow->senderRsvp || !runtime->externalFlow->receiverRsvp)
    {
        std::cerr << "[MGT外部MR][WARN] external apps missing at trigger; installing fallback"
                  << std::endl;
        if (!InstallExternalMrRsvpApplications(*runtime,
                                               *context,
                                               now,
                                               mrStopTime,
                                               reason))
        {
            runtime->state = ExternalMrState::FAILED;
            return false;
        }
    }

    std::vector<int> primaryPath;
    if (!BuildExternalOspfPrimaryPathForMr(*runtime,
                                           *context,
                                           businessId,
                                           primaryPath,
                                           reason))
    {
        runtime->state = ExternalMrState::FAILED;
        return false;
    }
    (*context->externalOspfBusinessPaths)[static_cast<int>(businessId)] = primaryPath;

    const std::filesystem::path detailPath =
        context->resultsDir / "external_mgt_mr_dataplane_refresh.txt";
    RefreshHighPriorityMrDataPlaneFromExplicitPaths(runtime->mixedApps,
                                                    *context->externalOspfBusinessPaths,
                                                    *context->allNodes,
                                                    context->qosState,
                                                    *context->satelliteFlowtables,
                                                    detailPath,
                                                    context->allowTopologyFallbackMrPaths);

    if (!runtime->externalFlow)
    {
        runtime->state = ExternalMrState::FAILED;
        reason = "external_flow_missing_after_refresh";
        return false;
    }
    const uint32_t installedPathCount =
        runtime->externalFlow->installResult.installedPathCount;
    if (installedPathCount == 0)
    {
        runtime->state = ExternalMrState::FAILED;
        reason = "installed_path_count_zero";
        return false;
    }
    DumpExternalMrInstalledExplicitPaths(*runtime);

    // MGT-DIAG: external MR data should use MyRoutingProtocol::RouteOutput()
    // -> satelliteNetDevice::SearchRoute(). Do not install the temporary
    // TargetMrSourceRoutingProtocol here, otherwise it bypasses SearchRoute.
    ExternalMrSourceRouteInstallSummary sourceRouteSummary =
        InstallExternalMrSourceFlowRoutes(*runtime, *context, 100);

    if (sourceRouteSummary.installedFlowCount == 0)
    {
        runtime->state = ExternalMrState::FAILED;
        reason = "external_source_route_install_failed";
        std::cerr << "[MGT外部MR][ERROR] external source route install failed: no child flow route installed"
                  << " time=" << Simulator::Now().GetSeconds() << "s"
                  << " candidateFlowCount=" << sourceRouteSummary.candidateFlowCount
                  << " failedFlowCount=" << sourceRouteSummary.failedFlowCount
                  << std::endl;
        return false;
    }
    if (sourceRouteSummary.installedFlowCount < installedPathCount)
    {
        std::cerr << "[MGT外部MR][WARN] external source route partially installed"
                  << " time=" << Simulator::Now().GetSeconds() << "s"
                  << " installedPathCount=" << installedPathCount
                  << " installedFlowCount=" << sourceRouteSummary.installedFlowCount
                  << " failedFlowCount=" << sourceRouteSummary.failedFlowCount
                  << std::endl;
    }
    VerifyExternalMrFlowtableAlongInstalledPaths(*runtime, *context);

    InstallFullSatelliteFib(*context->satelliteSwitches,
                            context->satelliteCount,
                            *context->satelliteFlowtables);
    runtime->mrBuildCount++;
    runtime->state = ExternalMrState::BUILDING_MR_RSVP;

    PrintMgtExternalBuildComplete(*runtime, installedPathCount);
    g_mgtExternalLastResvCount[runtime] = 0;
    g_mgtExternalLastPrintedResvPathIds.erase(runtime);
    g_mgtExternalResvCompletionLogged.erase(runtime);
    Simulator::Schedule(MilliSeconds(5), &TriggerExternalMrPathSetAfterAppsReady, runtime);

    std::cout << "[MGT外部MR] PATH/RESV信令已调度 已生成路径数=" << installedPathCount
              << " 有效模式=" << ToString(runtime->externalFlow->effectiveMode)
              << " 路径ID列表=" << JoinExternalPathIds(runtime->externalFlow->installResult.installedPathIds)
              << " 主路径=" << JoinExternalIntPath(primaryPath)
              << " 后续动作=等待源端收到全部RESV后刷新待发送队列"
              << std::endl;
    for (uint32_t pathId : runtime->externalFlow->installResult.installedPathIds)
    {
        const uint32_t dataPlaneFlowId =
            GetMrDataPlaneFlowIdLocal(runtime->externalFlow->flowId, pathId);
        auto pathIt = runtime->externalFlow->pathNodesById.find(pathId);
        if (MgtLogEnabled(MgtLogLevel::NORMAL))
        {
            std::cout << "[MGT外部MR] 路径摘要"
                      << " 路径ID=" << pathId
                      << " 数据面流ID=" << dataPlaneFlowId
                      << " 节点序列="
                      << (pathIt == runtime->externalFlow->pathNodesById.end()
                              ? "缺失"
                              : JoinExternalUintPath(pathIt->second))
                      << std::endl;
        }
    }
    reason = "path_resv_signaling_scheduled";
    return true;
}


bool
HandleExternalIngressEmuPacketCommon(ExternalEmuMrRuntime* runtime,
                                     ExternalMrBuildContext* buildContext,
                                     uint16_t ingressUdpDstPort,
                                     uint32_t ingressMaxFrameBytes,
                                     uint32_t queueMaxPackets,
                                     uint32_t businessId,
                                     uint32_t flowId,
                                     uint32_t sessionId,
                                     uint32_t mrGroupId,
                                     uint16_t controlPort,
                                     uint16_t dataPort,
                                     uint32_t requestedPathCount,
                                     double reservedBandwidthKbps,
                                     double mrStopTime,
                                     Ptr<NetDevice> device,
                                     Ptr<const Packet> packet,
                                     uint16_t protocol,
                                     const std::string& ethSrcText,
                                     const std::string& ethDstText,
                                     bool hasRealEthDst,
                                     const Mac48Address& realEthDst,
                                     NetDevice::PacketType packetType)
{
    (void)device;
    if (!runtime)
    {
        std::cerr << "[MGT外部输入][丢弃] 原因=运行时对象为空" << std::endl;
        return true;
    }

    const uint32_t frameSize = packet ? packet->GetSize() : 0;
    const std::string expectedEthDstText = Mac48ToText(runtime->ingressEmuMac);
    const std::string packetTypeText = PacketTypeToString(packetType);
    const std::string expectedIpDstText = Ipv4ToText(runtime->recommendedTargetGroundIp);
    std::string ipSrcText = "NA";
    std::string ipDstText = "NA";
    std::string udpSrcPortText = "NA";
    std::string udpDstPortText = "NA";
    std::string payloadSizeText = "NA";

    auto logDrop = [&](const std::string& reason) {
        runtime->ingressDropDetailedLogCount++;
        const uint64_t detailedCount = runtime->ingressDropDetailedLogCount;
        if (MgtLogEnabled(MgtLogLevel::DEBUG) && detailedCount <= 50)
        {
            std::cout << "[MGT外部输入][丢弃] 时间=" << Simulator::Now().GetSeconds() << "s"
                      << " 原因=" << reason
                      << " 以太网源MAC=" << ethSrcText
                      << " 以太网目的MAC=" << ethDstText
                      << " 期望目的MAC=" << expectedEthDstText
                      << " 包类型=" << packetTypeText
                      << " IP源地址=" << ipSrcText
                      << " IP目的地址=" << ipDstText
                      << " 期望IP目的地址=" << expectedIpDstText
                      << " UDP源端口=" << udpSrcPortText
                      << " UDP目的端口=" << udpDstPortText
                      << " 期望UDP目的端口=" << ingressUdpDstPort
                      << " 帧长=" << frameSize
                      << " 净荷长度=" << payloadSizeText
                      << " 状态=" << ExternalMrStateToChinese(runtime->state)
                      << std::endl;
            return;
        }
        if (g_mgtDropLogInterval != 0 && detailedCount % g_mgtDropLogInterval == 0)
        {
            std::cout << "[MGT外部输入][丢弃汇总] 时间=" << Simulator::Now().GetSeconds() << "s"
                      << " 原因=" << reason
                      << " 累计丢弃数=" << runtime->ingressDroppedPackets
                      << " 当前类型累计=" << detailedCount
                      << " 汇总间隔=" << g_mgtDropLogInterval
                      << " 包类型=" << packetTypeText
                      << " 状态=" << ExternalMrStateToChinese(runtime->state)
                      << std::endl;
        }
    };

    runtime->ingressRxPackets++;

    if (!packet)
    {
        runtime->ingressDroppedPackets++;
        logDrop("null_packet");
        return true;
    }

    if (MgtLogEnabled(MgtLogLevel::DEBUG) && runtime->ingressRxPackets <= 10)
    {
        std::cout << "[MGT外部输入][原始抓包] 时间=" << Simulator::Now().GetSeconds()
                  << " 协议=0x" << std::hex << std::setw(4) << std::setfill('0')
                  << protocol << std::dec << std::setfill(' ')
                  << " 包长=" << packet->GetSize() << std::endl;
    }

    if (!hasRealEthDst)
    {
        runtime->ingressDroppedPackets++;
        logDrop("ethernet_dst_unavailable");
        return true;
    }
    if (realEthDst != runtime->ingressEmuMac)
    {
        runtime->ingressDroppedPackets++;
        runtime->dropEthernetDstMismatch++;

        const uint64_t mismatchCount = runtime->dropEthernetDstMismatch;
        if (g_mgtDropLogInterval != 0 && mismatchCount % g_mgtDropLogInterval == 0)
        {
            std::cout << "[MGT外部输入][丢弃汇总] 时间=" << Simulator::Now().GetSeconds() << "s"
                      << " 原因=以太网目的MAC不匹配"
                      << " 累计丢弃数=" << runtime->ingressDroppedPackets
                      << " MAC不匹配累计=" << mismatchCount
                      << " 汇总间隔=" << g_mgtDropLogInterval
                      << " 包类型=" << packetTypeText
                      << " 以太网源MAC=" << ethSrcText
                      << " 实际目的MAC=" << ethDstText
                      << " 期望目的MAC=" << expectedEthDstText
                      << " 状态=" << ExternalMrStateToChinese(runtime->state) << std::endl;
        }
        return true;
    }

    if (protocol != Ipv4L3Protocol::PROT_NUMBER && protocol != 0x0800)
    {
        runtime->dropNotIpv4++;
        runtime->ingressDroppedPackets++;
        logDrop("non_ipv4");
        return true;
    }

    Ptr<Packet> parsePacket = packet->Copy();
    Ipv4Header ipHeader;
    const uint32_t removedIpv4Bytes = parsePacket->RemoveHeader(ipHeader);
    if (removedIpv4Bytes == 0)
    {
        runtime->dropNotIpv4++;
        runtime->ingressDroppedPackets++;
        logDrop("ipv4_parse_failed");
        return true;
    }
    ipSrcText = Ipv4ToText(ipHeader.GetSource());
    ipDstText = Ipv4ToText(ipHeader.GetDestination());

    if (ipHeader.GetProtocol() != UdpL4Protocol::PROT_NUMBER)
    {
        runtime->dropNotUdp++;
        runtime->ingressDroppedPackets++;
        payloadSizeText = std::to_string(ipHeader.GetPayloadSize());
        logDrop("non_udp");
        return true;
    }

    const uint32_t ipTotalLength = ipHeader.GetSerializedSize() + ipHeader.GetPayloadSize();
    if (packet->GetSize() < ipTotalLength)
    {
        runtime->dropNotIpv4++;
        runtime->ingressDroppedPackets++;
        logDrop("ipv4_length_exceeds_packet");
        return true;
    }
    if (14 + ipTotalLength > ingressMaxFrameBytes)
    {
        runtime->dropFrameTooLarge++;
        runtime->ingressDroppedPackets++;
        logDrop("frame_too_large");
        return true;
    }

    if (ipHeader.GetDestination() != runtime->recommendedTargetGroundIp)
    {
        runtime->dropTargetIpMismatch++;
        runtime->ingressDroppedPackets++;
        logDrop("target_ip_mismatch");
        return true;
    }

    UdpHeader udpHeader;
    const uint32_t removedUdpBytes = parsePacket->RemoveHeader(udpHeader);
    if (removedUdpBytes == 0)
    {
        runtime->dropNotUdp++;
        runtime->ingressDroppedPackets++;
        payloadSizeText = std::to_string(parsePacket->GetSize());
        logDrop("udp_parse_failed");
        return true;
    }
    udpSrcPortText = std::to_string(udpHeader.GetSourcePort());
    udpDstPortText = std::to_string(udpHeader.GetDestinationPort());
    payloadSizeText = std::to_string(parsePacket->GetSize());

    if (udpHeader.GetDestinationPort() != ingressUdpDstPort)
    {
        runtime->dropUdpDstPortMismatch++;
        runtime->ingressDroppedPackets++;
        logDrop("udp_dst_port_mismatch");
        return true;
    }

    if (runtime->pendingQueue.size() >= queueMaxPackets)
    {
        runtime->dropQueueFull++;
        runtime->ingressDroppedPackets++;
        logDrop("queue_full");
        return true;
    }

    std::vector<uint8_t> ipv4Bytes(ipTotalLength);
    if (!ipv4Bytes.empty())
    {
        packet->CopyData(ipv4Bytes.data(), ipTotalLength);
    }

    const uint32_t udpPayloadBytes = parsePacket->GetSize();
    std::vector<uint8_t> udpPayload(udpPayloadBytes);
    if (!udpPayload.empty())
    {
        parsePacket->CopyData(udpPayload.data(), udpPayloadBytes);
    }

    ExternalRawIpv4Packet item;
    item.globalSeq = runtime->nextGlobalSeq++;
    item.ingressTimeSeconds = Simulator::Now().GetSeconds();
    item.originalSrcIp = ipHeader.GetSource();
    item.originalDstIp = ipHeader.GetDestination();
    item.originalSrcPort = udpHeader.GetSourcePort();
    item.originalDstPort = udpHeader.GetDestinationPort();
    item.originalIpv4PacketBytes = std::move(ipv4Bytes);
    item.originalUdpPayloadBytes = std::move(udpPayload);
    const uint64_t acceptedSeq = item.globalSeq;
    const Ipv4Address acceptedSrcIp = item.originalSrcIp;
    const Ipv4Address acceptedDstIp = item.originalDstIp;
    const uint16_t acceptedSrcPort = item.originalSrcPort;
    const uint16_t acceptedDstPort = item.originalDstPort;
    const ExternalMrState stateBeforeAccept = runtime->state;
    const uint32_t pendingQueueBefore = runtime->pendingQueue.size();
    const uint32_t originalIpv4Bytes = item.originalIpv4PacketBytes.size();
    runtime->pendingQueue.push_back(std::move(item));
    runtime->ingressAcceptedPackets++;

    std::cout << "[MGT外部输入][接收成功] 时间=" << Simulator::Now().GetSeconds() << "s"
              << " 序号=" << acceptedSeq
              << " 以太网源MAC=" << ethSrcText
              << " 以太网目的MAC=" << ethDstText
              << " 期望目的MAC=" << expectedEthDstText
              << " 包类型=" << packetTypeText
              << " IP源地址=" << acceptedSrcIp
              << " IP目的地址=" << acceptedDstIp
              << " UDP源端口=" << acceptedSrcPort
              << " UDP目的端口=" << acceptedDstPort
              << " 帧长=" << frameSize
              << " 原始IPv4字节数=" << originalIpv4Bytes
              << " 净荷字节数=" << udpPayloadBytes
              << " 接收前状态=" << ExternalMrStateToChinese(stateBeforeAccept)
              << " 接收前队列长度=" << pendingQueueBefore << std::endl;

    if (runtime->state == ExternalMrState::IDLE && !runtime->pendingQueue.empty())
    {
        PrintMgtExternalBuildStart(*runtime,
                                   businessId,
                                   flowId,
                                   sessionId,
                                   mrGroupId,
                                   reservedBandwidthKbps,
                                   requestedPathCount);
        std::cout << "[MGT外部输入][触发建链] 时间=" << Simulator::Now().GetSeconds()
                  << "s"
                  << " 序号=" << acceptedSeq
                  << " 触发前状态=" << ExternalMrStateToChinese(runtime->state)
                  << " 队列长度=" << runtime->pendingQueue.size()
                  << " 原因=首个有效外部包" << std::endl;
        const ExternalMrState stateBeforeBuild = runtime->state;
        if (MgtLogEnabled(MgtLogLevel::DEBUG))
        {
            std::cout << "[MGT外部输入][建链调用] 时间=" << Simulator::Now().GetSeconds()
                      << "s"
                      << " 序号=" << acceptedSeq
                      << " 调用前状态=" << ExternalMrStateToChinese(stateBeforeBuild)
                      << " 队列长度=" << runtime->pendingQueue.size() << std::endl;
        }
        std::string buildReason;
        const bool buildOk = TriggerExternalMrRsvpBuild(runtime,
                                                        buildContext,
                                                        businessId,
                                                        flowId,
                                                        sessionId,
                                                        mrGroupId,
                                                        controlPort,
                                                        dataPort,
                                                        requestedPathCount,
                                                        reservedBandwidthKbps,
                                                        mrStopTime,
                                                        buildReason);
        if (MgtLogEnabled(MgtLogLevel::DEBUG))
        {
            std::cout << "[MGT外部输入][建链返回] 时间=" << Simulator::Now().GetSeconds()
                      << "s"
                      << " 序号=" << acceptedSeq
                      << " 结果=" << (buildOk ? "成功" : "失败")
                      << " 返回后状态=" << ExternalMrStateToChinese(runtime->state)
                      << " 队列长度=" << runtime->pendingQueue.size() << std::endl;
        }
        if (!buildOk)
        {
            std::cerr << "[MGT外部MR][ERROR] build failed reason=" << buildReason << std::endl;
        }
    }
    else if (runtime->state == ExternalMrState::BUILDING_MR_RSVP)
    {
        std::cout << "[MGT外部输入][QUEUE] time=" << Simulator::Now().GetSeconds() << "s"
                  << " seq=" << acceptedSeq
                  << " state=BUILDING_MR_RSVP"
                  << " pendingQueueSize=" << runtime->pendingQueue.size() << std::endl;
    }
    else if (runtime->state == ExternalMrState::ACTIVE)
    {
        if (MgtLogEnabled(MgtLogLevel::DEBUG))
        {
            std::cout << "[MGT外部输入][已激活转发] 时间=" << Simulator::Now().GetSeconds()
                      << "s"
                      << " 序号=" << acceptedSeq
                      << " 状态=已激活"
                      << " 队列长度=" << runtime->pendingQueue.size() << std::endl;
        }
        ScheduleExternalPendingFlush(runtime, MilliSeconds(1));
    }
    else if (runtime->state == ExternalMrState::FAILED)
    {
        std::cerr << "[MGT外部输入][丢弃] 时间=" << Simulator::Now().GetSeconds() << "s"
                  << " 原因=外部MR状态失败"
                  << " 序号=" << acceptedSeq
                  << " 状态=失败"
                  << " 队列长度=" << runtime->pendingQueue.size() << std::endl;
    }
    else if (runtime->state == ExternalMrState::TEARING_DOWN)
    {
        std::cerr << "[MGT外部输入][丢弃] 时间=" << Simulator::Now().GetSeconds() << "s"
                  << " 原因=外部MR正在拆链"
                  << " 序号=" << acceptedSeq
                  << " 状态=正在拆链"
                  << " 队列长度=" << runtime->pendingQueue.size() << std::endl;
    }

    return true;
}

bool
HandleExternalIngressEmuPromiscPacket(ExternalEmuMrRuntime* runtime,
                                      ExternalMrBuildContext* buildContext,
                                      uint16_t ingressUdpDstPort,
                                      uint32_t ingressMaxFrameBytes,
                                      uint32_t queueMaxPackets,
                                      uint32_t businessId,
                                      uint32_t flowId,
                                      uint32_t sessionId,
                                      uint32_t mrGroupId,
                                      uint16_t controlPort,
                                      uint16_t dataPort,
                                      uint32_t requestedPathCount,
                                      double reservedBandwidthKbps,
                                      double mrStopTime,
                                      Ptr<NetDevice> device,
                                      Ptr<const Packet> packet,
                                      uint16_t protocol,
                                      const Address& from,
                                      const Address& to,
                                      NetDevice::PacketType packetType)
{
    Mac48Address realEthDst;
    const bool hasRealEthDst = TryGetMac48Address(to, realEthDst);
    return HandleExternalIngressEmuPacketCommon(runtime,
                                                buildContext,
                                                ingressUdpDstPort,
                                                ingressMaxFrameBytes,
                                                queueMaxPackets,
                                                businessId,
                                                flowId,
                                                sessionId,
                                                mrGroupId,
                                                controlPort,
                                                dataPort,
                                                requestedPathCount,
                                                reservedBandwidthKbps,
                                                mrStopTime,
                                                device,
                                                packet,
                                                protocol,
                                                AddressToMac48TextOrNa(from),
                                                hasRealEthDst ? Mac48ToText(realEthDst) : "NA",
                                                hasRealEthDst,
                                                realEthDst,
                                                packetType);
}

void
InstallExternalEmuMrDevices(ExternalEmuMrRuntime* runtime,
                            ExternalMrBuildContext* buildContext,
                            const std::string& ingressDeviceName,
                            const std::string& ingressMacText,
                            const std::string& egressDeviceName,
                            uint16_t ingressUdpDstPort,
                            uint32_t ingressMaxFrameBytes,
                            uint32_t queueMaxPackets,
                            uint32_t businessId,
                            uint32_t flowId,
                            uint32_t sessionId,
                            uint32_t mrGroupId,
                            uint16_t controlPort,
                            uint16_t dataPort,
                            uint32_t requestedPathCount,
                            double reservedBandwidthKbps,
                            double mrStopTime,
                            const std::string& egressSrcIp,
                            const std::string& egressDstIp,
                            uint16_t egressSrcPortOverride,
                            uint16_t egressDstPortOverride,
                            const std::string& egressDstMacText)
{
    std::cout << "[MGT外部EMU] install begin time=" << Simulator::Now().GetSeconds() << "s"
              << std::endl;

    if (!runtime)
    {
        std::cerr << "[MGT外部EMU][ERROR] reason=null_runtime" << std::endl;
        return;
    }
    if (!runtime->sourceSatelliteNode)
    {
        runtime->state = ExternalMrState::FAILED;
        std::cerr << "[MGT外部EMU][ERROR] reason=null_source_satellite_node" << std::endl;
        return;
    }
    Ptr<Node> destinationNode = GetExternalMgtDestinationNode(*runtime);
    if (!destinationNode)
    {
        runtime->state = ExternalMrState::FAILED;
        std::cerr << "[MGT外部EMU][ERROR] reason=null_destination_node"
                  << " destinationType=" << ExternalMgtDestinationTypeToText(runtime->destinationType)
                  << std::endl;
        return;
    }

    Ipv4Address targetIp = runtime->recommendedTargetGroundIp;
    if (targetIp == Ipv4Address::GetAny() || targetIp == Ipv4Address::GetZero())
    {
        if (!GetPreferredDestinationIpv4(destinationNode, targetIp))
        {
            runtime->state = ExternalMrState::FAILED;
            std::cerr << "[MGT外部EMU][ERROR] reason=preferred_destination_ip_unresolved"
                      << " destinationType=" << ExternalMgtDestinationTypeToText(runtime->destinationType)
                      << std::endl;
            return;
        }
        runtime->recommendedTargetGroundIp = targetIp;
    }
    if (!IsValidIpv4Text(egressSrcIp) || !IsValidIpv4Text(egressDstIp))
    {
        runtime->state = ExternalMrState::FAILED;
        std::cerr << "[MGT外部回发][ERROR] reason=invalid_egress_ip"
                  << " egressSrcIp=" << egressSrcIp
                  << " egressDstIp=" << egressDstIp << std::endl;
        return;
    }
    runtime->egressSrcIp = Ipv4Address(egressSrcIp.c_str());
    runtime->egressDstIp = Ipv4Address(egressDstIp.c_str());
    runtime->egressSrcPortOverride = egressSrcPortOverride;
    runtime->egressDstPortOverride = egressDstPortOverride;

    EmuFdNetDeviceHelper ingressEmu;
    ingressEmu.SetDeviceName(ingressDeviceName);
    NetDeviceContainer ingressDevices = ingressEmu.Install(runtime->sourceSatelliteNode);
    if (ingressDevices.GetN() == 0 || !ingressDevices.Get(0))
    {
        runtime->state = ExternalMrState::FAILED;
        std::cerr << "[MGT外部EMU][ERROR] reason=ingress_install_failed" << std::endl;
        return;
    }
    runtime->ingressEmuDev = ingressDevices.Get(0);
    runtime->ingressEmuDev->SetAddress(Mac48Address(ingressMacText.c_str()));
    runtime->ingressEmuMac = Mac48Address::ConvertFrom(runtime->ingressEmuDev->GetAddress());
    runtime->ingressEmuDev->SetPromiscReceiveCallback(
        MakeBoundCallback(&HandleExternalIngressEmuPromiscPacket,
                          runtime,
                          buildContext,
                          ingressUdpDstPort,
                          ingressMaxFrameBytes,
                          queueMaxPackets,
                          businessId,
                          flowId,
                          sessionId,
                          mrGroupId,
                          controlPort,
                          dataPort,
                          requestedPathCount,
                          reservedBandwidthKbps,
                          mrStopTime));

    EmuFdNetDeviceHelper egressEmu;
    egressEmu.SetDeviceName(egressDeviceName);
    NetDeviceContainer egressDevices = egressEmu.Install(destinationNode);
    if (egressDevices.GetN() == 0 || !egressDevices.Get(0))
    {
        runtime->state = ExternalMrState::FAILED;
        std::cerr << "[MGT外部EMU][ERROR] reason=egress_install_failed" << std::endl;
        return;
    }
    runtime->egressEmuDev = egressDevices.Get(0);
    runtime->egressEmuMac = Mac48Address::ConvertFrom(runtime->egressEmuDev->GetAddress());

    runtime->egressDstMac = Mac48Address(egressDstMacText.c_str());
    runtime->state = ExternalMrState::IDLE;

    PrintMgtExternalPacketReady(*runtime,
                                ingressDeviceName,
                                ingressUdpDstPort,
                                ingressMaxFrameBytes);

    std::cout << "[MGT外部EMU] 安装完成 时间=" << Simulator::Now().GetSeconds() << "s"
              << " 入口节点=" << runtime->sourceSatelliteNode->GetId()
              << " 入口网卡=" << ingressDeviceName
              << " 入口MAC=" << runtime->ingressEmuMac
              << " 固定入口MAC=" << ingressMacText
              << " 目的类型=" << GetExternalMgtDestinationLabel(*runtime)
              << " 出口节点=" << destinationNode->GetId()
              << " 出口网卡=" << egressDeviceName
              << " 出口MAC=" << runtime->egressEmuMac
              << " 状态=" << ExternalMrStateToChinese(runtime->state)
              << std::endl;
    std::cout << "[MGT外部EMU] 外部发包建议 以太网目的MAC="
              << runtime->ingressEmuMac
              << " IP目的地址=" << runtime->recommendedTargetGroundIp
              << " UDP目的端口=" << ingressUdpDstPort
              << " 最大入口帧长=" << ingressMaxFrameBytes << "B" << std::endl;
    std::cout << "[MGT外部回发] 回发配置 源IP=" << egressSrcIp
              << " 目的IP=" << egressDstIp
              << " 目的MAC=" << runtime->egressDstMac
              << " 源端口覆盖=" << egressSrcPortOverride
              << " 目的端口覆盖=" << egressDstPortOverride << std::endl;
}

bool
IsExternalMgtInstallReady(const ExternalEmuMrRuntime& runtime,
                          const ExternalMrBuildContext& context,
                          std::string& reason)
{
    if (!runtime.sourceSatelliteNode)
    {
        reason = "source_node_missing";
        return false;
    }
    if (!GetExternalMgtDestinationNode(runtime))
    {
        reason = "destination_node_missing";
        return false;
    }
    if (runtime.recommendedTargetGroundIp == Ipv4Address::GetAny() ||
        runtime.recommendedTargetGroundIp == Ipv4Address::GetZero())
    {
        reason = "recommended_target_ip_missing";
        return false;
    }
    if (!context.allNodes)
    {
        reason = "all_nodes_not_ready";
        return false;
    }
    if (!context.satellites)
    {
        reason = "satellites_not_ready";
        return false;
    }
    if (runtime.destinationType == ExternalMgtDestinationType::GATEWAY && !context.gateways)
    {
        reason = "gateways_not_ready";
        return false;
    }
    if (runtime.destinationType == ExternalMgtDestinationType::USER && !context.users)
    {
        reason = "users_not_ready";
        return false;
    }
    if (!context.qosState)
    {
        reason = "qos_state_not_ready";
        return false;
    }
    if (!context.satelliteFlowtables)
    {
        reason = "satellite_flowtables_not_ready";
        return false;
    }
    if (!context.satelliteSwitches)
    {
        reason = "satellite_switches_not_ready";
        return false;
    }
    if (context.satelliteCount == 0)
    {
        reason = "satellite_count_zero";
        return false;
    }
    if (!context.bridgeTable)
    {
        reason = "bridge_table_not_ready";
        return false;
    }
    if (!context.externalOspfBusinessPaths)
    {
        reason = "external_ospf_business_paths_not_ready";
        return false;
    }

    reason = "ready";
    return true;
}

void
TryInstallExternalMgtSystem(ExternalEmuMrRuntime* runtime,
                            ExternalMrBuildContext* buildContext,
                            const std::string& ingressDeviceName,
                            const std::string& ingressMacText,
                            const std::string& egressDeviceName,
                            uint16_t ingressUdpDstPort,
                            uint32_t ingressMaxFrameBytes,
                            uint32_t queueMaxPackets,
                            uint32_t businessId,
                            uint32_t flowId,
                            uint32_t sessionId,
                            uint32_t mrGroupId,
                            uint16_t controlPort,
                            uint16_t dataPort,
                            uint32_t requestedPathCount,
                            double reservedBandwidthKbps,
                            double mrStopTime,
                            const std::string& egressSrcIp,
                            const std::string& egressDstIp,
                            uint16_t egressSrcPortOverride,
                            uint16_t egressDstPortOverride,
                            const std::string& egressDstMacText)
{
    if (!runtime || !buildContext)
    {
        std::cerr << "[MGT外部系统][ERROR] install attempt failed reason=runtime_or_context_null"
                  << std::endl;
        return;
    }

    const double now = Simulator::Now().GetSeconds();
    std::cout << "[MGT外部系统] 尝试安装 时间=" << now
              << "s 当前状态=" << ExternalMrStateToChinese(runtime->state) << std::endl;

    if (runtime->state == ExternalMrState::IDLE || runtime->state == ExternalMrState::ACTIVE)
    {
        std::cout << "[MGT外部系统] 已安装，跳过重复安装 时间=" << now
                  << "s 当前状态=" << ExternalMrStateToChinese(runtime->state) << std::endl;
        return;
    }
    if (runtime->state == ExternalMrState::FAILED)
    {
        std::cerr << "[MGT外部系统][ERROR] install skipped reason=runtime_failed" << std::endl;
        return;
    }

    std::string readyReason;
    if (!IsExternalMgtInstallReady(*runtime, *buildContext, readyReason))
    {
        constexpr double retryAfterSeconds = 0.5;
        std::cout << "[MGT外部系统][等待] 时间=" << now
                  << "s 原因=" << readyReason
                  << " 重试间隔=" << retryAfterSeconds << "s" << std::endl;
        Simulator::Schedule(Seconds(retryAfterSeconds),
                            [runtime,
                             buildContext,
                             ingressDeviceName,
                             ingressMacText,
                             egressDeviceName,
                             ingressUdpDstPort,
                             ingressMaxFrameBytes,
                             queueMaxPackets,
                             businessId,
                             flowId,
                             sessionId,
                             mrGroupId,
                             controlPort,
                             dataPort,
                             requestedPathCount,
                             reservedBandwidthKbps,
                             mrStopTime,
                             egressSrcIp,
                             egressDstIp,
                             egressSrcPortOverride,
                             egressDstPortOverride,
                             egressDstMacText]() {
                                TryInstallExternalMgtSystem(runtime,
                                                            buildContext,
                                                            ingressDeviceName,
                                                            ingressMacText,
                                                            egressDeviceName,
                                                            ingressUdpDstPort,
                                                            ingressMaxFrameBytes,
                                                            queueMaxPackets,
                                                            businessId,
                                                            flowId,
                                                            sessionId,
                                                            mrGroupId,
                                                            controlPort,
                                                            dataPort,
                                                            requestedPathCount,
                                                            reservedBandwidthKbps,
                                                            mrStopTime,
                                                            egressSrcIp,
                                                            egressDstIp,
                                                            egressSrcPortOverride,
                                                            egressDstPortOverride,
                                                            egressDstMacText);
                            });
        return;
    }

    std::cout << "[MGT外部系统] readiness ready time=" << now
              << "s reason=" << readyReason << std::endl;

    std::string installReason;
    if (!CreateExternalHighPriorityFlow(*runtime,
                                        businessId,
                                        flowId,
                                        sessionId,
                                        mrGroupId,
                                        controlPort,
                                        dataPort,
                                        requestedPathCount,
                                        reservedBandwidthKbps,
                                        now,
                                        mrStopTime,
                                        installReason))
    {
        runtime->state = ExternalMrState::FAILED;
        std::cerr << "[MGT外部系统][ERROR] create external flow failed reason="
                  << installReason << std::endl;
        return;
    }

    const double appStartSeconds = Simulator::Now().GetSeconds() + 0.001;
    if (!InstallExternalMrRsvpApplications(*runtime,
                                           *buildContext,
                                           appStartSeconds,
                                           mrStopTime,
                                           installReason))
    {
        runtime->state = ExternalMrState::FAILED;
        std::cerr << "[MGT外部系统][ERROR] install external apps failed reason="
                  << installReason << std::endl;
        return;
    }

    InstallExternalEmuMrDevices(runtime,
                                buildContext,
                                ingressDeviceName,
                                ingressMacText,
                                egressDeviceName,
                                ingressUdpDstPort,
                                ingressMaxFrameBytes,
                                queueMaxPackets,
                                businessId,
                                flowId,
                                sessionId,
                                mrGroupId,
                                controlPort,
                                dataPort,
                                requestedPathCount,
                                reservedBandwidthKbps,
                                mrStopTime,
                                egressSrcIp,
                                egressDstIp,
                                egressSrcPortOverride,
                                egressDstPortOverride,
                                egressDstMacText);
    if (runtime->state == ExternalMrState::FAILED)
    {
        std::cerr << "[MGT外部系统][ERROR] install external EMU failed" << std::endl;
        return;
    }

    runtime->state = ExternalMrState::IDLE;
    std::cout << "[MGT外部系统] 安装完成 时间=" << Simulator::Now().GetSeconds()
              << "s 当前状态=" << ExternalMrStateToChinese(runtime->state) << std::endl;
}

void
ApplyHighPriorityEffectiveModeFromInstalledPathCount(HighPriorityRsvpFlowContext& flow)
{
    flow.effectiveMode =
        GetHighPriorityEffectiveModeForInstalledPathCount(flow.installResult.installedPathCount);
    flow.installResult.reason = GetHighPriorityEffectiveModeReason(flow.effectiveMode);
    flow.installResult.success = flow.effectiveMode != HighPriorityEffectiveMode::FAILED;

    if (IsStrictThreePathRequested(flow.installResult.requestedPathCount) &&
        !IsStrictThreePathSatisfied(flow.installResult.requestedPathCount,
                                    flow.installResult.installedPathCount))
    {
        flow.installResult.reason +=
            "；严格3路MR-RSVP未满足，结果不得计入3路保护实验";
    }
}

HighPriorityMrPathSource
MapProviderPathSourceToHighPrioritySource(OspfRsvpPathSource providerSource)
{
    switch (providerSource)
    {
    case OspfRsvpPathSource::OSPF_PRIMARY_ROUTE:
    case OspfRsvpPathSource::OSPF_ALTERNATE_ROUTE:
        return HighPriorityMrPathSource::OSPF_RSVP_PROVIDER;
    case OspfRsvpPathSource::TOPOLOGY_FALLBACK:
        return HighPriorityMrPathSource::PROVIDER_TOPOLOGY_FALLBACK;
    case OspfRsvpPathSource::UNKNOWN:
        return HighPriorityMrPathSource::UNKNOWN;
    }
    return HighPriorityMrPathSource::UNKNOWN;
}

bool
IsStrictOspfAcceptablePathSource(HighPriorityMrPathSource source,
                                 const std::string& providerInternalSource,
                                 bool allowTopologyFallbackMrPaths)
{
    if (source == HighPriorityMrPathSource::OSPF_CANDIDATE_PATH)
    {
        return true;
    }
    if (source == HighPriorityMrPathSource::OSPF_RSVP_PROVIDER)
    {
        return providerInternalSource == ToString(OspfRsvpPathSource::OSPF_PRIMARY_ROUTE) ||
               providerInternalSource == ToString(OspfRsvpPathSource::OSPF_ALTERNATE_ROUTE);
    }
    if (allowTopologyFallbackMrPaths &&
        (source == HighPriorityMrPathSource::PROVIDER_TOPOLOGY_FALLBACK ||
         source == HighPriorityMrPathSource::ISL_BFS_FALLBACK))
    {
        return true;
    }
    return false;
}

std::string
GetHighPriorityPathRejectReason(HighPriorityMrPathSource source,
                                const std::string& providerInternalSource)
{
    if (source == HighPriorityMrPathSource::PROVIDER_TOPOLOGY_FALLBACK ||
        source == HighPriorityMrPathSource::ISL_BFS_FALLBACK ||
        providerInternalSource == ToString(OspfRsvpPathSource::TOPOLOGY_FALLBACK))
    {
        return "non_ospf_topology_fallback";
    }
    return "non_strict_ospf_path_source";
}


Ptr<Node>
FindNodeByIdLocal(const NodeContainer& nodes, uint32_t nodeId)
{
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<Node> node = nodes.Get(i);
        if (node && node->GetId() == nodeId)
        {
            return node;
        }
    }
    return nullptr;
}


std::vector<uint32_t>
ConvertIntPathToUintPath(const std::vector<int>& path)
{
    std::vector<uint32_t> out;
    out.reserve(path.size());
    for (int nodeId : path)
    {
        if (nodeId < 0)
        {
            return {};
        }
        out.push_back(static_cast<uint32_t>(nodeId));
    }
    return out;
}

bool
InstallExplicitHighPriorityMrDataPlanePath(HighPriorityRsvpFlowContext& flow,
                                            uint32_t pathId,
                                            const std::vector<uint32_t>& pathNodes,
                                            NodeContainer& allNodes,
                                            Ptr<RsvpQosState> qosState,
                                            std::vector<std::vector<std::string>>& satelliteFlowtables,
                                            Ipv4Address& firstNextHop,
                                            std::ofstream* detailOut)
{
    firstNextHop = Ipv4Address::GetAny();
    if (pathId == 0 || pathNodes.size() < 2)
    {
        if (detailOut && detailOut->is_open())
        {
            *detailOut << "pathId=" << pathId << " skipped reason=invalid_path\n";
        }
        return false;
    }

    const uint32_t childSessionId = GetMrChildSessionIdLocal(flow.sessionId, pathId);
    const uint32_t dataPlaneFlowId = GetMrDataPlaneFlowIdLocal(flow.flowId, pathId);
    bool installedAnyHop = false;

    for (size_t i = 0; i + 1 < pathNodes.size(); ++i)
    {
        const uint32_t currentNodeId = pathNodes[i];
        const uint32_t nextNodeId = pathNodes[i + 1];
        Ptr<Node> currentNode = FindNodeByIdLocal(allNodes, currentNodeId);
        Ptr<Node> nextNode = FindNodeByIdLocal(allNodes, nextNodeId);

        Ipv4Address nextHopAddress;
        if (!ResolveNextHopAddressOnLinkLocal(currentNode, nextNode, nextHopAddress))
        {
            std::cerr << "[MGT外部MR][FLOWTABLE-INSTALL][ERROR]"
                      << " time=" << Simulator::Now().GetSeconds() << "s"
                      << " pathId=" << pathId
                      << " dataPlaneFlowId=" << dataPlaneFlowId
                      << " nodeId=" << currentNodeId
                      << " nextNodeId=" << nextNodeId
                      << " reason=next_hop_address_unresolved" << std::endl;
            if (detailOut && detailOut->is_open())
            {
                *detailOut << "pathId=" << pathId
                           << " hop=" << currentNodeId << "->" << nextNodeId
                           << " skipped reason=next_hop_address_unresolved\n";
            }
            return false;
        }

        // Resolve the outgoing physical NetDevice by matching nextNodeId through physical topology.
        // Important:
        //   - flowtableOutPort is satelliteNetDevice internal port index, used only by SetFlowTable entries.
        //   - qosOutInterface is IPv4 interface index, used only by RsvpQosState/RsvpSessionQueueDisc.
        // The two index spaces are not guaranteed to be the same.
        uint32_t flowtableOutPort = RsvpApp::RSVP_INVALID_INTERFACE;
        uint32_t qosOutInterface = RsvpApp::RSVP_INVALID_INTERFACE;
        Ptr<NetDevice> matchedDev;

        auto findPeerDev = [&](bool p2pOnly) -> bool {
            for (uint32_t devIdx = 0; devIdx < currentNode->GetNDevices(); ++devIdx)
            {
                Ptr<NetDevice> dev = currentNode->GetDevice(devIdx);
                if (!dev) continue;
                Ptr<Channel> ch = dev->GetChannel();
                if (!ch) continue;
                bool isP2P = DynamicCast<PointToPointChannel>(ch) != nullptr;
                if (p2pOnly && !isP2P) continue;
                if (!p2pOnly && isP2P) continue;
                for (uint32_t p = 0; p < ch->GetNDevices(); ++p)
                {
                    Ptr<NetDevice> peerDev = ch->GetDevice(p);
                    if (!peerDev || peerDev == dev) continue;
                    Ptr<Node> peerNode = peerDev->GetNode();
                    if (peerNode && peerNode->GetId() == nextNodeId)
                    {
                        matchedDev = dev;
                        return true;
                    }
                }
            }
            return false;
        };

        if (findPeerDev(true) || findPeerDev(false))
        {
            Ptr<Ipv4> ipv4 = currentNode ? currentNode->GetObject<Ipv4>() : nullptr;
            const int32_t qosIfSigned = ipv4 ? ipv4->GetInterfaceForDevice(matchedDev) : -1;
            if (qosIfSigned >= 0)
            {
                qosOutInterface = static_cast<uint32_t>(qosIfSigned);
            }

            for (uint32_t devIdx2 = 0; devIdx2 < currentNode->GetNDevices(); ++devIdx2)
            {
                Ptr<satelliteNetDevice> satDev =
                    DynamicCast<satelliteNetDevice>(currentNode->GetDevice(devIdx2));
                if (satDev)
                {
                    const int32_t portSigned = satDev->LookupPortIndexForNetDevice(matchedDev);
                    if (portSigned >= 0)
                    {
                        flowtableOutPort = static_cast<uint32_t>(portSigned);
                    }
                    break;
                }
            }
        }

        if (qosOutInterface == RsvpApp::RSVP_INVALID_INTERFACE)
        {
            qosOutInterface = FindOutgoingInterfaceForNextHopLocal(currentNode, nextHopAddress);
        }

        if (!currentNode || qosOutInterface == RsvpApp::RSVP_INVALID_INTERFACE)
        {
            std::cerr << "[MGT外部MR][FLOWTABLE-INSTALL][ERROR]"
                      << " time=" << Simulator::Now().GetSeconds() << "s"
                      << " pathId=" << pathId
                      << " dataPlaneFlowId=" << dataPlaneFlowId
                      << " nodeId=" << currentNodeId
                      << " nextNodeId=" << nextNodeId
                      << " reason=qos_out_interface_unresolved"
                      << " nextHop=" << nextHopAddress << std::endl;
            if (detailOut && detailOut->is_open())
            {
                *detailOut << "pathId=" << pathId
                           << " hop=" << currentNodeId << "->" << nextNodeId
                           << " skipped reason=qos_out_interface_unresolved nextHop="
                           << nextHopAddress << "\n";
            }
            return false;
        }

        if (flowtableOutPort == RsvpApp::RSVP_INVALID_INTERFACE)
        {
            std::cerr << "[MGT外部MR][FLOWTABLE-INSTALL][ERROR]"
                      << " time=" << Simulator::Now().GetSeconds() << "s"
                      << " pathId=" << pathId
                      << " dataPlaneFlowId=" << dataPlaneFlowId
                      << " nodeId=" << currentNodeId
                      << " nextNodeId=" << nextNodeId
                      << " reason=outport_not_found"
                      << " nextHop=" << nextHopAddress << std::endl;
            if (detailOut && detailOut->is_open())
            {
                *detailOut << "pathId=" << pathId
                           << " hop=" << currentNodeId << "->" << nextNodeId
                           << " skipped reason=flowtable_out_port_unresolved nextHop="
                           << nextHopAddress << "\n";
            }
            return false;
        }

        if (i == 0)
        {
            firstNextHop = nextHopAddress;
        }

        if (qosState)
        {
            qosState->AddOrUpdateReservation(currentNode->GetId(),
                                             qosOutInterface,
                                             childSessionId,
                                             DataRate(static_cast<uint64_t>(flow.reservedBandwidthKbps) * 1000ull),
                                             flow.srcAddress,
                                             flow.dstAddress,
                                             flow.mrGroupId,
                                             pathId);
        }

        // Flow-table entries only exist on satellite switch devices in this scenario.
        // Use a path-specific FlowIdTag (flowId*100+pathId) so replicas can be steered
        // independently even though they share the same final destination IP.
        if (currentNodeId < satelliteFlowtables.size())
        {
            std::ostringstream entry;
            entry << flow.dstAddress << "," << nextHopAddress << ",20,forward,"
                  << static_cast<int>(flowtableOutPort) << "," << nextNodeId << ","
                  << dataPlaneFlowId;
            satelliteFlowtables[currentNodeId].push_back(entry.str());
            std::cout << "[MGT外部MR][FLOWTABLE-INSTALL]"
                      << " time=" << Simulator::Now().GetSeconds() << "s"
                      << " pathId=" << pathId
                      << " dataPlaneFlowId=" << dataPlaneFlowId
                      << " nodeId=" << currentNodeId
                      << " nextNodeId=" << nextNodeId
                      << " outport=" << flowtableOutPort
                      << " hopIndex=" << i
                      << " hopTotal=" << (pathNodes.size() - 1)
                      << " installResult=true" << std::endl;
        }
        else
        {
            std::cerr << "[MGT外部MR][FLOWTABLE-INSTALL][WARN]"
                      << " time=" << Simulator::Now().GetSeconds() << "s"
                      << " pathId=" << pathId
                      << " dataPlaneFlowId=" << dataPlaneFlowId
                      << " nodeId=" << currentNodeId
                      << " nextNodeId=" << nextNodeId
                      << " outport=" << flowtableOutPort
                      << " hopIndex=" << i
                      << " hopTotal=" << (pathNodes.size() - 1)
                      << " installResult=false"
                      << " reason=node_is_not_satellite_or_flowtable_vector_missing" << std::endl;
        }

        MrForwardingHopInstall hop;
        hop.pathId = pathId;
        hop.childSessionId = childSessionId;
        hop.nodeId = currentNodeId;
        hop.nextHopAddress = nextHopAddress;
        flow.installResult.installedHops.push_back(hop);
        flow.qosNodeIds.insert(currentNodeId);
        installedAnyHop = true;

        if (detailOut && detailOut->is_open())
        {
            *detailOut << "pathId=" << pathId
                       << " dataPlaneFlowId=" << dataPlaneFlowId
                       << " childSessionId=" << childSessionId
                       << " hop=" << currentNodeId << "->" << nextNodeId
                       << " qosOutInterface=" << qosOutInterface
                       << " flowtableOutPort=" << flowtableOutPort
                       << " nextHop=" << nextHopAddress
                       << " flowtableInstalled=" << (currentNodeId < satelliteFlowtables.size() ? "true" : "false")
                       << "\n";
        }
    }

    return installedAnyHop;
}

namespace
{

// Build ISL-only adjacency graph (P2P links between satellites) for alternate path computation.
// Returns adjacency map: satelliteNodeId -> set of neighbor satellite IDs via ISL.
std::unordered_map<uint32_t, std::set<uint32_t>>
BuildIslOnlyAdjacency(const NodeContainer& allNodes)
{
    std::unordered_map<uint32_t, std::set<uint32_t>> adj;
    for (uint32_t i = 0; i < allNodes.GetN(); ++i)
    {
        Ptr<Node> node = allNodes.Get(i);
        if (!node) continue;
        const uint32_t nid = node->GetId();
        for (uint32_t d = 0; d < node->GetNDevices(); ++d)
        {
            Ptr<NetDevice> dev = node->GetDevice(d);
            if (!dev) continue;
            Ptr<Channel> ch = dev->GetChannel();
            if (!ch) continue;
            // Only include PointToPoint channels (ISL links)
            if (!DynamicCast<PointToPointChannel>(ch)) continue;
            for (uint32_t p = 0; p < ch->GetNDevices(); ++p)
            {
                Ptr<NetDevice> peerDev = ch->GetDevice(p);
                if (!peerDev || peerDev == dev) continue;
                Ptr<Node> peerNode = peerDev->GetNode();
                if (!peerNode) continue;
                adj[nid].insert(peerNode->GetId());
            }
        }
    }
    return adj;
}

// Identify egress satellites that can reach a ground destination via GSL.
// A satellite is an egress if it has a non-P2P channel (GSL) that also connects to the ground node.
std::set<uint32_t>
FindEgressSatellitesForGroundNode(const NodeContainer& allNodes, uint32_t groundNodeId)
{
    std::set<uint32_t> egress;
    Ptr<Node> gndNode = FindNodeByIdLocal(allNodes, groundNodeId);
    if (!gndNode) return egress;

    // Collect GSL channels that the ground node is on
    std::set<Ptr<Channel>> gndGslChannels;
    for (uint32_t d = 0; d < gndNode->GetNDevices(); ++d)
    {
        Ptr<NetDevice> dev = gndNode->GetDevice(d);
        if (!dev) continue;
        Ptr<Channel> ch = dev->GetChannel();
        if (!ch || DynamicCast<PointToPointChannel>(ch)) continue;
        gndGslChannels.insert(ch);
    }

    if (gndGslChannels.empty()) return egress;

    // Find satellites that share any of these GSL channels
    for (uint32_t i = 0; i < allNodes.GetN(); ++i)
    {
        Ptr<Node> node = allNodes.Get(i);
        if (!node || node->GetId() == groundNodeId) continue;
        for (uint32_t d = 0; d < node->GetNDevices(); ++d)
        {
            Ptr<NetDevice> dev = node->GetDevice(d);
            if (!dev) continue;
            Ptr<Channel> ch = dev->GetChannel();
            if (!ch) continue;
            if (gndGslChannels.count(ch))
            {
                egress.insert(node->GetId());
                break;
            }
        }
    }
    return egress;
}

// BFS shortest path on ISL-only graph, avoiding blocked edges.
std::vector<uint32_t>
FindShortestIslPath(const std::unordered_map<uint32_t, std::set<uint32_t>>& adj,
                    uint32_t src, uint32_t dst,
                    const std::set<std::pair<uint32_t, uint32_t>>& blockedEdges)
{
    std::unordered_map<uint32_t, uint32_t> prev;
    std::set<uint32_t> visited;
    std::queue<uint32_t> q;
    q.push(src);
    visited.insert(src);

    while (!q.empty())
    {
        uint32_t cur = q.front(); q.pop();
        if (cur == dst) break;
        auto it = adj.find(cur);
        if (it == adj.end()) continue;
        for (uint32_t nb : it->second)
        {
            if (visited.count(nb)) continue;
            if (blockedEdges.count({cur, nb}) || blockedEdges.count({nb, cur})) continue;
            visited.insert(nb);
            prev[nb] = cur;
            q.push(nb);
        }
    }

    if (!prev.count(dst) && src != dst) return {};

    std::vector<uint32_t> path;
    for (uint32_t cur = dst; ; cur = prev.at(cur))
    {
        path.push_back(cur);
        if (cur == src) break;
    }
    std::reverse(path.begin(), path.end());
    return path;
}

// Extract edge set from a path node sequence
std::set<std::pair<uint32_t, uint32_t>>
PathEdgesFromNodes(const std::vector<uint32_t>& nodes)
{
    std::set<std::pair<uint32_t, uint32_t>> edges;
    for (size_t i = 0; i + 1 < nodes.size(); ++i)
    {
        edges.insert({nodes[i], nodes[i + 1]});
    }
    return edges;
}

bool
IsPathIdenticalToExistingPath(const std::map<uint32_t, std::vector<uint32_t>>& existingPaths,
                              const std::vector<uint32_t>& candidate,
                              uint32_t* identicalPathId)
{
    for (const auto& [pathId, nodes] : existingPaths)
    {
        if (nodes == candidate)
        {
            if (identicalPathId)
            {
                *identicalPathId = pathId;
            }
            return true;
        }
    }
    return false;
}

// Filter edge set to keep only edges that exist in the ISL adjacency graph.
// GSL edges (satellite-ground) are excluded because they don't appear in the ISL graph.
std::set<std::pair<uint32_t, uint32_t>>
FilterIslEdges(const std::set<std::pair<uint32_t, uint32_t>>& edges,
               const std::unordered_map<uint32_t, std::set<uint32_t>>& islAdj)
{
    std::set<std::pair<uint32_t, uint32_t>> result;
    for (const auto& e : edges)
    {
        uint32_t a = e.first, b = e.second;
        auto it = islAdj.find(a);
        if (it != islAdj.end() && it->second.count(b))
        {
            result.insert(e);
        }
    }
    return result;
}

// Build deterministic restore order for gradual edge relaxation.
// Sorts blocked edges by (max, min) descending so the restore sequence
// is stable across simulation runs.
std::vector<std::pair<uint32_t, uint32_t>>
BuildDeterministicRestoreOrder(const std::set<std::pair<uint32_t, uint32_t>>& blockedEdges)
{
    std::vector<std::pair<uint32_t, uint32_t>> order(blockedEdges.begin(), blockedEdges.end());
    std::sort(order.begin(), order.end(),
              [](const std::pair<uint32_t, uint32_t>& lhs,
                 const std::pair<uint32_t, uint32_t>& rhs) {
                  uint32_t lmax = std::max(lhs.first, lhs.second);
                  uint32_t lmin = std::min(lhs.first, lhs.second);
                  uint32_t rmax = std::max(rhs.first, rhs.second);
                  uint32_t rmin = std::min(rhs.first, rhs.second);
                  if (lmax != rmax) return lmax > rmax;
                  return lmin > rmin;
              });
    return order;
}

// Compute an MR alternate path using ISL-only graph with gradual edge relaxation.
// Algorithm:
//   1. Block all ISL edges from the primary path (and previously computed alternate paths).
//   2. Try SPF (BFS) from source satellite to every egress satellite.
//      Collect all valid ISL paths (at least 1 ISL hop).
//   3. If any found, pick the best (most ISL hops for maximum disjointness, smallest egress
//      sat ID as tiebreaker), append the GSL hop, and return.
//   4. If no path found, unblock one edge at a time in deterministic restore order,
//      re-run SPF after each unblock, until a valid path is found.
//   5. If all relaxation attempts fail, return empty (fallback to regular RSVP).
// Returns node sequence from src satellite to dst (ground node) via ISL + GSL.
std::vector<uint32_t>
ComputeMrAlternatePathIsl(const NodeContainer& allNodes,
                          uint32_t srcNodeId,
                          uint32_t dstNodeId,
                          const std::vector<uint32_t>& path1Nodes,
                          const std::set<std::pair<uint32_t, uint32_t>>& existingBlockedEdges,
                          const std::set<uint32_t>& usedEgressSatIds,
                          const std::string& pathLabel)
{
    auto islAdj = BuildIslOnlyAdjacency(allNodes);
    auto egressSats = FindEgressSatellitesForGroundNode(allNodes, dstNodeId);

    if (egressSats.empty())
    {
        std::cout << "[MR备用ISL路径] " << pathLabel << " 没有找到可到达目的节点的出站卫星，dst=" << dstNodeId << "\n";
        return {};
    }

    // Build the blocked ISL edge set: existing blocked edges (filtered to ISL) + primary path ISL edges.
    auto blocked = FilterIslEdges(existingBlockedEdges, islAdj);
    auto path1Edges = PathEdgesFromNodes(path1Nodes);
    auto path1IslEdges = FilterIslEdges(path1Edges, islAdj);
    for (auto& e : path1IslEdges) blocked.insert(e);

    // Collect all valid ISL paths to egress satellites under current blocked edges.
    auto collectCandidates = [&](const std::set<std::pair<uint32_t, uint32_t>>& blockedEdges)
        -> std::vector<std::pair<std::vector<uint32_t>, uint32_t>> {
        std::vector<std::pair<std::vector<uint32_t>, uint32_t>> candidates;
        for (uint32_t es : egressSats)
        {
            auto islPath = FindShortestIslPath(islAdj, srcNodeId, es, blockedEdges);
            if (islPath.size() >= 2) // at least 1 ISL hop (src -> ... -> egress)
            {
                candidates.push_back({islPath, es});
            }
        }
        // Pick best: unused egress first, then most ISL hops, then smallest egress sat ID.
        std::sort(candidates.begin(), candidates.end(),
                  [&usedEgressSatIds](const auto& lhs, const auto& rhs) {
                      bool lhsUnused = !usedEgressSatIds.count(lhs.second);
                      bool rhsUnused = !usedEgressSatIds.count(rhs.second);
                      if (lhsUnused != rhsUnused)
                          return lhsUnused; // unused egress satellite preferred
                      if (lhs.first.size() != rhs.first.size())
                          return lhs.first.size() > rhs.first.size(); // more ISL hops preferred
                      return lhs.second < rhs.second; // smaller egress ID as tiebreaker
                  });
        return candidates;
    };

    // Phase 1: try with all edges blocked.
    auto candidates = collectCandidates(blocked);
    if (!candidates.empty())
    {
        auto bestPath = candidates[0].first;
        uint32_t bestEs = candidates[0].second;
        bool usedEgress = usedEgressSatIds.count(bestEs) > 0;
        uint32_t islHops = static_cast<uint32_t>(bestPath.size() - 1);
        bestPath.push_back(dstNodeId); // append GSL hop
        std::cout << "[MR备用ISL路径] " << pathLabel
                  << " 已找到（完全边不相交）：egressSat=" << bestEs
                  << " islHops=" << islHops
                  << " usedEgress=" << (usedEgress ? "true" : "false")
                  << " relaxedEdges=0"
                  << " path=";
        for (size_t i = 0; i < bestPath.size(); ++i)
        {
            if (i) std::cout << "->";
            std::cout << bestPath[i];
        }
        std::cout << "\n";
        return bestPath;
    }

    // Phase 2: gradual edge relaxation.
    auto restoreOrder = BuildDeterministicRestoreOrder(blocked);
    for (size_t relaxIdx = 0; relaxIdx < restoreOrder.size(); ++relaxIdx)
    {
        blocked.erase(restoreOrder[relaxIdx]);
        candidates = collectCandidates(blocked);
        if (!candidates.empty())
        {
            auto bestPath = candidates[0].first;
            uint32_t bestEs = candidates[0].second;
            bool usedEgress = usedEgressSatIds.count(bestEs) > 0;
            uint32_t islHops = static_cast<uint32_t>(bestPath.size() - 1);
            bestPath.push_back(dstNodeId);
            std::cout << "[MR备用ISL路径] " << pathLabel
                      << " 已找到（放松约束后）：egressSat=" << bestEs
                      << " islHops=" << islHops
                      << " usedEgress=" << (usedEgress ? "true" : "false")
                      << " relaxedEdges=" << (relaxIdx + 1)
                      << " path=";
            for (size_t i = 0; i < bestPath.size(); ++i)
            {
                if (i) std::cout << "->";
                std::cout << bestPath[i];
            }
            std::cout << "\n";
            return bestPath;
        }
    }

    std::cout << "[MR备用ISL路径] " << pathLabel << " 完全放松约束后仍未找到备用ISL路径\n";
    return {};
}

} // anonymous namespace

void
RefreshHighPriorityMrDataPlaneFromExplicitPaths(
    MixedBusinessApps& mixedApps,
    const std::unordered_map<int, std::vector<int>>& ospfBusinessPaths,
    NodeContainer& allNodes,
    Ptr<RsvpQosState> qosState,
    std::vector<std::vector<std::string>>& satelliteFlowtables,
    const std::filesystem::path& detailPath,
    bool allowTopologyFallbackMrPaths)
{
    std::ofstream detail(detailPath, std::ios::out | std::ios::trunc);
    if (detail.is_open())
    {
        detail << "[高优先级MR数据面刷新]\n";
        detail << "是否允许拓扑fallback路径 allowTopologyFallbackMrPaths="
               << (allowTopologyFallbackMrPaths ? "true" : "false") << "\n";
        detail << "说明：pathId=1 使用 OSPF候选业务路径，以保证与 全量FIB 实际转发路径一致；"
                  "pathId=2/3 优先使用 OspfRsvpRouteProvider，provider无有效差异路径时才回退到本地ISL BFS。\n";
        detail << "说明：每条 MR路径 使用独立 dataPlaneFlowId=flowId*100+pathId 写入卫星流表。\n";
        detail << "----\n";
    }

    for (auto& flow : mixedApps.highPriorityFlows)
    {
        if (detail.is_open())
        {
            detail << "[业务流] businessId=" << flow.businessId
                   << " flowId=" << flow.flowId
                   << " sessionId=" << flow.sessionId
                   << " group=" << flow.mrGroupId << "\n";
        }

        flow.installResult.installedPathIds.clear();
        flow.installResult.childSessionIdByPathId.clear();
        flow.installResult.installedHops.clear();
        flow.pathNodesById.clear();
        flow.pathSourceById.clear();
        flow.providerInternalSourceById.clear();
        flow.providerBuildReasonById.clear();
        flow.pathCandidates.clear();
        flow.qosNodeIds.clear();
        flow.qosNodeIds.insert(flow.srcNodeId);
        flow.qosNodeIds.insert(flow.dstNodeId);

        // Pre-compute Path 1 for edge-blocking purposes
        std::vector<uint32_t> path1Nodes;
        {
            auto it = ospfBusinessPaths.find(static_cast<int>(flow.businessId));
            if (it != ospfBusinessPaths.end())
            {
                path1Nodes = ConvertIntPathToUintPath(it->second);
            }
        }
        if (flow.provider && path1Nodes.size() >= 2)
        {
            flow.provider->SetPrimaryMrPathHint(flow.srcNodeId, flow.dstNodeId, path1Nodes);
            flow.provider->BuildMrPaths(flow.srcNodeId, flow.dstNodeId, flow.pathCount);
        }

        std::set<std::pair<uint32_t, uint32_t>> blockedEdges;
        std::set<uint32_t> usedEgressSatIds; // track egress satellites for GSL diversity

        // Extract egress satellite from Path 1 (second-to-last node in path).
        if (path1Nodes.size() >= 2)
        {
            uint32_t path1Egress = path1Nodes[path1Nodes.size() - 2];
            usedEgressSatIds.insert(path1Egress);
        }

        auto rememberPathForDiversity = [&blockedEdges, &usedEgressSatIds](
                                            const std::vector<uint32_t>& nodes) {
            auto edges = PathEdgesFromNodes(nodes);
            for (const auto& edge : edges)
            {
                blockedEdges.insert(edge);
            }
            if (nodes.size() >= 2)
            {
                usedEgressSatIds.insert(nodes[nodes.size() - 2]);
            }
        };

        for (uint32_t pathId = 1; pathId <= std::max<uint32_t>(1u, flow.pathCount); ++pathId)
        {
            std::vector<uint32_t> pathNodes;
            HighPriorityMrPathSource pathSource = HighPriorityMrPathSource::UNKNOWN;
            OspfRsvpPathSource providerInternalSource = OspfRsvpPathSource::UNKNOWN;
            std::string providerBuildReason = "路径来源未知";
            if (pathId == 1)
            {
                pathNodes = path1Nodes;
                pathSource = HighPriorityMrPathSource::OSPF_CANDIDATE_PATH;
            }
            else
            {
                if (flow.provider)
                {
                    auto providerPath =
                        flow.provider->GetMrPathNodes(flow.srcNodeId, flow.dstNodeId, pathId);
                    providerInternalSource =
                        flow.provider->GetMrPathSource(flow.srcNodeId, flow.dstNodeId, pathId);
                    providerBuildReason =
                        flow.provider->GetMrPathBuildReason(flow.srcNodeId, flow.dstNodeId, pathId);
                    if (providerPath.size() >= 2)
                    {
                        uint32_t identicalPathId = 0;
                        if (IsPathIdenticalToExistingPath(flow.pathNodesById,
                                                          providerPath,
                                                          &identicalPathId))
                        {
                            if (detail.is_open())
                            {
                                detail << "pathId=" << pathId
                                       << " provider路径被拒绝"
                                       << " reason=identical_to_existing_path"
                                       << " identicalPathId=" << identicalPathId
                                       << " providerInternalSource=" << ToString(providerInternalSource)
                                       << " providerBuildReason=" << providerBuildReason
                                       << "\n";
                            }
                        }
                        else
                        {
                            pathNodes = providerPath;
                            pathSource = MapProviderPathSourceToHighPrioritySource(providerInternalSource);
                        }
                    }
                    else if (detail.is_open())
                    {
                        detail << "pathId=" << pathId
                               << " provider路径被拒绝 reason=no_provider_path"
                               << " providerInternalSource=" << ToString(providerInternalSource)
                               << " providerBuildReason=" << providerBuildReason
                               << "\n";
                    }
                }
                else if (detail.is_open())
                {
                    detail << "pathId=" << pathId
                           << " provider路径被拒绝 reason=no_provider\n";
                }

                if (pathNodes.empty() && !path1Nodes.empty())
                {
                    auto fallbackPath = ComputeMrAlternatePathIsl(
                        allNodes,
                        flow.srcNodeId,
                        flow.dstNodeId,
                        path1Nodes,
                        blockedEdges,
                        usedEgressSatIds,
                        "pathId=" + std::to_string(pathId));
                    if (fallbackPath.size() >= 2)
                    {
                        uint32_t identicalPathId = 0;
                        if (IsPathIdenticalToExistingPath(flow.pathNodesById,
                                                          fallbackPath,
                                                          &identicalPathId))
                        {
                            if (detail.is_open())
                            {
                                detail << "pathId=" << pathId
                                       << " fallback路径被拒绝"
                                       << " reason=identical_to_existing_path"
                                       << " identicalPathId=" << identicalPathId
                                       << "\n";
                            }
                        }
                        else
                        {
                            pathNodes = fallbackPath;
                            pathSource = HighPriorityMrPathSource::ISL_BFS_FALLBACK;
                        }
                    }
                    else if (detail.is_open())
                    {
                        detail << "pathId=" << pathId
                               << " fallback路径被拒绝 reason=no_isl_bfs_path\n";
                    }
                }
            }

            if (pathNodes.size() < 2)
            {
                if (detail.is_open())
                {
                    detail << "pathId=" << pathId
                           << " pathSource=" << ToString(pathSource)
                           << " skipped reason=no_path\n";
                }
                continue;
            }

            HighPriorityMrPathCandidateRecord candidate;
            candidate.pathId = pathId;
            candidate.pathSource = pathSource;
            candidate.providerInternalSource = ToString(providerInternalSource);
            candidate.providerBuildReason = providerBuildReason;
            candidate.nodes = pathNodes;
            candidate.acceptedForDataPlane = IsStrictOspfAcceptablePathSource(
                pathSource,
                candidate.providerInternalSource,
                allowTopologyFallbackMrPaths);
            if (!candidate.acceptedForDataPlane)
            {
                candidate.rejectReason =
                    GetHighPriorityPathRejectReason(pathSource, candidate.providerInternalSource);
                flow.pathCandidates.push_back(candidate);
                if (detail.is_open())
                {
                    detail << "pathId=" << pathId
                           << " pathCandidate=true"
                           << " pathSource=" << ToString(pathSource)
                           << " providerInternalSource=" << candidate.providerInternalSource
                           << " providerBuildReason=" << providerBuildReason
                           << " acceptedForDataPlane=false"
                           << " rejectReason=" << candidate.rejectReason
                           << "\n";
                }
                continue;
            }

            Ipv4Address firstNextHop;
            const bool ok = InstallExplicitHighPriorityMrDataPlanePath(flow,
                                                                       pathId,
                                                                       pathNodes,
                                                                       allNodes,
                                                                       qosState,
                                                                       satelliteFlowtables,
                                                                       firstNextHop,
                                                                       &detail);
            if (!ok)
            {
                candidate.acceptedForDataPlane = false;
                candidate.rejectReason = "dataplane_install_failed";
                flow.pathCandidates.push_back(candidate);
                continue;
            }

            candidate.acceptedForDataPlane = true;
            candidate.rejectReason.clear();
            flow.pathCandidates.push_back(candidate);
            const uint32_t childSessionId = GetMrChildSessionIdLocal(flow.sessionId, pathId);
            flow.pathNodesById[pathId] = pathNodes;
            flow.pathSourceById[pathId] = pathSource;
            if (providerInternalSource != OspfRsvpPathSource::UNKNOWN ||
                providerBuildReason != "路径来源未知")
            {
                flow.providerInternalSourceById[pathId] = providerInternalSource;
                flow.providerBuildReasonById[pathId] = providerBuildReason;
            }
            flow.installResult.installedPathIds.push_back(pathId);
            flow.installResult.childSessionIdByPathId[pathId] = childSessionId;
            if (pathId >= 2)
            {
                rememberPathForDiversity(pathNodes);
            }
            if (flow.senderRsvp)
            {
                flow.senderRsvp->RegisterInstalledMrPath(flow.sessionId,
                                                         flow.mrGroupId,
                                                         pathId,
                                                         firstNextHop);
            }

            if (detail.is_open())
            {
                detail << "pathId=" << pathId
                       << " pathCandidate=true"
                       << " pathSource=" << ToString(pathSource)
                       << " providerInternalSource=" << ToString(providerInternalSource)
                       << " providerBuildReason=" << providerBuildReason
                       << " acceptedForDataPlane=true"
                       << " pathInstalled=true\n";
            }

        }

        std::sort(flow.installResult.installedPathIds.begin(),
                  flow.installResult.installedPathIds.end());
        flow.installResult.installedPathIds.erase(
            std::unique(flow.installResult.installedPathIds.begin(),
                        flow.installResult.installedPathIds.end()),
            flow.installResult.installedPathIds.end());
        flow.installResult.installedPathCount =
            static_cast<uint32_t>(flow.installResult.installedPathIds.size());
        flow.installResult.realDistinctPathCount = flow.installResult.installedPathCount;
        ApplyHighPriorityEffectiveModeFromInstalledPathCount(flow);

        if (detail.is_open())
        {
            detail << "installedPathCount=" << flow.installResult.installedPathCount << " paths=";
            for (size_t i = 0; i < flow.installResult.installedPathIds.size(); ++i)
            {
                if (i != 0)
                {
                    detail << ",";
                }
                detail << flow.installResult.installedPathIds[i];
            }
            detail << "\neffectiveMode=" << ToString(flow.effectiveMode)
                   << "\nreason=" << flow.installResult.reason
                   << "\n----\n";
        }
    }
}

bool
IsFinalThreePathProtectionSuccess(const HighPriorityRsvpFlowContext& flow)
{
    return flow.installResult.success &&
           ShouldCountAsThreePathProtection(flow.effectiveMode,
                                            flow.installResult.requestedPathCount,
                                            flow.installResult.installedPathCount);
}

std::pair<uint32_t, uint32_t>
CountHighPriorityFinalInstallResults(const std::vector<HighPriorityRsvpFlowContext>& flows)
{
    uint32_t successCount = 0;
    uint32_t failedCount = 0;
    for (const auto& flow : flows)
    {
        if (IsFinalThreePathProtectionSuccess(flow))
        {
            ++successCount;
        }
        else
        {
            ++failedCount;
        }
    }
    return {successCount, failedCount};
}

void
WriteHighPriorityMrRsvpInstallSummary(const std::filesystem::path& summaryPath,
                                      Ptr<RsvpQosState> qosState,
                                      const std::vector<HighPriorityRsvpFlowContext>& flows,
                                      const std::string& summaryPhase)
{
    const auto [successCount, failedCount] = CountHighPriorityFinalInstallResults(flows);
    std::ofstream out(summaryPath, std::ios::out | std::ios::trunc);
    if (!out.is_open())
    {
        std::cerr << "无法写入高优先级MR-RSVP安装汇总文件: " << summaryPath << std::endl;
        return;
    }

    out << "[高优先级设备层MR-RSVP安装汇总]\n";
    out << "summaryPhase=" << summaryPhase << "\n";
    out << "统计口径 countBasis=finalThreePathProtectionSuccess\n";
    out << "安装成功数量 successCount=" << successCount << "\n";
    out << "安装失败数量 failedCount=" << failedCount << "\n";
    out << "高优先级业务总数 highPriorityFlowCount=" << flows.size() << "\n";
    out << "----\n";
    for (const auto& flow : flows)
    {
        const bool strictThreePathSatisfied =
            IsStrictThreePathSatisfied(flow.installResult.requestedPathCount,
                                       flow.installResult.installedPathCount);
        const bool finalThreePathProtectionSuccess = IsFinalThreePathProtectionSuccess(flow);
        const bool resultShouldBeCountedAsThreePathProtection =
            ShouldCountAsThreePathProtection(flow.effectiveMode,
                                             flow.installResult.requestedPathCount,
                                             flow.installResult.installedPathCount);
        out << "业务ID businessId=" << flow.businessId
            << " 源节点ID srcNodeId=" << flow.srcNodeId
            << " 目的节点ID dstNodeId=" << flow.dstNodeId
            << " RSVP会话ID sessionId=" << flow.sessionId
            << " MR组ID mrGroupId=" << flow.mrGroupId
            << " 控制端口 controlPort=" << flow.controlPort
            << " 数据端口 dataPort=" << flow.dataPort
            << " 请求路径数量 requestedPathCount=" << flow.installResult.requestedPathCount
            << " strictPathCountEnabled=true"
            << " initialInstallEvaluated=" << (flow.initialInstallEvaluated ? "true" : "false")
            << " initialInstallSuccess=" << (flow.initialInstallSuccess ? "true" : "false")
            << " initialInstalledPathCount=" << flow.initialInstalledPathCount
            << " initialEffectiveMode=" << ToString(flow.initialEffectiveMode)
            << " dataPlaneInstallSuccess=" << (flow.installResult.success ? "true" : "false")
            << " finalEffectiveInstallSuccess=" << (flow.installResult.success ? "true" : "false")
            << " finalThreePathProtectionSuccess="
            << (finalThreePathProtectionSuccess ? "true" : "false")
            << " strictThreePathSatisfied=" << (strictThreePathSatisfied ? "true" : "false")
            << " resultShouldBeCountedAsThreePathProtection="
            << (resultShouldBeCountedAsThreePathProtection ? "true" : "false")
            << " 数据面安装是否成功 dataPlaneInstallSuccess=" << (flow.installResult.success ? "true" : "false")
            << " 安装是否成功 installSuccess=" << (flow.installResult.success ? "true" : "false")
            << " 已安装路径数量 installedPathCount=" << flow.installResult.installedPathCount
            << " effectiveMode=" << ToString(flow.effectiveMode)
            << " 原因 reason=" << flow.installResult.reason << "\n";
        for (const auto& [pathId, nodes] : flow.pathNodesById)
        {
            out << "  路径ID pathId=" << pathId << " 节点序列 nodes=";
            for (size_t i = 0; i < nodes.size(); ++i)
            {
                if (i != 0)
                {
                    out << "->";
                }
                out << nodes[i];
            }
            auto sourceIt = flow.pathSourceById.find(pathId);
            const HighPriorityMrPathSource source =
                sourceIt == flow.pathSourceById.end() ? HighPriorityMrPathSource::UNKNOWN : sourceIt->second;
            auto providerSourceIt = flow.providerInternalSourceById.find(pathId);
            const OspfRsvpPathSource providerSource =
                providerSourceIt == flow.providerInternalSourceById.end()
                    ? OspfRsvpPathSource::UNKNOWN
                    : providerSourceIt->second;
            auto providerReasonIt = flow.providerBuildReasonById.find(pathId);
            const std::string providerReason =
                providerReasonIt == flow.providerBuildReasonById.end()
                    ? ""
                    : providerReasonIt->second;
            out << " pathSource=" << ToString(source)
                << " providerInternalSource=" << ToString(providerSource)
                << " providerBuildReason=" << providerReason << "\n";
        }
        for (const auto& [pathId, childSessionId] : flow.installResult.childSessionIdByPathId)
        {
            out << "  子会话 childSessionId=" << childSessionId
                << " pathId=" << pathId
                << " qosReservationCount=" << CountQosReservationsForSession(qosState, childSessionId)
                << "\n";
        }
    }
}


std::string
JoinUint32Vector(const std::vector<uint32_t>& values)
{
    if (values.empty())
    {
        return "none";
    }
    std::ostringstream oss;
    for (size_t i = 0; i < values.size(); ++i)
    {
        if (i != 0)
        {
            oss << ",";
        }
        oss << values[i];
    }
    return oss.str();
}


void
WriteQueueModeSummary(const std::filesystem::path& outputPath,
                      bool enableMrRsvp,
                      const FifoQueueDiscInstallSummary& fifoSummary,
                      uint32_t rsvpSessionQueueDiscCount,
                      bool mrRsvpReservationInstalled,
                      const MixedBusinessApps& mixedApps)
{
    std::filesystem::create_directories(outputPath.parent_path());
    std::ofstream out(outputPath, std::ios::out | std::ios::trunc);
    if (!out.is_open())
    {
        std::cerr << "无法写入队列模式总结文件: " << outputPath << std::endl;
        return;
    }

    out << "[队列模式总结]\n";
    out << "enableMrRsvp=" << (enableMrRsvp ? "true" : "false") << "\n";
    std::ostringstream highPriorityFlowIds;
    for (size_t i = 0; i < mixedApps.highPriorityFlows.size(); ++i)
    {
        if (i != 0)
        {
            highPriorityFlowIds << ",";
        }
        highPriorityFlowIds << mixedApps.highPriorityFlows[i].flowId;
    }
    const std::string highPriorityFlowIdText =
        highPriorityFlowIds.str().empty() ? "none" : highPriorityFlowIds.str();
    if (enableMrRsvp)
    {
        out << "experimentMode=PQ_PLUS_MR_RSVP_PROTECTED_HIGH_PRIORITY\n";
        out << "rootQueueDiscType=ns3::RsvpSessionQueueDisc\n";
        out << "normalTrafficQueueMode=best-effort FIFO subqueue inside RsvpSessionQueueDisc\n";
        out << "highPriorityQueueMode=RSVP/PQ protected reserved session queues inside RsvpSessionQueueDisc\n";
        out << "mrRsvpReservationInstalled=" << (mrRsvpReservationInstalled ? "true" : "false")
            << "\n";
        out << "pqOrRsvpProtectedQueueInstalled=true\n";
        out << "normalTrafficProtected=false\n";
        out << "rsvpSessionQueueDiscCount=" << rsvpSessionQueueDiscCount << "\n";
        out << "fifoQueueDiscCount=0\n";
        out << "highPriorityReplicaMode=MR-RSVP multi-path replication\n";
        out << "highPriorityDataPlaneFlowIds=flowId*100+pathId\n";
        out << "highPriorityChildSessionIds=per-path child RSVP sessions\n";
        out << "highPriorityMrRsvpSubFlows=per-path MR-RSVP subflows\n";
        out << "highPriorityDuplicateElimination=enabled at RsvpMrUdpReceiver\n";
        out << "queueModeEvidence=normal traffic is untagged best-effort traffic; high-priority traffic carries RSVP flow tags and is classified into reserved session queues after MR-RSVP reservation\n";
    }
    else
    {
        out << "experimentMode=FIFO_BASELINE\n";
        out << "rootQueueDiscType=" << fifoSummary.queueDiscType << "\n";
        out << "normalTrafficQueueMode=root FifoQueueDisc baseline\n";
        out << "highPriorityQueueMode=root FifoQueueDisc baseline, no MR-RSVP reservation\n";
        out << "mrRsvpReservationInstalled=false\n";
        out << "pqOrRsvpProtectedQueueInstalled=false\n";
        out << "normalTrafficProtected=false\n";
        out << "rsvpSessionQueueDiscCount=0\n";
        out << "fifoQueueDiscCount=" << fifoSummary.fifoQueueDiscCount << "\n";
        out << "highPriorityReplicaMode=single path / no replication\n";
        out << "highPriorityDataPlaneFlowIds=" << highPriorityFlowIdText << "\n";
        out << "highPriorityChildSessionIds=none\n";
        out << "highPriorityMrRsvpSubFlows=none\n";
        out << "highPriorityDuplicateElimination=disabled or no MR duplicates expected\n";
        out << "queueModeEvidence=normal and high-priority traffic share the explicit root FifoQueueDisc on IPv4 NetDevices; no RsvpSessionQueueDisc or RsvpQosState is installed\n";
    }
    out << "normalFlowCount=0\n";
    out << "highPriorityFlowCount=" << mixedApps.highPriorityFlows.size() << "\n";
}

void
WriteOspfAreaModeSummary(const std::filesystem::path& outputPath,
                         uint32_t dgmOrbitNum,
                         uint32_t dgmOrbitSat,
                         uint32_t tsnAreaId,
                         uint32_t dgmSatelliteCount,
                         uint32_t tsnSatelliteCount,
                         const std::map<uint32_t, uint32_t>& ospfAreaNodeCounts)
{
    std::filesystem::create_directories(outputPath.parent_path());
    std::ofstream out(outputPath, std::ios::out | std::ios::trunc);
    if (!out.is_open())
    {
        std::cerr << "无法写入OSPF区域模式总结文件: " << outputPath << std::endl;
        return;
    }

    out << "[OSPF区域模式总结]\n";
    out << "dgmOrbitNum=" << dgmOrbitNum << "\n";
    out << "dgmOrbitSat=" << dgmOrbitSat << "\n";
    out << "dgmAreaRange=1.." << dgmOrbitNum << "\n";
    out << "tsnAreaId=" << tsnAreaId << "\n";
    out << "hasTraditionalBackboneArea0=false\n";
    out << "interAreaMechanism=custom inter-area interface area and summary/area-proxy mechanism via ConfigureInterfaceAreasFromPartitions and OspfApp area-proxy LSAs\n";
    out << "dgmSatellitesCoveredByOspf=" << dgmSatelliteCount << "\n";
    out << "tsnSatellitesCoveredByOspf=" << tsnSatelliteCount << "\n";
    out << "satellitesCoveredByOspf=" << (dgmSatelliteCount + tsnSatelliteCount) << "\n";
    out << "areaNodeCounts=";
    bool first = true;
    for (const auto& [areaId, nodeCount] : ospfAreaNodeCounts)
    {
        if (!first)
        {
            out << ";";
        }
        out << areaId << ":" << nodeCount;
        first = false;
    }
    out << "\n";
}

void
WriteScenarioScaleSummary(const std::filesystem::path& outputPath,
                          uint32_t dgmSatelliteCount,
                          uint32_t tsnSatelliteCount,
                          uint32_t gatewayCount,
                          uint32_t userCount)
{
    constexpr uint32_t kExpectedDgmSatellites = 300;
    constexpr uint32_t kExpectedTsnSatellites = 8;
    constexpr uint32_t kExpectedGateways = 6;
    constexpr uint32_t kExpectedUsers = 500;

    const bool scaleMatches = dgmSatelliteCount == kExpectedDgmSatellites &&
                              tsnSatelliteCount == kExpectedTsnSatellites &&
                              gatewayCount == kExpectedGateways &&
                              userCount == kExpectedUsers;
    if (!scaleMatches)
    {
        std::cerr << "[场景规模警告] expected DGM=300 TSN=8 gateways=6 users=500, actual DGM="
                  << dgmSatelliteCount << " TSN=" << tsnSatelliteCount
                  << " gateways=" << gatewayCount << " users=" << userCount << std::endl;
    }

    std::filesystem::create_directories(outputPath.parent_path());
    std::ofstream out(outputPath, std::ios::out | std::ios::trunc);
    if (!out.is_open())
    {
        std::cerr << "无法写入场景规模总结文件: " << outputPath << std::endl;
        return;
    }

    out << "[场景规模总结]\n";
    out << "expectedDgmSatellites=" << kExpectedDgmSatellites << "\n";
    out << "actualDgmSatellites=" << dgmSatelliteCount << "\n";
    out << "expectedTsnSatellites=" << kExpectedTsnSatellites << "\n";
    out << "actualTsnSatellites=" << tsnSatelliteCount << "\n";
    out << "expectedGateways=" << kExpectedGateways << "\n";
    out << "actualGateways=" << gatewayCount << "\n";
    out << "expectedUsers=" << kExpectedUsers << "\n";
    out << "actualUsers=" << userCount << "\n";
    out << "scaleCheckStatus=" << (scaleMatches ? "PASS" : "WARN") << "\n";
}

void
WriteFailureScopeSummary(const std::filesystem::path& outputPath,
                         bool enableScheduledLinkFailure,
                         double failureProbability,
                         double failurePeriodSeconds,
                         bool enableTargetedLinkFailure,
                         uint32_t targetFailureSrcNodeId,
                         uint32_t targetFailureDstNodeId,
                         double targetFailureDownSeconds,
                         double targetFailureUpSeconds,
                         bool enableScheduledGslVisibility,
                         double gslVisibilityPeriodSeconds)
{
    std::filesystem::create_directories(outputPath.parent_path());
    std::ofstream out(outputPath, std::ios::out | std::ios::trunc);
    if (!out.is_open())
    {
        std::cerr << "无法写入链路故障作用范围总结文件: " << outputPath << std::endl;
        return;
    }

    out << "[链路故障作用范围总结]\n";
    out << "scenario=multi_mr_rsvp_mgt\n";
    out << "enableScheduledLinkFailure=" << (enableScheduledLinkFailure ? "true" : "false")
        << "\n";
    out << "enableTargetedLinkFailure=" << (enableTargetedLinkFailure ? "true" : "false")
        << "\n";
    out << "targetFailureSrcNodeId=" << targetFailureSrcNodeId << "\n";
    out << "targetFailureDstNodeId=" << targetFailureDstNodeId << "\n";
    out << "targetFailureDownSeconds=" << targetFailureDownSeconds << "\n";
    out << "targetFailureUpSeconds=" << targetFailureUpSeconds << "\n";
    out << "targetedFailureScenario=true\n";
    out << "failureMode="
        << (enableTargetedLinkFailure ? "single targeted ISL down/up"
                                      : "periodic probabilistic ISL outage")
        << "\n";
    out << "randomFailureDisabledWhenTargetedModeEnabled="
        << (enableTargetedLinkFailure ? "true" : "false") << "\n";
    out << "failureProbability=" << failureProbability << "\n";
    out << "failurePeriodSeconds=" << failurePeriodSeconds << "\n";
    out << "failureProbabilityScope=ISL links only\n";
    out << "affectedByFailureProbability=TSN ISL, DGM ISL, TX-YG crosslink\n";
    out << "gslAffectedByFailureProbability=false\n";
    out << "gslVisibilityUsesSeparateScheduledMechanism="
        << (enableScheduledGslVisibility ? "true" : "false") << "\n";
    out << "gslVisibilityPeriodSeconds=" << gslVisibilityPeriodSeconds << "\n";
    out << "gnLinkAffectedByFailureProbability=false\n";
}

struct DgmGatewayGslRateFixSummary
{
    uint32_t dgmSatelliteGatewayEndpointCount{0};
    uint32_t gatewayEndpointCount{0};
    uint32_t unresolvedEndpointCount{0};
};

DgmGatewayGslRateFixSummary
ConfigureDgmGatewayGslRates(NetDeviceContainer& gsl,
                            uint32_t tsnSatelliteCount,
                            uint32_t dgmSatelliteCount,
                            uint32_t userCount,
                            uint32_t gatewayCount,
                            const DataRate& gatewayGslRate)
{
    DgmGatewayGslRateFixSummary summary;
    constexpr uint32_t kGslPortsPerSatellite = 6;
    constexpr uint32_t kGatewayFacingPortBegin = 4;
    constexpr uint32_t kGatewayFacingPortEndExclusive = 6;

    // split GSL layout:
    //   TSN block = TSN satellites * 6 + users + gateways
    //   DGM block = DGM satellites * 6 + gateways
    // DGM has no user-facing GSL in this scenario.
    const uint32_t tsnGslDeviceCount =
        tsnSatelliteCount * kGslPortsPerSatellite + userCount + gatewayCount;
    const uint32_t dgmSatelliteGslBaseIndex = tsnGslDeviceCount;

    for (uint32_t dgmIndex = 0; dgmIndex < dgmSatelliteCount; ++dgmIndex)
    {
        for (uint32_t port = kGatewayFacingPortBegin; port < kGatewayFacingPortEndExclusive; ++port)
        {
            const uint32_t devIndex =
                dgmSatelliteGslBaseIndex + dgmIndex * kGslPortsPerSatellite + port;
            Ptr<GSLNetDevice> gslDevice =
                devIndex < gsl.GetN() ? DynamicCast<GSLNetDevice>(gsl.Get(devIndex)) : nullptr;
            if (!gslDevice)
            {
                ++summary.unresolvedEndpointCount;
                continue;
            }
            gslDevice->SetDataRate(gatewayGslRate);
            ++summary.dgmSatelliteGatewayEndpointCount;
        }
    }

    const uint32_t dgmGatewayGslBaseIndex =
        dgmSatelliteGslBaseIndex + dgmSatelliteCount * kGslPortsPerSatellite;
    for (uint32_t gatewayIndex = 0; gatewayIndex < gatewayCount; ++gatewayIndex)
    {
        const uint32_t devIndex = dgmGatewayGslBaseIndex + gatewayIndex;
        Ptr<GSLNetDevice> gslDevice =
            devIndex < gsl.GetN() ? DynamicCast<GSLNetDevice>(gsl.Get(devIndex)) : nullptr;
        if (!gslDevice)
        {
            ++summary.unresolvedEndpointCount;
            continue;
        }
        gslDevice->SetDataRate(gatewayGslRate);
        ++summary.gatewayEndpointCount;
    }

    return summary;
}


std::vector<OspfRsvpRouteProvider::OspfAlternateGraphEdge>
BuildAggregatedOspfAlternateGraphEdgesForProvider(const NodeContainer& satellites)
{
    std::vector<std::pair<uint32_t, Ptr<OspfApp>>> ospfApps;
    std::map<uint32_t, uint32_t> routerIdToNodeId;
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> node = satellites.Get(i);
        Ptr<OspfApp> app = FindOspfApp(node);
        if (!node || !app)
        {
            continue;
        }
        ospfApps.push_back({node->GetId(), app});
        routerIdToNodeId[app->GetRouterId().Get()] = node->GetId();
    }

    std::map<std::pair<uint32_t, uint32_t>, uint32_t> edgeMetricByNodePair;
    for (const auto& [_, app] : ospfApps)
    {
        for (const auto& edge : app->ExportOspfControlPlaneGraph())
        {
            if (edge.metric == 0 || edge.fromRouterId == edge.toRouterId)
            {
                continue;
            }
            auto fromIt = routerIdToNodeId.find(edge.fromRouterId);
            auto toIt = routerIdToNodeId.find(edge.toRouterId);
            if (fromIt == routerIdToNodeId.end() || toIt == routerIdToNodeId.end() ||
                fromIt->second == toIt->second)
            {
                continue;
            }

            const auto key = std::make_pair(fromIt->second, toIt->second);
            auto metricIt = edgeMetricByNodePair.find(key);
            if (metricIt == edgeMetricByNodePair.end())
            {
                edgeMetricByNodePair[key] = edge.metric;
            }
            else
            {
                metricIt->second = std::min(metricIt->second, edge.metric);
            }
        }
    }

    std::vector<OspfRsvpRouteProvider::OspfAlternateGraphEdge> result;
    result.reserve(edgeMetricByNodePair.size());
    for (const auto& [key, metric] : edgeMetricByNodePair)
    {
        OspfRsvpRouteProvider::OspfAlternateGraphEdge edge;
        edge.fromNodeId = key.first;
        edge.toNodeId = key.second;
        edge.metric = metric;
        result.push_back(edge);
    }
    return result;
}


void
WriteRoutingChainSummary(const std::filesystem::path& outputPath,
                         const NodeContainer& allNodes,
                         uint32_t nodeId)
{
    std::ofstream out(outputPath, std::ios::out | std::ios::trunc);
    if (!out.is_open())
    {
        std::cerr << "无法写入路由链路诊断文件: " << outputPath << std::endl;
        return;
    }

    Ptr<Node> targetNode;
    for (uint32_t i = 0; i < allNodes.GetN(); ++i)
    {
        Ptr<Node> node = allNodes.Get(i);
        if (node && node->GetId() == nodeId)
        {
            targetNode = node;
            break;
        }
    }

    out << "scenario=multi_mr_rsvp_mgt\n";
    out << "nodeId=" << nodeId << "\n";
    if (!targetNode)
    {
        out << "nodeFound=false\n";
        out << "myRoutingProtocolPresent=false\n";
        out << "myRoutingProtocolCanHandleRouteOutputBeforeMainRoute=false\n";
        return;
    }
    out << "nodeFound=true\n";

    Ptr<Ipv4> ipv4 = targetNode->GetObject<Ipv4>();
    if (!ipv4)
    {
        out << "ipv4Found=false\n";
        out << "myRoutingProtocolPresent=false\n";
        out << "myRoutingProtocolCanHandleRouteOutputBeforeMainRoute=false\n";
        return;
    }
    out << "ipv4Found=true\n";

    Ptr<Ipv4RoutingProtocol> top = ipv4->GetRoutingProtocol();
    out << "topLevelRoutingProtocol="
        << (top ? top->GetInstanceTypeId().GetName() : std::string("none")) << "\n";

    bool hasMyRouting = false;
    int16_t myRoutingPriority = 0;
    bool hasStaticOrGlobalOrOspf = false;
    bool myRoutingCanHandleBeforeMainRoute = false;

    Ptr<Ipv4ListRouting> listRouting = DynamicCast<Ipv4ListRouting>(top);
    if (listRouting)
    {
        const uint32_t childCount = listRouting->GetNRoutingProtocols();
        out << "isIpv4ListRouting=true\n";
        out << "childCount=" << childCount << "\n";
        bool seenEarlierMainRoute = false;
        for (uint32_t i = 0; i < childCount; ++i)
        {
            int16_t priority = 0;
            Ptr<Ipv4RoutingProtocol> child = listRouting->GetRoutingProtocol(i, priority);
            const std::string childType =
                child ? child->GetInstanceTypeId().GetName() : std::string("none");
            const bool isMyRouting = DynamicCast<MyRoutingProtocol>(child) != nullptr;
            const bool isMainRoute =
                childType.find("Static") != std::string::npos ||
                childType.find("Global") != std::string::npos ||
                childType.find("Ospf") != std::string::npos ||
                childType.find("OSPF") != std::string::npos;
            out << "child[" << i << "].priority=" << priority << "\n";
            out << "child[" << i << "].type=" << childType << "\n";
            out << "child[" << i << "].isMyRoutingProtocol="
                << (isMyRouting ? "true" : "false") << "\n";
            if (isMyRouting)
            {
                hasMyRouting = true;
                myRoutingPriority = priority;
                myRoutingCanHandleBeforeMainRoute = !seenEarlierMainRoute;
            }
            if (isMainRoute)
            {
                hasStaticOrGlobalOrOspf = true;
                seenEarlierMainRoute = true;
            }
        }
    }
    else
    {
        out << "isIpv4ListRouting=false\n";
        hasMyRouting = DynamicCast<MyRoutingProtocol>(top) != nullptr;
        myRoutingCanHandleBeforeMainRoute = hasMyRouting;
        const std::string topType = top ? top->GetInstanceTypeId().GetName() : std::string("none");
        hasStaticOrGlobalOrOspf =
            topType.find("Static") != std::string::npos ||
            topType.find("Global") != std::string::npos ||
            topType.find("Ospf") != std::string::npos ||
            topType.find("OSPF") != std::string::npos;
    }

    out << "myRoutingProtocolPresent=" << (hasMyRouting ? "true" : "false") << "\n";
    out << "myRoutingProtocolPriority="
        << (hasMyRouting ? std::to_string(myRoutingPriority) : std::string("none")) << "\n";
    out << "containsStaticGlobalOrOspfRouting="
        << (hasStaticOrGlobalOrOspf ? "true" : "false") << "\n";
    out << "myRoutingProtocolCanHandleRouteOutputBeforeMainRoute="
        << (myRoutingCanHandleBeforeMainRoute ? "true" : "false") << "\n";
}

Ptr<Node>
FindNodeById(const NodeContainer& allNodes, uint32_t nodeId)
{
    for (uint32_t i = 0; i < allNodes.GetN(); ++i)
    {
        Ptr<Node> node = allNodes.Get(i);
        if (node && node->GetId() == nodeId)
        {
            return node;
        }
    }
    return nullptr;
}

std::unordered_set<uint32_t>
BuildNodeIdSet(const NodeContainer& nodes)
{
    std::unordered_set<uint32_t> nodeIds;
    nodeIds.reserve(nodes.GetN());
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<Node> node = nodes.Get(i);
        if (node)
        {
            nodeIds.insert(node->GetId());
        }
    }
    return nodeIds;
}

Ptr<TargetMrSourceRoutingProtocol>
FindTargetMrSourceRoutingProtocol(Ptr<Ipv4ListRouting> listRouting)
{
    if (!listRouting)
    {
        return nullptr;
    }

    for (uint32_t i = 0; i < listRouting->GetNRoutingProtocols(); ++i)
    {
        int16_t priority = 0;
        Ptr<Ipv4RoutingProtocol> child = listRouting->GetRoutingProtocol(i, priority);
        Ptr<TargetMrSourceRoutingProtocol> protocol =
            DynamicCast<TargetMrSourceRoutingProtocol>(child);
        if (protocol)
        {
            return protocol;
        }
    }
    return nullptr;
}

Ptr<TargetMrSourceRoutingProtocol>
GetOrInstallTargetMrSourceRoutingProtocol(Ptr<Node> node,
                                          int16_t priority,
                                          const std::string& reason)
{
    if (!node)
    {
        return nullptr;
    }

    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    if (!ipv4)
    {
        std::cout << "[源端专用路由-WARN]"
                  << " nodeId=" << node->GetId()
                  << " install=false reason=ipv4-not-found"
                  << " request=" << reason
                  << std::endl;
        return nullptr;
    }

    Ptr<Ipv4RoutingProtocol> topRouting = ipv4->GetRoutingProtocol();
    Ptr<Ipv4ListRouting> listRouting = DynamicCast<Ipv4ListRouting>(topRouting);
    if (!listRouting)
    {
        std::cout << "[源端专用路由-WARN]"
                  << " nodeId=" << node->GetId()
                  << " install=false reason=top-level-not-list-routing"
                  << " topLevelRoutingProtocol="
                  << (topRouting ? topRouting->GetInstanceTypeId().GetName() : "none")
                  << " request=" << reason
                  << std::endl;
        return nullptr;
    }

    Ptr<TargetMrSourceRoutingProtocol> protocol =
        FindTargetMrSourceRoutingProtocol(listRouting);
    if (!protocol)
    {
        protocol = CreateObject<TargetMrSourceRoutingProtocol>();
        listRouting->AddRoutingProtocol(protocol, priority);
        std::cout << "[源端专用路由]"
                  << " nodeId=" << node->GetId()
                  << " install=true priority=" << priority
                  << " request=" << reason
                  << std::endl;
    }
    return protocol;
}

struct SourceToTsnFirstHop
{
    bool found{false};
    uint32_t outInterface{RsvpApp::RSVP_INVALID_INTERFACE};
    Ipv4Address sourceAddress{Ipv4Address::GetAny()};
    Ipv4Address nextHop{Ipv4Address::GetAny()};
    uint32_t nextHopNodeId{std::numeric_limits<uint32_t>::max()};
};

SourceToTsnFirstHop
ResolveSourceToTsnFirstHop(Ptr<Node> sourceNode,
                           const std::unordered_set<uint32_t>& tsnNodeIds)
{
    SourceToTsnFirstHop result;
    Ptr<Ipv4> sourceIpv4 = sourceNode ? sourceNode->GetObject<Ipv4>() : nullptr;
    if (!sourceNode || !sourceIpv4)
    {
        return result;
    }

    for (uint32_t devIndex = 0; devIndex < sourceNode->GetNDevices(); ++devIndex)
    {
        Ptr<NetDevice> localDev = sourceNode->GetDevice(devIndex);
        Ptr<Channel> channel = localDev ? localDev->GetChannel() : nullptr;
        if (!channel || !DynamicCast<PointToPointChannel>(channel))
        {
            continue;
        }

        const int32_t localIfSigned = sourceIpv4->GetInterfaceForDevice(localDev);
        if (localIfSigned < 0)
        {
            continue;
        }
        const uint32_t localIf = static_cast<uint32_t>(localIfSigned);
        if (localIf >= sourceIpv4->GetNInterfaces() ||
            sourceIpv4->GetNAddresses(localIf) == 0)
        {
            continue;
        }

        for (uint32_t peerIndex = 0; peerIndex < channel->GetNDevices(); ++peerIndex)
        {
            Ptr<NetDevice> peerDev = channel->GetDevice(peerIndex);
            if (!peerDev || peerDev == localDev)
            {
                continue;
            }
            Ptr<Node> peerNode = peerDev->GetNode();
            if (!peerNode || tsnNodeIds.find(peerNode->GetId()) == tsnNodeIds.end())
            {
                continue;
            }

            Ptr<Ipv4> peerIpv4 = peerNode->GetObject<Ipv4>();
            const int32_t peerIfSigned = peerIpv4 ? peerIpv4->GetInterfaceForDevice(peerDev) : -1;
            if (peerIfSigned < 0)
            {
                continue;
            }
            const uint32_t peerIf = static_cast<uint32_t>(peerIfSigned);
            if (peerIf >= peerIpv4->GetNInterfaces() || peerIpv4->GetNAddresses(peerIf) == 0)
            {
                continue;
            }

            const Ipv4Address nextHop = peerIpv4->GetAddress(peerIf, 0).GetLocal();
            if (nextHop == Ipv4Address::GetAny() || nextHop == Ipv4Address::GetLoopback())
            {
                continue;
            }

            result.found = true;
            result.outInterface = localIf;
            result.sourceAddress = sourceIpv4->GetAddress(localIf, 0).GetLocal();
            result.nextHop = nextHop;
            result.nextHopNodeId = peerNode->GetId();
            return result;
        }
    }

    return result;
}

struct HighPriorityUserSourceRouteInstallSummary
{
    uint32_t candidateFlowCount{0};
    uint32_t installedFlowCount{0};
    uint32_t failedFlowCount{0};
    std::vector<std::string> lines;
};

HighPriorityUserSourceRouteInstallSummary
InstallHighPrioritySourceFlowRoutes(const NodeContainer& allNodes,
                                    const NodeContainer& tsnSatellites,
                                    const std::vector<HighPriorityRsvpFlowContext>& highPriorityFlows,
                                    uint32_t satelliteCount,
                                    uint32_t userCount,
                                    bool enableMrRsvp)
{
    HighPriorityUserSourceRouteInstallSummary summary;
    const std::unordered_set<uint32_t> tsnNodeIds = BuildNodeIdSet(tsnSatellites);
    const uint32_t firstUserNodeId = satelliteCount;
    const uint32_t pastLastUserNodeId = satelliteCount + userCount;

    for (const auto& flow : highPriorityFlows)
    {
        const bool isUserDestination =
            flow.dstNodeId >= firstUserNodeId && flow.dstNodeId < pastLastUserNodeId;
        if (!isUserDestination)
        {
            continue;
        }

        ++summary.candidateFlowCount;
        std::ostringstream line;
        line << "baseFlowId=" << flow.flowId
             << " srcNodeId=" << flow.srcNodeId
             << " dstNodeId=" << flow.dstNodeId
             << " mode=" << (enableMrRsvp ? "MR-RSVP" : "FIFO");

        Ptr<Node> sourceNode = FindNodeById(allNodes, flow.srcNodeId);
        if (!sourceNode)
        {
            ++summary.failedFlowCount;
            line << " installed=false reason=source-node-not-found";
            summary.lines.push_back(line.str());
            continue;
        }

        const SourceToTsnFirstHop firstHop =
            ResolveSourceToTsnFirstHop(sourceNode, tsnNodeIds);
        if (!firstHop.found)
        {
            ++summary.failedFlowCount;
            line << " installed=false reason=source-to-tsn-first-hop-not-found";
            summary.lines.push_back(line.str());
            continue;
        }

        Ptr<TargetMrSourceRoutingProtocol> protocol =
            GetOrInstallTargetMrSourceRoutingProtocol(sourceNode,
                                                      100,
                                                      enableMrRsvp ? "mr-high-priority-user-child-flow"
                                                                   : "fifo-high-priority-user-flow");
        if (!protocol)
        {
            ++summary.failedFlowCount;
            line << " installed=false reason=source-routing-protocol-install-failed"
                 << " outInterface=" << firstHop.outInterface
                 << " nextHop=" << firstHop.nextHop
                 << " nextHopNodeId=" << firstHop.nextHopNodeId;
            summary.lines.push_back(line.str());
            continue;
        }

        std::vector<uint32_t> routeFlowIds;
        if (enableMrRsvp)
        {
            for (uint32_t pathId : flow.installResult.installedPathIds)
            {
                routeFlowIds.push_back(GetMrDataPlaneFlowIdLocal(flow.flowId, pathId));
            }
        }
        else
        {
            routeFlowIds.push_back(flow.flowId);
        }

        std::sort(routeFlowIds.begin(), routeFlowIds.end());
        routeFlowIds.erase(std::unique(routeFlowIds.begin(), routeFlowIds.end()),
                           routeFlowIds.end());
        if (routeFlowIds.empty())
        {
            ++summary.failedFlowCount;
            line << " installed=false reason=no-route-flow-ids";
            if (enableMrRsvp)
            {
                line << " installedPathIds="
                     << JoinUint32Vector(flow.installResult.installedPathIds);
            }
            summary.lines.push_back(line.str());
            continue;
        }

        for (uint32_t routeFlowId : routeFlowIds)
        {
            protocol->AddFlowRoute(routeFlowId,
                                   firstHop.outInterface,
                                   firstHop.nextHop,
                                   firstHop.nextHopNodeId);
            ++summary.installedFlowCount;
        }
        line << " installed=true"
             << " priority=100"
             << " routeFlowIds=" << JoinUint32Vector(routeFlowIds);
        if (enableMrRsvp)
        {
            line << " installedPathIds=" << JoinUint32Vector(flow.installResult.installedPathIds);
        }
        line
             << " outInterface=" << firstHop.outInterface
             << " sourceAddress=" << firstHop.sourceAddress
             << " nextHop=" << firstHop.nextHop
             << " nextHopNodeId=" << firstHop.nextHopNodeId;
        summary.lines.push_back(line.str());

        std::cout << "[高优先级用户源端路由] " << line.str() << std::endl;
    }

    std::cout << "[高优先级用户源端路由] mode=" << (enableMrRsvp ? "MR-RSVP" : "FIFO")
              << " candidateFlowCount="
              << summary.candidateFlowCount
              << " installedFlowCount=" << summary.installedFlowCount
              << " failedFlowCount=" << summary.failedFlowCount
              << " priority=100"
              << std::endl;
    return summary;
}

void
WriteHighPriorityUserSourceRouteSummary(
    const std::filesystem::path& outputPath,
    const HighPriorityUserSourceRouteInstallSummary& summary,
    bool enabled)
{
    std::ofstream out(outputPath, std::ios::out | std::ios::trunc);
    if (!out.is_open())
    {
        std::cerr << "无法写入高优先级用户源端路由总结文件: "
                  << outputPath << std::endl;
        return;
    }

    out << "enabled=" << (enabled ? "true" : "false") << "\n";
    out << "priority=100\n";
    out << "candidateFlowCount=" << summary.candidateFlowCount << "\n";
    out << "installedFlowCount=" << summary.installedFlowCount << "\n";
    out << "failedFlowCount=" << summary.failedFlowCount << "\n";
    out << "matchingPolicy=HighPriority flow whose dstNodeId is in user node range\n";
    out << "fifoRoutePolicy=install original base flowId only\n";
    out << "mrRoutePolicy=install dataPlaneFlowId=flowId*100+pathId for installed MR path IDs only\n";
    out << "firstHopPolicy=source node PointToPoint link whose peer node is in TSN satellite set\n";
    for (const std::string& line : summary.lines)
    {
        out << line << "\n";
    }
}

Ptr<TargetMrSourceRoutingProtocol>
InstallTargetMrSourceRoutingProtocol(const NodeContainer& allNodes, uint32_t nodeId)
{
    Ptr<Node> node = FindNodeById(allNodes, nodeId);
    if (!node)
    {
        std::cout << "[MR-SOURCE-ROUTE-FIX-WARN]"
                  << " nodeId=" << nodeId
                  << " installTargetMrSourceRouting=false reason=node-not-found"
                  << std::endl;
        return nullptr;
    }

    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    if (!ipv4)
    {
        std::cout << "[MR-SOURCE-ROUTE-FIX-WARN]"
                  << " nodeId=" << nodeId
                  << " installTargetMrSourceRouting=false reason=ipv4-not-found"
                  << std::endl;
        return nullptr;
    }

    Ptr<Ipv4RoutingProtocol> topRouting = ipv4->GetRoutingProtocol();
    const std::string topType =
        topRouting ? topRouting->GetInstanceTypeId().GetName() : std::string("none");
    Ptr<Ipv4ListRouting> listRouting = DynamicCast<Ipv4ListRouting>(topRouting);
    if (!listRouting)
    {
        std::cout << "[MR-SOURCE-ROUTE-FIX-WARN]"
                  << " nodeId=" << nodeId
                  << " topLevelRoutingProtocol=" << topType
                  << " installTargetMrSourceRouting=false reason=top-level-not-list-routing"
                  << std::endl;
        return nullptr;
    }

    // Legacy targeted MR source fix for the old nodeId=158 / flowId=30001..30003
    // MR-RSVP child-flow scenario.  The FIFO high-priority user flow fix below
    // uses InstallHighPrioritySourceFlowRoutes() and derives source,
    // flowId, out interface and next hop from the current scenario.
    Ptr<TargetMrSourceRoutingProtocol> protocol = CreateObject<TargetMrSourceRoutingProtocol>();
    protocol->AddFlowRoute(30001u, 7u, Ipv4Address("10.1.3.91"), 143u);
    protocol->AddFlowRoute(30002u, 8u, Ipv4Address("10.1.3.187"), 159u);
    protocol->AddFlowRoute(30003u, 10u, Ipv4Address("10.1.4.9"), 172u);
    listRouting->AddRoutingProtocol(protocol, 100);

    std::cout << "[MR源端路由固定]"
              << " 节点ID=" << nodeId
              << " 顶层路由协议=" << topType
              << " 安装目标MR源端路由=是"
              << " 优先级=100"
              << " 子流路由=30001:接口7/下一跳10.1.3.91;"
              << "30002:接口8/下一跳10.1.3.187;"
              << "30003:接口10/下一跳10.1.4.9"
              << std::endl;

    return protocol;
}

void
WriteMrSourceRouteFixSummary(const std::filesystem::path& outputPath,
                             Ptr<TargetMrSourceRoutingProtocol> protocol,
                             bool installedIntoIpv4ListRouting)
{
    std::ofstream out(outputPath, std::ios::out | std::ios::trunc);
    if (!out.is_open())
    {
        std::cerr << "无法写入MR源端路由修复总结文件: " << outputPath << std::endl;
        return;
    }

    const TargetMrSourceRoutingProtocol::Counters counters =
        protocol ? protocol->GetCounters() : TargetMrSourceRoutingProtocol::Counters{};
    out << "enabled=true\n";
    out << "nodeId=158\n";
    out << "priority=100\n";
    out << "installedIntoIpv4ListRouting="
        << (installedIntoIpv4ListRouting ? "true" : "false") << "\n";
    out << "flow30001OutInterface=7\n";
    out << "flow30001NextHop=10.1.3.91\n";
    out << "flow30002OutInterface=8\n";
    out << "flow30002NextHop=10.1.3.187\n";
    out << "flow30003OutInterface=10\n";
    out << "flow30003NextHop=10.1.4.9\n";
    out << "routeOutputFlow30001Count=" << counters.flow30001RouteOutputCount << "\n";
    out << "routeOutputFlow30002Count=" << counters.flow30002RouteOutputCount << "\n";
    out << "routeOutputFlow30003Count=" << counters.flow30003RouteOutputCount << "\n";
    out << "routeOutputFlow30001ReturnedCount=" << counters.flow30001ReturnedCount << "\n";
    out << "routeOutputFlow30002ReturnedCount=" << counters.flow30002ReturnedCount << "\n";
    out << "routeOutputFlow30003ReturnedCount=" << counters.flow30003ReturnedCount << "\n";
}


} // namespace

// GSL 可见性运行时状态：周期性检查每颗卫星是否能通过仰角/距离约束看到至少一个信关站
struct GslVisibilityRuntime
{
    // 每颗卫星对应的GSL设备列表（仅包含GSLNetDevice，每颗卫星最多6个）
    std::vector<std::vector<Ptr<NetDevice>>> perSatGslDevs;
    std::vector<bool> perSatGslDown;  // 当前周期是否已断开
    // GSL断开时添加的备份路由：每条 {neighborIp, islIfIndex, staticRouteIndex}
    struct BackupRoute { Ipv4Address nextHop; uint32_t islIf; int32_t routeIdx; uint32_t metric; };
    std::vector<std::vector<BackupRoute>> perSatBackupRoutes;
    double checkPeriodSeconds{0.0};
    double stopSeconds{0.0};
    uint64_t cycleIndex{0};
};

// 检查卫星当前是否可以看到至少一个信关站
static bool
CanSatSeeAnyGateway(Ptr<Node> sat, const NodeContainer& gateways)
{
    Ptr<MobilityModel> satMob = sat->GetObject<MobilityModel>();
    if (!satMob)
    {
        return true; // 无移动模型时假设永远可见
    }
    const Vector3D satPos = satMob->GetPosition();
    const double satVisibleAngle = M_PI / 3.0; // 60° 天底角

    for (uint32_t i = 0; i < gateways.GetN(); ++i)
    {
        Ptr<Node> gw = gateways.Get(i);
        if (!gw) continue;
        Ptr<MobilityModel> gwMob = gw->GetObject<MobilityModel>();
        if (!gwMob) continue;

        const Vector3D gwPos = gwMob->GetPosition();
        double gwMinElevation = 10.0; // 默认最小仰角
        Ptr<GroundStation> gs = gw->GetObject<GroundStation>();
        if (gs)
        {
            gwMinElevation = gs->GetMinElevationAngle();
        }
        const double gwVisibleAngle = (90.0 - gwMinElevation) * M_PI / 180.0;

        if (Sat_GS_Visible(satPos, gwPos, satVisibleAngle, gwVisibleAngle))
        {
            return true;
        }
    }
    return false;
}

// 周期性 GSL 可见性检查回调
static void
RunPeriodicGslVisibilityCheck(const NodeContainer& satellites,
                              const NodeContainer& gateways,
                              std::shared_ptr<GslVisibilityRuntime> runtime)
{
    if (!runtime) return;

    const double nowSeconds = Simulator::Now().GetSeconds();
    if (nowSeconds >= runtime->stopSeconds - 1e-9) return;

    uint32_t disconnectedCount = 0;
    uint32_t reconnectedCount = 0;
    uint32_t visibleSatCount = 0;
    uint32_t invisibleSatCount = 0;
    std::vector<uint32_t> visibleByGateway(gateways.GetN(), 0);

    for (uint32_t satIdx = 0; satIdx < satellites.GetN(); ++satIdx)
    {
        Ptr<Node> sat = satellites.Get(satIdx);
        if (!sat) continue;

        const bool canSee = CanSatSeeAnyGateway(sat, gateways);
        if (canSee)
        {
            ++visibleSatCount;
        }
        else
        {
            ++invisibleSatCount;
        }

        Ptr<MobilityModel> satMobDiag = sat->GetObject<MobilityModel>();
        if (satMobDiag)
        {
            const Vector3D satPosDiag = satMobDiag->GetPosition();
            const double satVisibleAngleDiag = M_PI / 3.0;
            for (uint32_t gwIdx = 0; gwIdx < gateways.GetN(); ++gwIdx)
            {
                Ptr<Node> gwDiag = gateways.Get(gwIdx);
                if (!gwDiag) continue;
                Ptr<MobilityModel> gwMobDiag = gwDiag->GetObject<MobilityModel>();
                if (!gwMobDiag) continue;

                double gwMinElevationDiag = 10.0;
                Ptr<GroundStation> gsDiag = gwDiag->GetObject<GroundStation>();
                if (gsDiag)
                {
                    gwMinElevationDiag = gsDiag->GetMinElevationAngle();
                }

                const double gwVisibleAngleDiag =
                    (90.0 - gwMinElevationDiag) * M_PI / 180.0;
                if (Sat_GS_Visible(satPosDiag,
                                   gwMobDiag->GetPosition(),
                                   satVisibleAngleDiag,
                                   gwVisibleAngleDiag))
                {
                    ++visibleByGateway[gwIdx];
                }
            }
        }

        const bool currentlyDown = runtime->perSatGslDown[satIdx];

        if (!canSee && !currentlyDown)
        {
            // 断开GSL：setDown所有GSL接口
            Ptr<Ipv4> ipv4 = sat->GetObject<Ipv4>();
            for (auto& dev : runtime->perSatGslDevs[satIdx])
            {
                if (ipv4)
                {
                    int32_t ifIndex = ipv4->GetInterfaceForDevice(dev);
                    if (ifIndex >= 0)
                    {
                        ipv4->SetDown(static_cast<uint32_t>(ifIndex));
                    }
                }
            }
            // 为所有ISL邻居添加静态路由 10.1.0.0/16，不同metric，
            // Ipv4StaticRouting会自动跳过DOWN接口选择可达的下一跳
            // 兼容 MyRoutingProtocol 替换 Ipv4StaticRouting 后的访问方式
            Ipv4StaticRoutingHelper routingHelper;
            Ptr<Ipv4StaticRouting> sRouting = routingHelper.GetStaticRouting(ipv4);
            if (!sRouting) {
                Ptr<MyRoutingProtocol> mr = DynamicCast<MyRoutingProtocol>(ipv4->GetRoutingProtocol());
                if (mr) sRouting = mr->GetStaticRoutingFallback();
            }
            if (sRouting) for (auto& br : runtime->perSatBackupRoutes[satIdx])
            {
                if (br.routeIdx < 0 && !br.nextHop.IsAny())
                {
                    sRouting->AddNetworkRouteTo(Ipv4Address("10.1.0.0"),
                                                Ipv4Mask("255.255.0.0"),
                                                br.nextHop, br.islIf, br.metric);
                    br.routeIdx = static_cast<int32_t>(sRouting->GetNRoutes() - 1);
                }
            }
            runtime->perSatGslDown[satIdx] = true;
            ++disconnectedCount;
        }
        else if (canSee && currentlyDown)
        {
            // 清除所有备份静态路由，恢复GSL
            Ptr<Ipv4> ipv4 = sat->GetObject<Ipv4>();
            Ipv4StaticRoutingHelper routingHelper;
            Ptr<Ipv4StaticRouting> sRouting2 = routingHelper.GetStaticRouting(ipv4);
            if (!sRouting2) {
                Ptr<MyRoutingProtocol> mr2 = DynamicCast<MyRoutingProtocol>(ipv4->GetRoutingProtocol());
                if (mr2) sRouting2 = mr2->GetStaticRoutingFallback();
            }
            // 从后往前删，避免索引偏移
            if (sRouting2) for (auto it = runtime->perSatBackupRoutes[satIdx].rbegin();
                 it != runtime->perSatBackupRoutes[satIdx].rend(); ++it)
            {
                if (it->routeIdx >= 0 &&
                    static_cast<uint32_t>(it->routeIdx) < sRouting2->GetNRoutes())
                {
                    sRouting2->RemoveRoute(static_cast<uint32_t>(it->routeIdx));
                }
                it->routeIdx = -1;
            }
            for (auto& dev : runtime->perSatGslDevs[satIdx])
            {
                if (ipv4)
                {
                    int32_t ifIndex = ipv4->GetInterfaceForDevice(dev);
                    if (ifIndex >= 0)
                    {
                        ipv4->SetUp(static_cast<uint32_t>(ifIndex));
                    }
                }
            }
            runtime->perSatGslDown[satIdx] = false;
            ++reconnectedCount;
        }
    }

    if (disconnectedCount > 0 || reconnectedCount > 0 || runtime->cycleIndex == 0)
    {
        std::cout << "[GSL可见性] 周期 cycle=" << runtime->cycleIndex
                  << " time=" << nowSeconds
                  << " visibleSatellites=" << visibleSatCount
                  << " invisibleSatellites=" << invisibleSatCount
                  << " disconnected=" << disconnectedCount
                  << " reconnected=" << reconnectedCount
                  << " visibleByGateway=";
        for (uint32_t gwIdx = 0; gwIdx < visibleByGateway.size(); ++gwIdx)
        {
            if (gwIdx > 0) std::cout << "/";
            std::cout << visibleByGateway[gwIdx];
        }
        std::cout << std::endl;
    }

    runtime->cycleIndex++;
    const double nextTime = nowSeconds + runtime->checkPeriodSeconds;
    if (nextTime < runtime->stopSeconds - 1e-9)
    {
        Simulator::Schedule(Seconds(runtime->checkPeriodSeconds),
                            &RunPeriodicGslVisibilityCheck,
                            satellites, gateways, runtime);
    }
}

// 调度入口：收集每颗卫星的GSL设备，启动周期性检查
static void
SchedulePeriodicGslVisibilityCheck(const NodeContainer& satellites,
                                   const NodeContainer& gateways,
                                   const NetDeviceContainer& gslDevices,
                                   double checkPeriodSeconds,
                                   double startSeconds,
                                   double stopSeconds)
{
    auto runtime = std::make_shared<GslVisibilityRuntime>();
    runtime->checkPeriodSeconds = checkPeriodSeconds;
    runtime->stopSeconds = stopSeconds;
    runtime->cycleIndex = 0;

    runtime->perSatGslDevs.resize(satellites.GetN());
    runtime->perSatGslDown.resize(satellites.GetN(), false);

    // gslDevices 布局：sat[0]*6, sat[1]*6, ..., sat[N-1]*6, gw[0]*1, gw[1]*1, ...
    for (uint32_t satIdx = 0; satIdx < satellites.GetN(); ++satIdx)
    {
        for (uint32_t j = 0; j < 6; ++j)
        {
            const uint32_t devIdx = satIdx * 6 + j;
            if (devIdx < gslDevices.GetN())
            {
                Ptr<NetDevice> dev = gslDevices.Get(devIdx);
                if (DynamicCast<GSLNetDevice>(dev))
                {
                    runtime->perSatGslDevs[satIdx].push_back(dev);
                }
            }
        }
    }

    // 预计算每颗卫星的所有ISL邻居（IP+接口+metric），GSL断开时添加多条备份静态路由
    runtime->perSatBackupRoutes.resize(satellites.GetN());
    for (uint32_t satIdx = 0; satIdx < satellites.GetN(); ++satIdx)
    {
        Ptr<Node> sat = satellites.Get(satIdx);
        Ptr<Ipv4> ipv4 = sat->GetObject<Ipv4>();
        if (!ipv4) continue;

        uint32_t metric = 1;
        for (uint32_t devIdx = 0; devIdx < sat->GetNDevices(); ++devIdx)
        {
            Ptr<NetDevice> dev = sat->GetDevice(devIdx);
            Ptr<PointToPointNetDevice> p2p = DynamicCast<PointToPointNetDevice>(dev);
            if (!p2p) continue;
            Ptr<Channel> ch = dev->GetChannel();
            if (!ch) continue;
            for (uint32_t j = 0; j < ch->GetNDevices(); ++j)
            {
                Ptr<NetDevice> peer = ch->GetDevice(j);
                if (!peer || peer == dev) continue;
                Ptr<Node> peerNode = peer->GetNode();
                if (!peerNode) continue;
                Ptr<Ipv4> peerIpv4 = peerNode->GetObject<Ipv4>();
                if (!peerIpv4) continue;
                int32_t peerIfIdx = peerIpv4->GetInterfaceForDevice(peer);
                if (peerIfIdx < 0) continue;
                Ipv4Address peerAddr = peerIpv4->GetAddress(peerIfIdx, 0).GetLocal();
                if (peerAddr == Ipv4Address::GetAny()) continue;
                int32_t localIfIdx = ipv4->GetInterfaceForDevice(dev);
                if (localIfIdx < 0) continue;
                runtime->perSatBackupRoutes[satIdx].push_back(
                    {peerAddr, static_cast<uint32_t>(localIfIdx), -1, metric++});
            }
        }
    }

    std::cout << "[GSL可见性] 周期检查已启动"
              << " 检查周期=" << checkPeriodSeconds << "s"
              << " 开始时刻=" << startSeconds << "s"
              << " 停止时刻=" << stopSeconds << "s"
              << std::endl;

    Simulator::Schedule(Seconds(startSeconds),
                        &RunPeriodicGslVisibilityCheck,
                        satellites, gateways, runtime);
}

// 前向声明
void printtime();

void
RunLiveOspfMetricUpdateProbe(const NodeContainer& satellites,
                             const Graph& graph,
                             const ApplicationContainer& ospfApps,
                             const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe,
                             const OspfDynamicMetricParams& ospfMetricParams,
                             const std::shared_ptr<IslTrace> islTrace,
                             const std::filesystem::path& resultsDir,
                             double windowSeconds,
                             double settleSeconds)
{
    LiveOspfMetricUpdateProbeResult result;
    result.probeStartTimeSeconds = Simulator::Now().GetSeconds();
    result.settleSeconds = settleSeconds;

    std::cout << "<实时OSPF度量更新探针> 开始时间 " << result.probeStartTimeSeconds << "s"
              << std::endl;
    std::cout << "<实时OSPF度量更新探针> 窗口：" << windowSeconds << "s，收敛等待：" << settleSeconds
              << "s" << std::endl;

    uint64_t neighborCountBefore = 0;
    uint64_t fullNeighborCountBefore = 0;

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        Ptr<OspfApp> app = FindOspfApp(sat);
        if (!app)
        {
            continue;
        }
        const auto snapshot = app->GetDebugSnapshot();
        neighborCountBefore += snapshot.neighborCount;
        fullNeighborCountBefore += snapshot.fullNeighborCount;
    }

    result.neighborCountBefore = neighborCountBefore;
    result.fullNeighborCountBefore = fullNeighborCountBefore;
    std::cout << "<实时OSPF度量更新探针> 更新前：neighbors=" << result.neighborCountBefore
              << ", full=" << result.fullNeighborCountBefore << std::endl;

    std::unordered_map<uint32_t, uint64_t> beforeRouteSignatures;
    CaptureRouteSignatures(satellites, &beforeRouteSignatures);
    result.beforeRouterCount = beforeRouteSignatures.size();

    double maxUsedMbps = 0.0;
    uint64_t maxUsedBps = 0;

    for (const auto& [key, state] : g_directedIslStates)
    {
        if (state.lastUsedBps > static_cast<double>(maxUsedBps))
        {
            maxUsedBps = static_cast<uint64_t>(state.lastUsedBps);
        }
    }
    maxUsedMbps = static_cast<double>(maxUsedBps) / 1e6;
    result.maxUsedMbps = maxUsedMbps;

    OspfApp::MetricsAdjList updatedMetrics =
        BuildSatelliteMetricsFromCurrentResidualBandwidthPreview(satellites,
                                                                 graph,
                                                                 neighborProbe,
                                                                 ospfMetricParams,
                                                                 resultsDir / "ospf_live_update_metrics.txt");

    uint32_t maxStableMetric = 0;

    uint32_t rawMetricChangedEdgeCount = 0;
    uint32_t stableMetricChangedEdgeCount = 0;
    uint32_t injectedMetricChangedEdgeCount = 0;
    uint32_t acceptedByHysteresisCount = 0;
    uint32_t suppressedByHysteresisCount = 0;

    for (const auto& [key, state] : g_directedIslStates)
    {
        maxStableMetric = std::max(maxStableMetric, state.stableMetric);

        if (state.currentMetric != state.initialMetric)
        {
            ++rawMetricChangedEdgeCount;
        }
        if (state.stableMetric != state.initialMetric)
        {
            ++stableMetricChangedEdgeCount;
        }
        if (state.stableMetric != state.previousStableMetric)
        {
            ++acceptedByHysteresisCount;
        }
        if (state.currentMetric != state.stableMetric)
        {
            ++suppressedByHysteresisCount;
        }
    }

    for (uint32_t src = 0; src < updatedMetrics.size(); ++src)
    {
        for (const auto& [dst, injectedMetric] : updatedMetrics[src])
        {
            auto it = g_directedIslStates.find(DirectedIslKey{src, dst});
            if (it == g_directedIslStates.end())
            {
                continue;
            }
            if (injectedMetric != it->second.initialMetric)
            {
                ++injectedMetricChangedEdgeCount;
            }
        }
    }

    const auto changedEdgeSamples = CollectDirectedIslMetricSamples(updatedMetrics, 30);

    result.rawMetricChangedEdgeCount = rawMetricChangedEdgeCount;
    result.stableMetricChangedEdgeCount = stableMetricChangedEdgeCount;
    result.injectedMetricChangedEdgeCount = injectedMetricChangedEdgeCount;
    result.acceptedByHysteresisCount = acceptedByHysteresisCount;
    result.suppressedByHysteresisCount = suppressedByHysteresisCount;
    result.maxStableMetric = maxStableMetric;

    std::cout << "<实时OSPF度量更新探针> 最大已用带宽：" << maxUsedMbps << " Mbps"
              << std::endl;
    std::cout << "<实时OSPF度量更新探针> 度量变化：raw=" << rawMetricChangedEdgeCount
              << ", stable=" << stableMetricChangedEdgeCount
              << ", injected=" << injectedMetricChangedEdgeCount
              << ", accepted=" << acceptedByHysteresisCount
              << ", suppressed=" << suppressedByHysteresisCount
              << ", maxStableMetric=" << maxStableMetric << std::endl;

    std::unordered_map<uint32_t, uint64_t> beforeExportedRouteHashes;
    CaptureRouteSignatures(satellites, &beforeExportedRouteHashes);

    std::unordered_map<uint32_t, uint64_t> beforeInterfaceMetricHashes;
    std::unordered_map<uint32_t, uint64_t> beforeRouterLsaMetricHashes;
    std::unordered_map<uint32_t, uint64_t> beforeLsdbMetricHashes;
    std::unordered_map<uint32_t, uint64_t> beforeL1SpfMetricHashes;
    std::unordered_map<uint32_t, uint64_t> beforeRoutingHashes;

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        Ptr<OspfApp> app = FindOspfApp(sat);
        if (!app)
        {
            continue;
        }
        const auto snap = app->GetDebugSnapshot();
        beforeInterfaceMetricHashes[sat->GetId()] = snap.localMetricHash;
        beforeRouterLsaMetricHashes[sat->GetId()] = snap.routerLsaType1MetricHash;
        beforeLsdbMetricHashes[sat->GetId()] = snap.lsdbHash;
        beforeL1SpfMetricHashes[sat->GetId()] = snap.l1DistanceMetricHash;
        beforeRoutingHashes[sat->GetId()] = snap.routingHash;
    }

    OspfApp::UpdateAllNodesMetrices(const_cast<ApplicationContainer&>(ospfApps),
                                   const_cast<NodeContainer&>(satellites),
                                   &updatedMetrics);
    result.metricUpdateCalled = true;
    std::cout << "<实时OSPF度量更新探针> 度量已更新，等待 " << settleSeconds
              << "s 以等待OSPF收敛..." << std::endl;

    Simulator::Schedule(Seconds(settleSeconds),
                        [result,
                         satellites,
                         resultsDir,
                         beforeRouteSignatures,
                         beforeInterfaceMetricHashes,
                         beforeRouterLsaMetricHashes,
                         beforeLsdbMetricHashes,
                         beforeL1SpfMetricHashes,
                         beforeRoutingHashes,
                         beforeExportedRouteHashes,
                         changedEdgeSamples]() mutable {
                            uint64_t neighborCountAfter = 0;
                            uint64_t fullNeighborCountAfter = 0;
                            for (uint32_t i = 0; i < satellites.GetN(); ++i)
                            {
                                Ptr<Node> sat = satellites.Get(i);
                                Ptr<OspfApp> app = FindOspfApp(sat);
                                if (!app)
                                {
                                    continue;
                                }
                                const auto snapshot = app->GetDebugSnapshot();
                                neighborCountAfter += snapshot.neighborCount;
                                fullNeighborCountAfter += snapshot.fullNeighborCount;
                            }
                            result.neighborCountAfter = neighborCountAfter;
                            result.fullNeighborCountAfter = fullNeighborCountAfter;

                            std::cout << "<实时OSPF度量更新探针> 更新后：neighbors="
                                      << result.neighborCountAfter
                                      << ", full=" << result.fullNeighborCountAfter << std::endl;

                            std::unordered_map<uint32_t, uint64_t> afterRouteSignatures;
                            CaptureRouteSignatures(satellites, &afterRouteSignatures);
                            result.afterRouterCount = afterRouteSignatures.size();

                            uint32_t changedRouterCount = 0;
                            std::vector<uint32_t> changedRouterIds;
                            for (const auto& [satId, beforeHash] : beforeRouteSignatures)
                            {
                                auto it = afterRouteSignatures.find(satId);
                                if (it == afterRouteSignatures.end())
                                {
                                    continue;
                                }
                                if (it->second != beforeHash)
                                {
                                    ++changedRouterCount;
                                    if (changedRouterIds.size() < 30)
                                    {
                                        changedRouterIds.push_back(satId);
                                    }
                                }
                            }
                            std::sort(changedRouterIds.begin(), changedRouterIds.end());
                            result.changedRouterCount = changedRouterCount;
                            result.changedRouterIds = changedRouterIds;

                            std::unordered_map<uint32_t, uint64_t> afterInterfaceMetricHashes;
                            std::unordered_map<uint32_t, uint64_t> afterRouterLsaMetricHashes;
                            std::unordered_map<uint32_t, uint64_t> afterLsdbMetricHashes;
                            std::unordered_map<uint32_t, uint64_t> afterL1SpfMetricHashes;
                            std::unordered_map<uint32_t, uint64_t> afterRoutingHashes;
                            std::unordered_map<uint32_t, uint64_t> afterExportedRouteHashes;

                            for (uint32_t i = 0; i < satellites.GetN(); ++i)
                            {
                                Ptr<Node> sat = satellites.Get(i);
                                Ptr<OspfApp> app = FindOspfApp(sat);
                                if (!app)
                                {
                                    continue;
                                }
                                const auto snap = app->GetDebugSnapshot();
                                afterInterfaceMetricHashes[sat->GetId()] = snap.localMetricHash;
                                afterRouterLsaMetricHashes[sat->GetId()] = snap.routerLsaType1MetricHash;
                                afterLsdbMetricHashes[sat->GetId()] = snap.lsdbHash;
                                afterL1SpfMetricHashes[sat->GetId()] = snap.l1DistanceMetricHash;
                                afterRoutingHashes[sat->GetId()] = snap.routingHash;
                                afterExportedRouteHashes[sat->GetId()] = HashRouteEntries(app->ExportRoutes());
                            }

                            result.interfaceMetricHashChangedCount =
                                CountChangedHashes(beforeInterfaceMetricHashes, afterInterfaceMetricHashes);
                            result.routerLsaMetricHashChangedCount =
                                CountChangedHashes(beforeRouterLsaMetricHashes, afterRouterLsaMetricHashes);
                            result.lsdbMetricHashChangedCount =
                                CountChangedHashes(beforeLsdbMetricHashes, afterLsdbMetricHashes);
                            result.l1SpfMetricHashChangedCount =
                                CountChangedHashes(beforeL1SpfMetricHashes, afterL1SpfMetricHashes);
                            result.routingHashChangedCount =
                                CountChangedHashes(beforeRoutingHashes, afterRoutingHashes);
                            result.exportedRouteHashChangedCount =
                                CountChangedHashes(beforeExportedRouteHashes, afterExportedRouteHashes);


                            const auto outputPath = resultsDir / "live_ospf_metric_update_probe.txt";

                            std::string interpretation;
                            if (result.fullNeighborCountAfter == 0)
                            {
                                interpretation = "ospf_neighbors_lost_during_probe";
                            }
                            else if (result.injectedMetricChangedEdgeCount == 0)
                            {
                                interpretation = "no_effective_metric_change_in_probe_window";
                            }
                            else if (result.interfaceMetricHashChangedCount == 0)
                            {
                                interpretation = "metric_not_applied_to_ospf_interfaces";
                            }
                            else if (result.routerLsaMetricHashChangedCount == 0)
                            {
                                interpretation = "interface_metric_changed_but_router_lsa_not_recomputed";
                            }
                            else if (result.lsdbMetricHashChangedCount == 0)
                            {
                                interpretation = "router_lsa_changed_but_lsdb_not_updated";
                            }
                            else if (result.l1SpfMetricHashChangedCount == 0)
                            {
                                interpretation = "lsdb_changed_but_spf_not_updated_or_paths_unchanged";
                            }
                            else if (result.routingHashChangedCount == 0)
                            {
                                interpretation = "spf_changed_but_routing_not_updated";
                            }
                            else if (result.exportedRouteHashChangedCount == 0)
                            {
                                interpretation = "routing_changed_but_export_routes_not_updated";
                            }
                            else if (result.changedRouterCount > 0)
                            {
                                interpretation = "live_ospf_export_routes_changed_after_metric_update";
                            }
                            else
                            {
                                interpretation = "metric_changed_but_export_routes_unchanged";
                            }

                            try
                            {
                                std::filesystem::create_directories(resultsDir);
                                std::ofstream out(outputPath, std::ios::out | std::ios::trunc);
                                if (!out.is_open())
                                {
                                    std::cerr << "<实时OSPF度量更新探针> 无法打开输出文件："
                                              << outputPath << std::endl;
                                    return;
                                }

                                out << std::fixed << std::setprecision(6);
                                out << "probeStartTimeSeconds=" << result.probeStartTimeSeconds << "\n";
                                out << "neighborCountBefore=" << result.neighborCountBefore << "\n";
                                out << "fullNeighborCountBefore=" << result.fullNeighborCountBefore << "\n";
                                out << "rawMetricChangedEdgeCount=" << result.rawMetricChangedEdgeCount << "\n";
                                out << "stableMetricChangedEdgeCount=" << result.stableMetricChangedEdgeCount << "\n";
                                out << "injectedMetricChangedEdgeCount=" << result.injectedMetricChangedEdgeCount << "\n";
                                out << "acceptedByHysteresisCount=" << result.acceptedByHysteresisCount << "\n";
                                out << "suppressedByHysteresisCount=" << result.suppressedByHysteresisCount << "\n";
                                out << "interfaceMetricHashChangedCount=" << result.interfaceMetricHashChangedCount
                                    << "\n";
                                out << "routerLsaMetricHashChangedCount=" << result.routerLsaMetricHashChangedCount
                                    << "\n";
                                out << "lsdbMetricHashChangedCount=" << result.lsdbMetricHashChangedCount
                                    << "\n";
                                out << "l1SpfMetricHashChangedCount=" << result.l1SpfMetricHashChangedCount
                                    << "\n";
                                out << "routingHashChangedCount=" << result.routingHashChangedCount
                                    << "\n";
                                out << "exportedRouteHashChangedCount=" << result.exportedRouteHashChangedCount
                                    << "\n";
                                out << "maxUsedMbps=" << result.maxUsedMbps << "\n";
                                out << "maxStableMetric=" << result.maxStableMetric << "\n";
                                out << "是否调用度量更新 metricUpdateCalled=" << (result.metricUpdateCalled ? "true" : "false") << "\n";
                                out << "changedEdgesSampleCount=" << changedEdgeSamples.size() << "\n";
                                out << "changedEdgesSample=";
                                for (size_t i = 0; i < changedEdgeSamples.size(); ++i)
                                {
                                    const auto& e = changedEdgeSamples[i];
                                    if (i != 0)
                                    {
                                        out << ";";
                                    }
                                    out << "src=" << e.src
                                        << " dst=" << e.dst
                                        << " usedMbps=" << e.usedMbps
                                        << " remainingMbps=" << e.remainingMbps
                                        << " initialMetric=" << e.initialMetric
                                        << " rawMetric=" << e.rawMetric
                                        << " stableMetric=" << e.stableMetric
                                        << " injectedMetric=" << e.injectedMetric;
                                }
                                out << "\n";
                                out << "neighborCountAfter=" << result.neighborCountAfter << "\n";
                                out << "fullNeighborCountAfter=" << result.fullNeighborCountAfter << "\n";
                                out << "beforeRouterCount=" << result.beforeRouterCount << "\n";
                                out << "afterRouterCount=" << result.afterRouterCount << "\n";
                                out << "changedRouterCount=" << result.changedRouterCount << "\n";
                                out << "changedRouterIds=";
                                for (size_t i = 0; i < result.changedRouterIds.size(); ++i)
                                {
                                    if (i != 0)
                                    {
                                        out << ",";
                                    }
                                    out << result.changedRouterIds[i];
                                }
                                out << "\n";
                                out << "解释 interpretation=" << interpretation << "\n";
                            }
                            catch (const std::exception& e)
                            {
                                std::cerr << "<实时OSPF度量更新探针> 无法写入结果：" << e.what()
                                          << std::endl;
                            }
                        });
}

// 下面这组参数只控制”评估如何统计”，不影响业务转发本身。
static double g_printTimeIntervalSeconds = 1.0;
// ISL 负载均衡评估：按固定时间窗统计每条星间链路的发送字节数。
static double g_islLoadBalanceSamplingIntervalSeconds = 1.0;
// 网络性能恢复比率评估：当前 single_DGM300 里先保留参数入口，
// 后续接入“故障前/故障后”两次容量结果时直接复用。
// 结构韧性评估：对应文档中的 alpha / beta / gamma 组合参数。
// 单域网络效费比中每星馈电波束数，当前配置文件未单独给出，先保留为可调参数。
static bool firstFlowTableWrite = true; // 用于标记是否是第一次写入流表文件

void
DumpFullGraphToFile(const Graph& graph, const std::string& outputPath)
{
    std::filesystem::create_directories(std::filesystem::path(outputPath).parent_path());
    std::ofstream out(outputPath, std::ios::trunc);
    if (!out.is_open())
    {
        std::cerr << "无法写入完整图文件: " << outputPath << std::endl;
        return;
    }

    out << "# 完整图邻接表（不去重）" << std::endl;
    out << "# 格式：节点 <src>: <dst>(<weight>) ..." << std::endl;
    for (int i = 0; i < graph.size(); ++i)
    {
        out << "节点 " << i << ":";
        const auto& neighbors = graph.getNeighbors(i);
        for (const auto& neighbor : neighbors)
        {
            out << " " << neighbor.first << "(" << neighbor.second << ")";
        }
        out << std::endl;
    }
    out.close();
    std::cout << "完整图已写入: " << outputPath << std::endl;
}


void
ScheduleOspfNeighborSnapshotLog(const NodeContainer& satellites, double atSeconds, bool logRouterLsaLinkCount)
{
    Simulator::Schedule(Seconds(atSeconds), [satellites, logRouterLsaLinkCount]() {
        uint64_t totalNeighborCount = 0;
        uint64_t totalFullNeighborCount = 0;
        uint64_t totalRouterLsaType1ResolvableLinkCount = 0;
        uint32_t sampledRouters = 0;
        for (uint32_t i = 0; i < satellites.GetN(); ++i)
        {
            Ptr<Node> sat = satellites.Get(i);
            Ptr<OspfApp> app = FindOspfApp(sat);
            if (!sat || !app)
            {
                continue;
            }

            const auto snapshot = app->GetDebugSnapshot();
            totalNeighborCount += snapshot.neighborCount;
            totalFullNeighborCount += snapshot.fullNeighborCount;
            totalRouterLsaType1ResolvableLinkCount += snapshot.routerLsaType1ResolvableLinkCount;
            ++sampledRouters;
        }
    });
}

int
main(int argc, char* argv[])
{
    //记录开始时间
    auto start_time = std::chrono::high_resolution_clock::now();
    GlobalValue::Bind("ChecksumEnabled", BooleanValue(true));
    // LogComponentEnable("UserManager", LOG_LEVEL_INFO);
    LogComponentEnable("NoccManagerHelper", LOG_LEVEL_INFO);
    double unifiedUpdateDelay = 0.5;

    // [MGT-REALTIME] 实时仿真入口参数。
    bool enableRealtime = true;
    std::string realtimeSynchronizationMode = "BestEffort";
    double realtimeHardLimitMs = 100.0;
    bool mgtEnableExternalPacketInput = false;
    std::string mgtBindAddress = "0.0.0.0";
    uint16_t mgtListenPort = 9000;
    uint16_t mgtUdpPortBase = 11000;
    uint16_t mgtControlPortBase = 10000;
    bool mgtEnableExternalEmuMrInput = false;
    std::string mgtExternalIngressDeviceName = "ens33";
    std::string mgtExternalEgressDeviceName = "ens33";
    std::string mgtExternalIngressMac = "00:00:00:00:0f:55";
    uint32_t mgtExternalSourceSatelliteNodeId = 0;
    uint32_t mgtExternalDestinationGatewayIndex = 0;
    uint32_t mgtExternalDestinationUserIndex = 0;
    std::string mgtExternalDestinationType = "gateway";
    uint16_t mgtExternalIngressUdpDstPort = 6000;
    uint32_t mgtExternalIngressMaxFrameBytes = 1000;
    double mgtExternalInstallTimeSeconds = 35.0;
    double mgtExternalIdleTeardownSeconds = 30.0;
    uint32_t mgtExternalBusinessId = 900000;
    uint32_t mgtExternalFlowId = 300;
    uint32_t mgtExternalSessionId = 100300;
    uint32_t mgtExternalMrGroupId = 300;
    uint16_t mgtExternalDataPort = 11000;
    uint16_t mgtExternalControlPort = 10000;
    uint32_t mgtExternalMrPathCount = 3;
    double mgtExternalReservedBandwidthKbps = 100000.0;
    uint32_t mgtExternalQueueMaxPackets = 10000;
    std::string mgtExternalEgressSrcIp = "192.168.100.201";
    std::string mgtExternalEgressDstIp = "192.168.100.1";
    uint16_t mgtExternalEgressSrcPort = 0;
    uint16_t mgtExternalEgressDstPort = 0;
    std::string mgtExternalEgressDstMac = "00:50:56:c0:00:08";

    // 第二条外部业务流：与地面站外部流并行，入口同样位于同一DGM源卫星，目的端为用户节点。
    bool mgtEnableExternalEmuMrUserInput = false;
    std::string mgtExternalUserIngressDeviceName = "ens33";
    std::string mgtExternalUserEgressDeviceName = "ens33";
    std::string mgtExternalUserIngressMac = "00:00:00:00:0f:56";
    uint32_t mgtExternalUserDestinationUserIndex = 0;
    uint16_t mgtExternalUserIngressUdpDstPort = 6001;
    uint32_t mgtExternalUserIngressMaxFrameBytes = 1000;
    uint32_t mgtExternalUserQueueMaxPackets = 10000;
    uint32_t mgtExternalUserBusinessId = 900001;
    uint32_t mgtExternalUserFlowId = 301;
    uint32_t mgtExternalUserSessionId = 100301;
    uint32_t mgtExternalUserMrGroupId = 301;
    uint16_t mgtExternalUserDataPort = 11001;
    uint16_t mgtExternalUserControlPort = 10001;
    uint32_t mgtExternalUserMrPathCount = 3;
    double mgtExternalUserReservedBandwidthKbps = 100000.0;
    std::string mgtExternalUserEgressSrcIp = "192.168.100.202";
    std::string mgtExternalUserEgressDstIp = "192.168.100.1";
    uint16_t mgtExternalUserEgressSrcPort = 0;
    uint16_t mgtExternalUserEgressDstPort = 0;
    std::string mgtExternalUserEgressDstMac = "00:50:56:c0:00:08";
    std::string mgtLogLevelText = "normal";
    uint32_t mgtDropLogInterval = 1000;

    CommandLine cmd;
    double dynamicMetricSampleWindowSeconds = 10.0;     // 用于动态OSPF度量采样的时间窗长度
    double ospfMetricBandwidthSensitivityScale = 1.0;     // OSPF度量中带宽惩罚的敏感度缩放系数，越大表示对带宽变化越敏感
    double ospfMetricChangeHysteresisRatio = 0.10;       // OSPF度量变化的相对值滞后阈值，表示只有当新的动态度量相比当前稳定度量有至少10%的改善时才接受更新，以避免频繁的小幅度度量变化引起路由震荡
    uint32_t ospfMetricChangeHysteresisAbsolute = 2;    // OSPF度量变化的绝对值滞后阈值，单位为OSPF度量的最小增量（通常为1），用于避免频繁的小幅度度量变化引起路由震荡
    uint32_t ospfCrossConstellationMetricPenalty = 100000; // TX-YG跨星座链路额外OSPF代价，用于减少跨星座链路选择
    bool keepOspfAliveDuringBusiness = true;            // 是否在业务阶段保持OSPF应用运行；true表示安装MR-RSVP的同时继续运行OSPF以提供动态度量支持，false表示安装MR-RSVP后停止OSPF以简化网络状态并避免潜在的路由不稳定
    bool enableMrRsvp = true;                          // 是否启用MR-RSVP协议来支持高优先级流量；true表示安装RsvpApp并为高优先级流量配置MR路径和QoS预留，false表示不安装RsvpApp并让高优先级流量继续使用OSPF路径但通过RsvpTaggedUdpClient/RsvpMrUdpReceiver进行发送和接收以实现与启用MR-RSVP时相同的应用层接口
    bool allowTopologyFallbackMrPaths = false;         // 是否允许provider/本地拓扑fallback路径进入真实MR-RSVP数据面；默认false表示仅作为诊断候选路径输出
    double mrRsvpStartTime = 31.0;                  // MR-RSVP安装/启动时间，默认在OSPF预热结束点启动，使RSVP先于业务发包建立控制面
    double mrRsvpStopTime = -1.0;                   // MR-RSVP停止时间，负值表示业务结束时停止；如果需要在业务阶段内测试MR-RSVP的停止行为，可以设置为一个具体的时间点，例如90.0秒
    uint32_t mrRsvpPathCount = 3;                   // 请求的MR-RSVP路径数量；固定速率模型下高优先级业务默认使用3条MR-RSVP路径
    double highPriorityRsvpBandwidthKbps = 100000.0;     // 高优先级MR-RSVP预留/发送带宽，单位Kbps；默认100Mbps
    double highPriorityRsvpReceiverDrainSeconds = 5.0; // 高优先级MR-RSVP接收端额外保留时间，用于排空在途副本和设备层队列
    uint32_t highPriorityRsvpSessionBase = 100000;      // 高优先级MR-RSVP会话ID基数，实际会话ID为 base + flowId
    uint16_t highPriorityRsvpControlPortBase = 10000;    // 高优先级MR-RSVP控制UDP端口基数，实际控制端口按高优先级流序号递增
    uint16_t highPriorityRsvpDataPortBase = 11000;       // 高优先级MR-RSVP数据接收UDP端口基数，实际数据端口按高优先级流序号递增
    uint32_t highPriorityRsvpGroupBase = 1;         // 高优先级MR-RSVP组播组ID基数，实际组ID按高优先级流序号递增
    // 固定速率业务模型参数由命令行直接写入全局业务模型变量。
    double simulateEndOverrideSeconds = -1.0; // 命令行覆盖业务阶段持续时间，小于0表示使用配置文件中的simulate_end

    // [SCHEDULED-LINK-FAILURE] 默认在业务阶段按统一概率进行周期断链/恢复。
    bool enableScheduledLinkFailure = true;
    double failureProbability = 0.05;
    double failurePeriodSeconds = 30.0;
    double failureStartSeconds = -1.0; // <0 表示按业务开始时刻触发
    double failureStopSeconds = -1.0;  // <0 表示按业务结束时刻停止
    bool enableTargetedLinkFailure = true;
    uint32_t targetFailureSrcNodeId = 158;
    uint32_t targetFailureDstNodeId = 143;
    double targetFailureDownSeconds = 31.0;
    double targetFailureUpSeconds = 131.0;
    // [GSL-VISIBILITY] 周期性检查卫星对信关站的可见性（仰角+距离约束）
    bool enableScheduledGslVisibility = true;
    double gslVisibilityPeriodSeconds = 30.0;
    double gslVisibilityStartSeconds = -1.0; // <0 表示按业务开始时刻触发
    double gslVisibilityStopSeconds = -1.0;  // <0 表示按业务结束时刻停止
    bool enableLinkEventDrivenFlowtableRefresh = true;
    double ospfConvergenceProbeIntervalSeconds = 1.0;      // OSPF收敛探针的时间间隔
    uint32_t ospfConvergenceStableSamples = 3;  // 稳定样本数量
    double ospfConvergenceTimeoutSeconds = 30.0;    // OSPF收敛探针超时时间

    cmd.AddValue("enableRealtime",
                 "Enable ns3::RealtimeSimulatorImpl for management/FPGA-in-the-loop simulation",
                 enableRealtime);
    cmd.AddValue("realtimeSynchronizationMode",
                 "Realtime simulator synchronization mode: BestEffort or HardLimit",
                 realtimeSynchronizationMode);
    cmd.AddValue("realtimeHardLimitMs",
                 "HardLimit threshold in milliseconds when realtimeSynchronizationMode=HardLimit",
                 realtimeHardLimitMs);
    cmd.AddValue("mgtEnableExternalPacketInput",
                 "Enable skeleton hook for external FPGA/UDP/Tap/FdNetDevice packet input; no internal traffic is generated",
                 mgtEnableExternalPacketInput);
    cmd.AddValue("mgtBindAddress",
                 "Bind address reserved for future external management packet input",
                 mgtBindAddress);
    cmd.AddValue("mgtListenPort",
                 "Listen port reserved for future external management packet input",
                 mgtListenPort);
    cmd.AddValue("mgtUdpPortBase",
                 "UDP data port base reserved for future external management packet input",
                 mgtUdpPortBase);
    cmd.AddValue("mgtControlPortBase",
                 "Control port base reserved for future external management packet input",
                 mgtControlPortBase);
    cmd.AddValue("mgtEnableExternalEmuMrInput",
                 "Enable external Emu MR-RSVP runtime skeleton; this run only records config/state",
                 mgtEnableExternalEmuMrInput);
    cmd.AddValue("mgtExternalIngressDeviceName",
                 "External ingress Emu device name reserved for future packet input",
                 mgtExternalIngressDeviceName);
    cmd.AddValue("mgtExternalEgressDeviceName",
                 "External egress Emu device name reserved for future packet output",
                 mgtExternalEgressDeviceName);
    cmd.AddValue("mgtExternalIngressMac",
                 "Fixed MAC address for external ingress EmuFdNetDevice",
                 mgtExternalIngressMac);
    cmd.AddValue("mgtExternalSourceSatelliteNodeId",
                 "Satellite node id reserved as external MR ingress source",
                 mgtExternalSourceSatelliteNodeId);
    cmd.AddValue("mgtExternalDestinationGatewayIndex",
                 "Gateway index reserved as external MR destination when mgtExternalDestinationType=gateway",
                 mgtExternalDestinationGatewayIndex);
    cmd.AddValue("mgtExternalDestinationUserIndex",
                 "User index reserved as external MR destination when mgtExternalDestinationType=user",
                 mgtExternalDestinationUserIndex);
    cmd.AddValue("mgtExternalDestinationType",
                 "External MR destination type: gateway or user",
                 mgtExternalDestinationType);
    cmd.AddValue("mgtExternalIngressUdpDstPort",
                 "UDP destination port accepted by future external MR ingress",
                 mgtExternalIngressUdpDstPort);
    cmd.AddValue("mgtExternalIngressMaxFrameBytes",
                 "Maximum future external ingress frame size in bytes",
                 mgtExternalIngressMaxFrameBytes);
    cmd.AddValue("mgtExternalInstallTimeSeconds",
                 "External MR install time; default 35s; <0 follows businessTrafficStartSeconds or businessStartOffsetSeconds",
                 mgtExternalInstallTimeSeconds);
    cmd.AddValue("mgtExternalIdleTeardownSeconds",
                 "External MR idle teardown timeout after last destination unique receive",
                 mgtExternalIdleTeardownSeconds);
    cmd.AddValue("mgtExternalBusinessId",
                 "Synthetic business id reserved for external MR flow context",
                 mgtExternalBusinessId);
    cmd.AddValue("mgtExternalFlowId",
                 "Synthetic FlowId reserved for external MR data plane",
                 mgtExternalFlowId);
    cmd.AddValue("mgtExternalSessionId",
                 "Synthetic RSVP base session id reserved for external MR flow",
                 mgtExternalSessionId);
    cmd.AddValue("mgtExternalMrGroupId",
                 "Synthetic MR group id reserved for external MR flow",
                 mgtExternalMrGroupId);
    cmd.AddValue("mgtExternalDataPort",
                 "UDP data port reserved for external MR receiver",
                 mgtExternalDataPort);
    cmd.AddValue("mgtExternalControlPort",
                 "RSVP control port reserved for external MR session",
                 mgtExternalControlPort);
    cmd.AddValue("mgtExternalMrPathCount",
                 "Requested MR path count reserved for external MR flow",
                 mgtExternalMrPathCount);
    cmd.AddValue("mgtExternalReservedBandwidthKbps",
                 "Reserved bandwidth for future external MR RSVP session in Kbps",
                 mgtExternalReservedBandwidthKbps);
    cmd.AddValue("mgtExternalQueueMaxPackets",
                 "Maximum queued external raw packets before future MR session is active",
                 mgtExternalQueueMaxPackets);
    cmd.AddValue("mgtExternalEgressSrcIp",
                 "Source IPv4 address reserved for future external egress packets",
                 mgtExternalEgressSrcIp);
    cmd.AddValue("mgtExternalEgressDstIp",
                 "Destination IPv4 address reserved for future external egress packets",
                 mgtExternalEgressDstIp);
    cmd.AddValue("mgtExternalEgressSrcPort",
                 "Source UDP port for future external egress; 0 means original UDP dstPort",
                 mgtExternalEgressSrcPort);
    cmd.AddValue("mgtExternalEgressDstPort",
                 "Destination UDP port for future external egress; 0 means original UDP srcPort",
                 mgtExternalEgressDstPort);
    cmd.AddValue("mgtExternalEgressDstMac",
                 "Destination MAC address reserved for future external egress",
                 mgtExternalEgressDstMac);
    cmd.AddValue("mgtEnableExternalEmuMrUserInput",
                 "Enable the second external EMU MR-RSVP flow from the same source DGM satellite to a user node",
                 mgtEnableExternalEmuMrUserInput);
    cmd.AddValue("mgtExternalUserIngressDeviceName",
                 "Ingress Emu device name for the external user-side MR flow",
                 mgtExternalUserIngressDeviceName);
    cmd.AddValue("mgtExternalUserEgressDeviceName",
                 "Egress Emu device name for the external user-side MR flow",
                 mgtExternalUserEgressDeviceName);
    cmd.AddValue("mgtExternalUserIngressMac",
                 "Fixed MAC address for the external user-side ingress EmuFdNetDevice",
                 mgtExternalUserIngressMac);
    cmd.AddValue("mgtExternalUserDestinationUserIndex",
                 "Destination user index for the second external MR flow",
                 mgtExternalUserDestinationUserIndex);
    cmd.AddValue("mgtExternalUserIngressUdpDstPort",
                 "UDP destination port accepted by the second external user-side MR ingress",
                 mgtExternalUserIngressUdpDstPort);
    cmd.AddValue("mgtExternalUserIngressMaxFrameBytes",
                 "Maximum external user-side ingress frame size in bytes",
                 mgtExternalUserIngressMaxFrameBytes);
    cmd.AddValue("mgtExternalUserQueueMaxPackets",
                 "Maximum queued packets for the second external user-side MR flow",
                 mgtExternalUserQueueMaxPackets);
    cmd.AddValue("mgtExternalUserBusinessId",
                 "Synthetic business id for the second external user-side MR flow",
                 mgtExternalUserBusinessId);
    cmd.AddValue("mgtExternalUserFlowId",
                 "Synthetic base FlowId for the second external user-side MR flow",
                 mgtExternalUserFlowId);
    cmd.AddValue("mgtExternalUserSessionId",
                 "Synthetic RSVP base session id for the second external user-side MR flow",
                 mgtExternalUserSessionId);
    cmd.AddValue("mgtExternalUserMrGroupId",
                 "Synthetic MR group id for the second external user-side MR flow",
                 mgtExternalUserMrGroupId);
    cmd.AddValue("mgtExternalUserDataPort",
                 "UDP data port for the second external user-side MR receiver",
                 mgtExternalUserDataPort);
    cmd.AddValue("mgtExternalUserControlPort",
                 "RSVP control port for the second external user-side MR session",
                 mgtExternalUserControlPort);
    cmd.AddValue("mgtExternalUserMrPathCount",
                 "Requested MR path count for the second external user-side MR flow",
                 mgtExternalUserMrPathCount);
    cmd.AddValue("mgtExternalUserReservedBandwidthKbps",
                 "Reserved bandwidth for the second external user-side MR RSVP session in Kbps",
                 mgtExternalUserReservedBandwidthKbps);
    cmd.AddValue("mgtExternalUserEgressSrcIp",
                 "Source IPv4 address for the second external user-side egress packets",
                 mgtExternalUserEgressSrcIp);
    cmd.AddValue("mgtExternalUserEgressDstIp",
                 "Destination IPv4 address for the second external user-side egress packets",
                 mgtExternalUserEgressDstIp);
    cmd.AddValue("mgtExternalUserEgressSrcPort",
                 "Source UDP port for the second external user-side egress; 0 means original UDP dstPort",
                 mgtExternalUserEgressSrcPort);
    cmd.AddValue("mgtExternalUserEgressDstPort",
                 "Destination UDP port for the second external user-side egress; 0 means original UDP srcPort",
                 mgtExternalUserEgressDstPort);
    cmd.AddValue("mgtExternalUserEgressDstMac",
                 "Destination MAC address for the second external user-side egress",
                 mgtExternalUserEgressDstMac);
    cmd.AddValue("mgtLogLevel",
                 "MGT console log level: summary, normal, or debug",
                 mgtLogLevelText);
    cmd.AddValue("mgtDropLogInterval",
                 "Repeated external-drop summary interval; 0 disables repeated-drop summaries",
                 mgtDropLogInterval);

    cmd.AddValue("dynamicMetricSampleWindowSeconds",
                 "Window seconds for directed ISL metric sampling",
                 dynamicMetricSampleWindowSeconds);
    cmd.AddValue("ospfMetricBandwidthSensitivityScale",
                 "Scale factor applied to bandwidth penalty in dynamic OSPF metric preview",
                 ospfMetricBandwidthSensitivityScale);
    cmd.AddValue("ospfMetricChangeHysteresisRatio",
                 "Relative hysteresis threshold for accepting dynamic metric changes",
                 ospfMetricChangeHysteresisRatio);
    cmd.AddValue("ospfMetricChangeHysteresisAbsolute",
                 "Absolute hysteresis threshold for accepting dynamic metric changes",
                 ospfMetricChangeHysteresisAbsolute);
    cmd.AddValue("ospfCrossConstellationMetricPenalty",
                 "Extra OSPF metric penalty added to each TX-YG cross-constellation satellite link; 0 disables the penalty",
                 ospfCrossConstellationMetricPenalty);
    cmd.AddValue("keepOspfAliveDuringBusiness",
                 "Keep OSPF apps running during the whole business stage",
                 keepOspfAliveDuringBusiness);
    cmd.AddValue("enableMrRsvp",
                 "Enable MR-RSVP protocol for high priority traffic. true: install RsvpApp/MR路径s/QoS; false: keep OSPF and only use RsvpTaggedUdpClient/RsvpMrUdpReceiver for high priority data",
                 enableMrRsvp);
    cmd.AddValue("allowTopologyFallbackMrPaths",
                 "Allow provider/local topology fallback paths to enter real MR-RSVP data plane. Default false keeps them as diagnostics only",
                 allowTopologyFallbackMrPaths);
    cmd.AddValue("mrRsvpStartTime",
                 "MR-RSVP install/start time; must be later than OSPF warmup",
                 mrRsvpStartTime);
    cmd.AddValue("mrRsvpStopTime",
                 "MR-RSVP stop time; negative means business end",
                 mrRsvpStopTime);
    cmd.AddValue("mrRsvpPathCount", "Requested MR-RSVP path count", mrRsvpPathCount);
    cmd.AddValue("businessTrafficStartSeconds",
                 "普通业务和高优先级业务统一发包开始时间；<0 表示 businessStartOffsetSeconds",
                 g_businessTrafficStartSeconds);
    cmd.AddValue("highPriorityTrafficRateKbps",
                 "高优先级业务固定发送/预留速率 highPriorityTrafficRateKbps，单位Kbps；默认100000Kbps=100Mbps",
                 highPriorityRsvpBandwidthKbps);
    cmd.AddValue("highPriorityPacketSizeBytes",
                 "高优先级业务包长 highPriorityPacketSizeBytes，单位Byte；默认1000Byte",
                 g_highPriorityPacketSizeBytes);
    cmd.AddValue("highPriorityTaskSliceSizeBytes",
                 "DEPRECATED alias: 等同于 highPriorityPacketSizeBytes；固定速率模型不再使用任务切片概念",
                 g_highPriorityPacketSizeBytes);
    cmd.AddValue("highPriorityRsvpBandwidthKbps",
                 "高优先级业务发送/预留速率别名，等同于 highPriorityTrafficRateKbps，单位Kbps",
                 highPriorityRsvpBandwidthKbps);
    cmd.AddValue("highPriorityTaskBandwidthKbps",
                 "高优先级业务发送/预留速率别名，等同于 highPriorityTrafficRateKbps，单位Kbps",
                 highPriorityRsvpBandwidthKbps);
    cmd.AddValue("highPriorityRsvpReceiverDrainSeconds",
                 "高优先级MR-RSVP接收端额外保留时间 highPriorityRsvpReceiverDrainSeconds，单位秒，用于排空在途副本和设备层队列",
                 highPriorityRsvpReceiverDrainSeconds);
    cmd.AddValue("highPriorityRsvpSessionBase",
                 "Base RSVP session id for high priority MR-RSVP flows",
                 highPriorityRsvpSessionBase);
    cmd.AddValue("highPriorityRsvpControlPortBase",
                 "Base control UDP port for high priority MR-RSVP flows",
                 highPriorityRsvpControlPortBase);
    cmd.AddValue("highPriorityRsvpDataPortBase",
                 "Base data receiver UDP port for high priority MR-RSVP flows",
                 highPriorityRsvpDataPortBase);
    cmd.AddValue("highPriorityRsvpGroupBase",
                 "Base MR-RSVP group id for high priority flows",
                 highPriorityRsvpGroupBase);
    cmd.AddValue("highPriorityRsvpPacketSizeBytes",
                 "兼容旧参数名：等同于 highPriorityPacketSizeBytes，单位Byte",
                 g_highPriorityPacketSizeBytes);
    cmd.AddValue("simulateEndSeconds",
                 "业务阶段持续时间 simulate_end，单位秒；小于0表示使用配置文件中的simulate_end",
                 simulateEndOverrideSeconds);

    // [SCHEDULED-LINK-FAILURE] 命令行控制是否启用周期概率断链、断链概率与周期窗口。
    cmd.AddValue("enableScheduledLinkFailure",
                 "Enable periodic probabilistic ISL link failure and recovery",
                 enableScheduledLinkFailure);
    cmd.AddValue("failureProbability",
                 "Uniform probability in [0,1] that each ISL link is selected for outage; GSL visibility is controlled separately and GNLink is not affected",
                 failureProbability);
    cmd.AddValue("failurePeriodSeconds",
                 "Periodic outage cycle length in seconds",
                 failurePeriodSeconds);
    cmd.AddValue("failureStartSeconds",
                 "Periodic outage start time in seconds; negative means business start",
                 failureStartSeconds);
    cmd.AddValue("failureStopSeconds",
                 "Periodic outage stop time in seconds; negative means business stop",
                 failureStopSeconds);
    cmd.AddValue("enableTargetedLinkFailure",
                 "Enable single targeted ISL link failure in this scenario; when true, random failureProbability scheduling is disabled",
                 enableTargetedLinkFailure);
    cmd.AddValue("targetFailureSrcNodeId",
                 "Source node id of the directed ISL to target; default breaks high-priority primary first hop 158->143",
                 targetFailureSrcNodeId);
    cmd.AddValue("targetFailureDstNodeId",
                 "Destination node id of the directed ISL to target; default breaks high-priority primary first hop 158->143",
                 targetFailureDstNodeId);
    cmd.AddValue("targetFailureDownSeconds",
                 "Simulation time in seconds when the targeted ISL is brought down",
                 targetFailureDownSeconds);
    cmd.AddValue("targetFailureUpSeconds",
                 "Simulation time in seconds when the targeted ISL is restored",
                 targetFailureUpSeconds);
    // [GSL-VISIBILITY] 命令行控制 GSL 可见性检查
    cmd.AddValue("enableScheduledGslVisibility",
                 "Enable periodic GSL visibility check based on elevation/distance",
                 enableScheduledGslVisibility);
    cmd.AddValue("gslVisibilityPeriodSeconds",
                 "GSL visibility check period in seconds",
                 gslVisibilityPeriodSeconds);
    cmd.AddValue("gslVisibilityStartSeconds",
                 "GSL visibility check start time; negative means business start",
                 gslVisibilityStartSeconds);
    cmd.AddValue("gslVisibilityStopSeconds",
                 "GSL visibility check stop time; negative means business stop",
                 gslVisibilityStopSeconds);
    cmd.AddValue("enableLinkEventDrivenFlowtableRefresh",
                 "Refresh business flowtables only after link-state events and post-convergence",
                 enableLinkEventDrivenFlowtableRefresh);
    cmd.AddValue("ospfConvergenceProbeIntervalSeconds",
                 "Sampling interval for OSPF convergence detection after a link-state event",
                 ospfConvergenceProbeIntervalSeconds);
    cmd.AddValue("ospfConvergenceStableSamples",
                 "Required consecutive identical OSPF samples before treating as converged",
                 ospfConvergenceStableSamples);
    cmd.AddValue("ospfConvergenceTimeoutSeconds",
                 "Maximum wait time for OSPF convergence after a link-state event",
                 ospfConvergenceTimeoutSeconds);
    bool enableLiveOspfMetricUpdateProbe = false;
    cmd.AddValue("enableLiveOspfMetricUpdateProbe",
                 "Enable live OSPF metric update probe during business phase",
                 enableLiveOspfMetricUpdateProbe);
    double liveOspfMetricProbeSettleSeconds = 5.0;
    cmd.AddValue("liveOspfMetricProbeSettleSeconds",
                 "Settle seconds after metric update before checking ExportRoutes",
                 liveOspfMetricProbeSettleSeconds);
    double liveOspfMetricProbeWindowSeconds = 10.0;
    cmd.AddValue("liveOspfMetricProbeWindowSeconds",
                 "Window seconds for collecting ISL bandwidth statistics",
                 liveOspfMetricProbeWindowSeconds);
    cmd.Parse(argc, argv);

    EnableMgtConciseConsoleOutput();

    g_mgtLogLevel = ParseMgtLogLevelText(mgtLogLevelText);
    g_mgtDropLogInterval = mgtDropLogInterval;
    const ExternalMgtDestinationType parsedMgtExternalDestinationType =
        ParseExternalMgtDestinationType(mgtExternalDestinationType);
    std::cout << "[MGT日志配置] 日志等级=" << MgtLogLevelToText(g_mgtLogLevel)
              << " 重复丢弃汇总间隔=" << g_mgtDropLogInterval
              << "（0表示关闭重复丢弃汇总）" << std::endl;

    if (!IsValidMac48Text(mgtExternalIngressMac))
    {
        NS_FATAL_ERROR("外部MGT ingress MAC参数非法：mgtExternalIngressMac="
                       << mgtExternalIngressMac
                       << "，必须为 xx:xx:xx:xx:xx:xx 格式的48位十六进制MAC地址");
    }
    const Mac48Address parsedMgtExternalIngressMac(mgtExternalIngressMac.c_str());
    (void)parsedMgtExternalIngressMac;
    if (!IsValidMac48Text(mgtExternalUserIngressMac))
    {
        NS_FATAL_ERROR("外部MGT用户流 ingress MAC参数非法：mgtExternalUserIngressMac="
                       << mgtExternalUserIngressMac
                       << "，必须为 xx:xx:xx:xx:xx:xx 格式的48位十六进制MAC地址");
    }
    const Mac48Address parsedMgtExternalUserIngressMac(mgtExternalUserIngressMac.c_str());
    (void)parsedMgtExternalUserIngressMac;

    std::cout << "[MGT外部配置] 外部EMU-MR输入=" << (mgtEnableExternalEmuMrInput ? "启用" : "关闭")
              << " 源DGM卫星内部编号=" << mgtExternalSourceSatelliteNodeId
              << " 目的类型=" << ExternalMgtDestinationTypeToChinese(parsedMgtExternalDestinationType)
              << " 目的类型参数=" << ExternalMgtDestinationTypeToText(parsedMgtExternalDestinationType)
              << " 目标地面站索引=" << mgtExternalDestinationGatewayIndex
              << " 目标用户索引=" << mgtExternalDestinationUserIndex
              << " 安装时刻=" << mgtExternalInstallTimeSeconds << "s"
              << " 空闲拆链超时=" << mgtExternalIdleTeardownSeconds << "s"
              << std::endl;
    std::cout << "[MGT外部配置] 入口网卡=" << mgtExternalIngressDeviceName
              << " 出口网卡=" << mgtExternalEgressDeviceName
              << " 入口MAC=" << mgtExternalIngressMac
              << " 入口UDP目的端口=" << mgtExternalIngressUdpDstPort
              << " 入口最大帧长=" << mgtExternalIngressMaxFrameBytes << "B"
              << " 排队上限=" << mgtExternalQueueMaxPackets << "包"
              << std::endl;
    std::cout << "[MGT外部配置] 业务ID=" << mgtExternalBusinessId
              << " 基础流ID=" << mgtExternalFlowId
              << " RSVP会话ID=" << mgtExternalSessionId
              << " MR组ID=" << mgtExternalMrGroupId
              << " 控制端口=" << mgtExternalControlPort
              << " 数据端口=" << mgtExternalDataPort
              << " 请求路径数=" << mgtExternalMrPathCount
              << " 预留带宽=" << mgtExternalReservedBandwidthKbps << "Kbps"
              << std::endl;
    std::cout << "[MGT外部配置] 回发源IP=" << mgtExternalEgressSrcIp
              << " 回发目的IP=" << mgtExternalEgressDstIp
              << " 回发目的MAC=" << mgtExternalEgressDstMac
              << " 回发源端口覆盖=" << mgtExternalEgressSrcPort
              << " 回发目的端口覆盖=" << mgtExternalEgressDstPort
              << std::endl;
    std::cout << "[MGT外部用户流配置] 用户端外部EMU-MR输入="
              << (mgtEnableExternalEmuMrUserInput ? "启用" : "关闭")
              << " 共用源DGM卫星内部编号=" << mgtExternalSourceSatelliteNodeId
              << " 目标用户索引=" << mgtExternalUserDestinationUserIndex
              << " 入口网卡=" << mgtExternalUserIngressDeviceName
              << " 出口网卡=" << mgtExternalUserEgressDeviceName
              << " 入口MAC=" << mgtExternalUserIngressMac
              << " 入口UDP目的端口=" << mgtExternalUserIngressUdpDstPort
              << " 入口最大帧长=" << mgtExternalUserIngressMaxFrameBytes << "B"
              << " 排队上限=" << mgtExternalUserQueueMaxPackets << "包"
              << std::endl;
    std::cout << "[MGT外部用户流配置] 业务ID=" << mgtExternalUserBusinessId
              << " 基础流ID=" << mgtExternalUserFlowId
              << " RSVP会话ID=" << mgtExternalUserSessionId
              << " MR组ID=" << mgtExternalUserMrGroupId
              << " 控制端口=" << mgtExternalUserControlPort
              << " 数据端口=" << mgtExternalUserDataPort
              << " 请求路径数=" << mgtExternalUserMrPathCount
              << " 预留带宽=" << mgtExternalUserReservedBandwidthKbps << "Kbps"
              << " 回发源IP=" << mgtExternalUserEgressSrcIp
              << " 回发目的IP=" << mgtExternalUserEgressDstIp
              << " 回发目的MAC=" << mgtExternalUserEgressDstMac
              << std::endl;

    if (enableRealtime)
    {
        if (realtimeSynchronizationMode != "BestEffort" &&
            realtimeSynchronizationMode != "HardLimit")
        {
            NS_FATAL_ERROR("实时仿真参数非法：realtimeSynchronizationMode 必须为 BestEffort 或 HardLimit");
        }
        if (realtimeHardLimitMs <= 0.0)
        {
            NS_FATAL_ERROR("实时仿真参数非法：realtimeHardLimitMs 必须大于0");
        }

        GlobalValue::Bind("SimulatorImplementationType",
                          StringValue("ns3::RealtimeSimulatorImpl"));
        Config::SetDefault("ns3::RealtimeSimulatorImpl::SynchronizationMode",
                           StringValue(realtimeSynchronizationMode));
        Config::SetDefault("ns3::RealtimeSimulatorImpl::HardLimit",
                           TimeValue(MilliSeconds(realtimeHardLimitMs)));
        std::cout << "[MGT实时仿真] 实时调度=启用"
                  << " 同步模式=" << realtimeSynchronizationMode
                  << " 硬限制=" << realtimeHardLimitMs << "ms"
                  << std::endl;
    }
    else
    {
        std::cout << "[MGT实时仿真] enableRealtime=false，使用NS-3默认离散事件调度器"
                  << std::endl;
    }

    std::cout << "[MGT实时输入] 外部包输入骨架=" << (mgtEnableExternalPacketInput ? "启用" : "关闭")
              << " 绑定地址=" << mgtBindAddress
              << " 监听端口=" << mgtListenPort
              << " UDP数据端口基值=" << mgtUdpPortBase
              << " 控制端口基值=" << mgtControlPortBase
              << std::endl;
    if (mgtEnableExternalPacketInput)
    {
        std::cout << "[MGT实时输入] 外部包输入骨架已启用；不会生成内部业务流"
                  << std::endl;
    }
    // [MGT-NO-INTERNAL-TRAFFIC]
    // 本场景不再在仿真内部主动创建普通UDP或高优先级业务，
    // 因此已删除旧固定速率业务命令行入口；外部MR输入仍由MGT参数控制。
    if (ospfConvergenceProbeIntervalSeconds <= 0.0 ||
        ospfConvergenceTimeoutSeconds <= 0.0 ||
        ospfConvergenceStableSamples == 0)
    {
        NS_FATAL_ERROR("链路事件驱动流表刷新参数非法："
                       "ospfConvergenceProbeIntervalSeconds、ospfConvergenceTimeoutSeconds 必须大于0，"
                       "ospfConvergenceStableSamples 必须大于0");
    }
    if (failureProbability < 0.0 || failureProbability > 1.0)
    {
        NS_FATAL_ERROR("链路断开概率参数非法：failureProbability 必须在 [0,1] 范围内");
    }
    if (failurePeriodSeconds <= 0.0)
    {
        NS_FATAL_ERROR("链路断开周期参数非法：failurePeriodSeconds 必须大于0");
    }
    // [MGT-NO-INTERNAL-TRAFFIC]
    // 新MGT实时场景不再主动安装 MyUdpClient/MyUdpServer/RsvpTaggedUdpClient 等业务应用。
    // enableMrRsvp 只控制是否安装MR-RSVP/QoS/PQ基础能力，外部业务输入入口后续接入。
    keepOspfAliveDuringBusiness = true;

    if (mrRsvpPathCount == 0)
    {
        mrRsvpPathCount = 1;
    }
    if (mrRsvpPathCount > 3)
    {
        std::cout << "警告：MR-RSVP pathCount>3，已限制为3" << std::endl;
        mrRsvpPathCount = 3;
    }

    if (enableLiveOspfMetricUpdateProbe)
    {
        keepOspfAliveDuringBusiness = true;
        std::cout << "已启用实时OSPF度量更新探针：自动设置 keepOspfAliveDuringBusiness=true"
                  << std::endl;
    }
    if (!enableMrRsvp)
    {
        std::cout << "enableMrRsvp=false，MR-RSVP协议已关闭：OSPF仍保持启用；"
                  << "MGT实时场景不安装任何内部高优先级数据应用。"
                  << std::endl;
    }

    // Create results folder
    std::filesystem::path dirName = "results/multi_mr_rsvp-mgt";

    try
        {
        std::filesystem::create_directories (dirName);
        }
    catch (const std::filesystem::filesystem_error &e)
        {
        std::cerr << "错误：" << e.what () << std::endl;
        }
    CleanupStaleMrRsvpOutputFiles(dirName);
    std::cout << "[MGT实时仿真] 场景=multi_mr_rsvp_mgt"
              << " 内部业务流=关闭"
              << " 外部包输入骨架=" << (mgtEnableExternalPacketInput ? "启用" : "关闭")
              << std::endl;
    std::cout << "[链路故障作用范围] 随机故障概率仅作用于ISL；GSL可见性由独立周期机制控制；GNLink不受随机故障概率影响"
              << std::endl;
    std::cout << "[定向链路故障] 场景=multi_mr_rsvp_mgt"
              << " 启用=" << (enableTargetedLinkFailure ? "是" : "否")
              << " 目标链路=" << targetFailureSrcNodeId << "->" << targetFailureDstNodeId
              << " 断开时刻=" << targetFailureDownSeconds << "s"
              << " 恢复时刻=" << targetFailureUpSeconds << "s"
              << " 启用定向故障时跳过随机故障调度=是"
              << std::endl;

    // 1. 参数设置：本 multi_mr_rsvp 版本删除 Python/NOCC 路由流程，
    // 路由与高优先级保护均由 OSPF / MR-RSVP 完成；TSN + DGM 同时纳入 OSPF 拓扑。
    ConstellationConfig TSN;
    TSN.domainName = "TSN";
    TSN.tle = "TSN_TLE.txt";
    TSN.commParams.minElevation = 25.0;
    TSN.commParams.beamCount = 4;
    TSN.commParams.islRate = 10000000000ULL;  // 10Gbps
    TSN.commParams.beamCapacity = 500000000; // 500Mbps
    TSN.orbitNum = 8;
    TSN.orbitSat = 1;
    TSN.phaseFactor = 0;
    TSN.crossGateway.positions = {0, 1, 2, 3, 4, 5, 6, 7};
    TSN.crossGateway.bandwidths = {1000000000,
                                   1000000000,
                                   1000000000,
                                   1000000000,
                                   1000000000,
                                   1000000000,
                                   1000000000,
                                   1000000000};
    TSN.ISL_Inner_Orbit = true;
    TSN.ISL_Inter_Orbit = true;

    ConstellationConfig DGM;
    DGM.domainName = "DGM";
    DGM.tle = "DGM_300.txt";
    DGM.commParams.minElevation = 25.0;
    DGM.commParams.beamCount = 4;
    DGM.commParams.islRate = 300000000;      // 300Mbps
    DGM.commParams.beamCapacity = 500000000; // 500Mbps
    DGM.orbitNum = 20;
    DGM.orbitSat = 15;
    DGM.phaseFactor = 71;
    DGM.interOrbitLinkCount = 3;
    DGM.ISL_Inner_Orbit = true;
    DGM.ISL_Inter_Orbit = true;
    DGM.crossGateway.positions = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    DGM.crossGateway.bandwidths = {1000000000,
                                   1000000000,
                                   1000000000,
                                   1000000000,
                                   1000000000,
                                   1000000000,
                                   1000000000,
                                   1000000000,
                                   1000000000,
                                   1000000000,
                                   1000000000,
                                   1000000000};

    UserConfig user;
    user.communication.uplink = 500000000;   // int字段占位；真实TSN-User链路速率通过tsnUserGslRate=5Gbps设置
    user.communication.downlink = 500000000; // int字段占位；真实TSN-User链路速率通过tsnUserGslRate=5Gbps设置
    user.communication.minElevation = 10.0;
    user.communication.maxElevation = 90.0;
    user.communication.interferenceGEO = 0.0;
    user.distribution.rangeMin = 0;
    user.distribution.rangeMax = 100;
    user.distribution.minLongitude = -180.0;
    user.distribution.maxLongitude = 180.0;
    user.distribution.minLatitude = -60.0;
    user.distribution.maxLatitude = 60.0;
    user.LoadUserLocations("users_for_DGM.txt");

    GatewayConfig gateway;
    gateway.uplink = 5000000000;   // 5Gbps for TX satellite-to-gateway GSL (YG links overridden by ConfigureDgmGatewayGslRates)
    gateway.downlink = 5000000000; // 5Gbps for TX gateway-to-satellite GSL (YG links overridden by ConfigureDgmGatewayGslRates)
    gateway.minElevation = 10.0;
    gateway.maxElevation = 90.0;
    // Coordinates are aligned with scratch/config_DGM300.json gateway.positions.
    // Format: {longitude, latitude, altitude}.
    std::vector<Coordinate3D> gatewayCoords = {
        {110.35, 20.02, 14},
        {130.32, 46.80, 83},
        {115.90, 39.00, 20},
        {121.47, 31.23, 4},
        {86.15, 41.77, 930},
        {108.95, 34.90, 743}};

    Vector nocc_location(121, 31, 2.1);
    BusinessConfig business;
    business.type = 0;
    business.ratio = 0.2;
    business.qos.maxDelay = 100;
    business.qos.maxJitter = 20;
    business.qos.lossRate = 0.01;

    uint32_t slot_duration = 20000;
    uint32_t slot_time = 2;
    double simulate_end = 100.0;
    algo_type = "Dijkstra";
    numBusinesses = 0;

    if (simulateEndOverrideSeconds >= 0.0)
    {
        std::cout << "仿真业务阶段时长覆盖：默认业务阶段时长 simulate_end=" << simulate_end
                  << "，命令行覆盖业务阶段时长 simulateEndOverrideSeconds="
                  << simulateEndOverrideSeconds << std::endl;
        simulate_end = simulateEndOverrideSeconds;
    }

    orbitNum = DGM.orbitNum;
    orbitSat = DGM.orbitSat;
    phaseFactor = DGM.phaseFactor;
    interOrbitLinkCount = static_cast<int>(DGM.interOrbitLinkCount);

    std::vector<ConstellationConfig> constellations;
    constellations.push_back(TSN);
    constellations.push_back(DGM);

    PosList gatewayPosList;
    std::ostringstream gatewayCoordSummary;
    for (uint32_t gatewayIndex = 0; gatewayIndex < gatewayCoords.size(); ++gatewayIndex)
    {
        const auto& coord = gatewayCoords[gatewayIndex];
        if (gatewayIndex != 0)
        {
            gatewayCoordSummary << "; ";
        }
        gatewayCoordSummary << gatewayIndex << ":经度" << coord.lon
                            << ",纬度" << coord.lat
                            << ",高度" << coord.height << "m";
        gatewayPosList.emplace_back(coord.lon, coord.lat, coord.height);
    }
    std::cout << "[地面站配置] 数量=" << gatewayCoords.size()
              << " 来源=scratch/config_DGM300.json gateway.positions"
              << " 坐标列表=" << gatewayCoordSummary.str()
              << std::endl;

    std::cout << "开始创建 TSN + DGM 多星座仿真节点..." << std::endl;

    SatelliteManagerHelper satMgr_TSN;
    NodeContainer satellites_TSN = satMgr_TSN.GenerateSat(TSN.tle);
    satMgr_TSN.AssignSystemId(satellites_TSN, TSN.orbitNum, TSN.orbitSat, 1);

    SatelliteManagerHelper satMgr_DGM;
    NodeContainer satellites_DGM = satMgr_DGM.GenerateSat(DGM.tle);
    satMgr_DGM.AssignSystemId(satellites_DGM, DGM.orbitNum, DGM.orbitSat, 1);

    NodeContainer satellites;
    satellites.Add(satellites_TSN);
    satellites.Add(satellites_DGM);

    NodeContainer tsnSatellitesHaveGsl;
    tsnSatellitesHaveGsl.Add(satellites_TSN);
    NodeContainer dgmSatellitesHaveGsl;
    dgmSatellitesHaveGsl.Add(satellites_DGM);
    NodeContainer emptyUsersForDgmAccess;

    UserManagerHelper userMgr;
    NoccManagerHelper noccMgr;
    noccMgr.SetUnifiedUpdateDelay(Seconds(unifiedUpdateDelay));

    if (user.userPositions.empty())
    {
        user.LoadUserLocations("users_for_DGM.txt");
    }
    userMgr.SetUserDistribution(user.totalUser, uniform);
    userMgr.SetUserPosList(user.userPositions);
    userMgr.SetGate(static_cast<uint32_t>(gatewayPosList.size()), gatewayPosList);
    if (gateway.uplink <= 0 || gateway.downlink <= 0 || user.communication.uplink <= 0)
    {
        NS_FATAL_ERROR("构造DataRate前GSL/User链路速率必须为正："
                       << "gateway.uplink=" << gateway.uplink
                       << ", gateway.downlink=" << gateway.downlink
                       << ", user.uplink=" << user.communication.uplink);
    }
    userMgr.SetGatewayBps(DataRate(gateway.uplink), DataRate(gateway.downlink));
    const DataRate tsnUserGslRate("5Gbps");
    userMgr.SetUserLinkRate(tsnUserGslRate);
    std::cout << "[链路速率配置] YG-地面站GSL=500Mbps (overridden from gateway default)"
              << " TX-地面站GSL=" << DataRate(gateway.uplink)
              << " TX-用户GSL=" << tsnUserGslRate
              << " YG星间链路=" << DataRate(DGM.commParams.islRate)
              << " TX星间链路=" << DataRate(TSN.commParams.islRate)
              << " TX-YG跨星座链路=" << DataRate("300Mbps")
              << std::endl;
    NodeContainer users = userMgr.GenerateUser();
    NodeContainer gateways = userMgr.GenerateGateway();
    NodeContainer nocc = userMgr.GenerateNOCC(nocc_location.x, nocc_location.y, nocc_location.z);
    RegisterMgtConciseNodeLabels(satellites_TSN, satellites_DGM, users, gateways);

    NodeContainer allNodes;
    allNodes.Add(satellites);
    allNodes.Add(users);
    allNodes.Add(gateways);
    allNodes.Add(nocc);

    std::cout << "TX星座初始化完成，包含 " << satellites_TSN.GetN() << " 颗卫星" << std::endl;
    std::cout << "YG星座初始化完成，包含 " << satellites_DGM.GetN() << " 颗卫星" << std::endl;
    std::cout << "多星座卫星总数 satellites.GetN()=" << satellites.GetN()
              << "，用户数 users.GetN()=" << users.GetN()
              << "，信关站数 gateways.GetN()=" << gateways.GetN() << std::endl;
    WriteScenarioScaleSummary(dirName / "scenario_scale_summary.txt",
                              satellites_DGM.GetN(),
                              satellites_TSN.GetN(),
                              gateways.GetN(),
                              users.GetN());

    // 4. 创建仿真链路并分配 IP。删除 Python/NOCC 路由流程后，NOCC 节点仅作为拓扑兼容节点保留，
    // 不再向 Python 发送图和业务，也不再等待 Python 回传路径。
    NetDeviceContainer gslTsn =
        userMgr.GenerateGSLLink(tsnSatellitesHaveGsl, users, gateways);
    NetDeviceContainer gslDgm =
        userMgr.GenerateGSLLink(dgmSatellitesHaveGsl, emptyUsersForDgmAccess, gateways);
    NetDeviceContainer gsl;
    gsl.Add(gslTsn);
    gsl.Add(gslDgm);
    std::cout << "[GSL接入范围] TSN satellites connect to users and gateways; "
              << "DGM satellites connect to gateways only. "
              << "tsnGslDevices=" << gslTsn.GetN()
              << " dgmGslDevices=" << gslDgm.GetN()
              << " mergedGslDevices=" << gsl.GetN() << std::endl;

    const DgmGatewayGslRateFixSummary dgmGatewayGslRateFixSummary =
        ConfigureDgmGatewayGslRates(gsl,
                                    satellites_TSN.GetN(),
                                    satellites_DGM.GetN(),
                                    users.GetN(),
                                    gateways.GetN(),
                                    DataRate("500Mbps"));
    std::cout << "[DGM-Gateway对地链路] configuredRate=500Mbps"
              << " dgmSatelliteGatewayEndpointCount="
              << dgmGatewayGslRateFixSummary.dgmSatelliteGatewayEndpointCount
              << " gatewayEndpointCount=" << dgmGatewayGslRateFixSummary.gatewayEndpointCount
              << " unresolvedEndpointCount="
              << dgmGatewayGslRateFixSummary.unresolvedEndpointCount
              << " splitGslLayout=TSN(users+gateways),DGM(gatewaysOnly)"
              << " unchanged=TSN_User_GSL,GNLink,ISL,business_rates" << std::endl;
    {
        constexpr uint32_t kGslPortsPerSatellite = 6;
        const uint32_t tsnGatewayGslBaseIndex =
            satellites_TSN.GetN() * kGslPortsPerSatellite + users.GetN();
        const uint32_t dgmGslBaseIndex =
            satellites_TSN.GetN() * kGslPortsPerSatellite + users.GetN() + gateways.GetN();
        const uint32_t dgmGatewayGslBaseIndex =
            dgmGslBaseIndex + satellites_DGM.GetN() * kGslPortsPerSatellite;
        std::cout << "[DGM-Gateway对地链路] 验证GSL gateway端设备速率 gatewayCount="
                  << gateways.GetN()
                  << " tsnGatewayGslBaseIndex=" << tsnGatewayGslBaseIndex
                  << " dgmGatewayGslBaseIndex=" << dgmGatewayGslBaseIndex
                  << std::endl;
        for (uint32_t gatewayIndex = 0; gatewayIndex < gateways.GetN(); ++gatewayIndex)
        {
            const uint32_t devIndex = dgmGatewayGslBaseIndex + gatewayIndex;
            Ptr<GSLNetDevice> gatewayGslDevice =
                devIndex < gsl.GetN() ? DynamicCast<GSLNetDevice>(gsl.Get(devIndex)) : nullptr;
            if (!gatewayGslDevice)
            {
                std::cout << "[DGM-Gateway对地链路] gatewayIndex=" << gatewayIndex
                          << " gslDeviceIndex=" << devIndex
                          << " actualDataRate=unresolved"
                          << std::endl;
                continue;
            }
            std::cout << "[DGM-Gateway对地链路] gatewayIndex=" << gatewayIndex
                      << " gslDeviceIndex=" << devIndex
                      << " actualDataRate=" << gatewayGslDevice->GetDataRate()
                      << " bitRate=" << gatewayGslDevice->GetDataRate().GetBitRate()
                      << std::endl;
        }
    }
    NetDeviceContainer gnl = userMgr.GenerateGNLink(gateways, nocc);
    NetDeviceContainer isl_TSN = satMgr_TSN.GenerateLink(satellites_TSN, TSN);
    NetDeviceContainer isl_DGM = satMgr_DGM.GenerateLink(satellites_DGM, DGM);

    // 新增 TX-YG 跨星座 ISL，使两个星座在 OSPF 控制平面中形成连通图。
    // 采用确定性锚点：每颗 TSN 卫星连接一颗 DGM 卫星，DGM 锚点均匀落在 DGM 星座中。
    PointToPointHelper crossConstellationP2p;
    crossConstellationP2p.SetDeviceAttribute("DataRate", DataRateValue(DataRate("300Mbps")));
    crossConstellationP2p.SetChannelAttribute("Delay", TimeValue(MilliSeconds(10)));
    NetDeviceContainer isl_TSN_DGM;
    const uint32_t crossLinkCount =
        std::min<uint32_t>(satellites_TSN.GetN(), satellites_DGM.GetN());
    std::ostringstream crossLinkSummary;
    std::ostringstream conciseCrossLinkSummary;
    for (uint32_t linkIndex = 0; linkIndex < crossLinkCount; ++linkIndex)
    {
        const uint32_t dgmIndex =
            crossLinkCount <= 1
                ? 0u
                : static_cast<uint32_t>(
                      std::llround(static_cast<double>(linkIndex) *
                                   static_cast<double>(satellites_DGM.GetN() - 1) /
                                   static_cast<double>(crossLinkCount - 1)));
        NodeContainer pair;
        pair.Add(satellites_TSN.Get(linkIndex));
        pair.Add(satellites_DGM.Get(dgmIndex));
        isl_TSN_DGM.Add(crossConstellationP2p.Install(pair));
        if (linkIndex != 0)
        {
            crossLinkSummary << "; ";
        }
        crossLinkSummary << linkIndex << ":TX节点" << satellites_TSN.Get(linkIndex)->GetId()
                         << "->YG节点" << satellites_DGM.Get(dgmIndex)->GetId()
                         << "(YG本地索引" << dgmIndex << ")";
        if (conciseCrossLinkSummary.tellp() > 0)
        {
            conciseCrossLinkSummary << "; ";
        }
        conciseCrossLinkSummary << "TX-" << linkIndex << "->YG-" << dgmIndex;
    }
    std::cout << "[TX-YG跨星座链路] 已安装数量=" << crossLinkCount
              << " 链路列表=" << crossLinkSummary.str()
              << std::endl;

    NetDeviceContainer isl;
    isl.Add(isl_TSN);
    isl.Add(isl_DGM);
    isl.Add(isl_TSN_DGM);

    NetDeviceContainer sgw_DGM = satMgr_DGM.GenerateSGW(satellites_DGM, DGM.crossGateway);
    NetDeviceContainer sgw;
    sgw.Add(sgw_DGM);

    PrintMgtTopologyInitSummary(TSN,
                                DGM,
                                satellites_TSN.GetN(),
                                satellites_DGM.GetN(),
                                gateways.GetN(),
                                users.GetN(),
                                crossLinkCount,
                                conciseCrossLinkSummary.str());

    Ipv4AddressHelper address;
    address.SetBase("10.1.0.0", "255.255.0.0");
    Ipv4InterfaceContainer gslIf = userMgr.AssignGSLIp(gsl, address);

    g_preferredGroundDestinationIpv4.clear();
    {
        constexpr uint32_t kGslPortsPerSatellite = 6;
        const uint32_t tsnGatewayGslBaseIndex =
            satellites_TSN.GetN() * kGslPortsPerSatellite + users.GetN();
        const uint32_t dgmGslBaseIndex =
            tsnGatewayGslBaseIndex + gateways.GetN();
        const uint32_t dgmGatewayGslBaseIndex =
            dgmGslBaseIndex + satellites_DGM.GetN() * kGslPortsPerSatellite;

        uint32_t gatewayOverrideCount = 0;
        uint32_t gatewayOverrideFailedCount = 0;
        std::ostringstream gatewayPreferredIpSummary;
        for (uint32_t gatewayIndex = 0; gatewayIndex < gateways.GetN(); ++gatewayIndex)
        {
            Ptr<Node> gatewayNode = gateways.Get(gatewayIndex);
            Ptr<NetDevice> dgmGatewayDevice =
                (dgmGatewayGslBaseIndex + gatewayIndex < gsl.GetN())
                    ? gsl.Get(dgmGatewayGslBaseIndex + gatewayIndex)
                    : nullptr;

            Ipv4Address dgmFacingGatewayIp;
            if (GetIpv4AddressForDevice(gatewayNode, dgmGatewayDevice, dgmFacingGatewayIp))
            {
                g_preferredGroundDestinationIpv4[gatewayNode->GetId()] = dgmFacingGatewayIp;
                ++gatewayOverrideCount;
                if (gatewayPreferredIpSummary.tellp() > 0)
                {
                    gatewayPreferredIpSummary << "; ";
                }
                gatewayPreferredIpSummary << "地面站" << gatewayIndex
                                         << "(节点" << gatewayNode->GetId()
                                         << ",设备" << (dgmGatewayGslBaseIndex + gatewayIndex)
                                         << ")->" << dgmFacingGatewayIp;
            }
            else
            {
                ++gatewayOverrideFailedCount;
                if (gatewayPreferredIpSummary.tellp() > 0)
                {
                    gatewayPreferredIpSummary << "; ";
                }
                gatewayPreferredIpSummary << "地面站" << gatewayIndex
                                         << "(设备" << (dgmGatewayGslBaseIndex + gatewayIndex)
                                         << ")->失败";
            }
        }

        std::cout << "[GSL接入范围] 地面站DGM侧优选目的IP覆盖成功数=" << gatewayOverrideCount
                  << " 失败数=" << gatewayOverrideFailedCount
                  << " 列表=" << gatewayPreferredIpSummary.str()
                  << std::endl;
    }

    address.SetBase("100.1.0.0", "255.255.0.0");
    Ipv4InterfaceContainer gnlIf = userMgr.AssignGNLIp(gnl, address);
    address.SetBase("192.1.0.0", "255.255.0.0");
    Ipv4InterfaceContainer islIf_TSN = satMgr_TSN.AssignISLIP(isl_TSN, address);
    address.SetBase("192.2.0.0", "255.255.0.0");
    Ipv4InterfaceContainer islIf_DGM = satMgr_DGM.AssignISLIP(isl_DGM, address);
    address.SetBase("192.3.0.0", "255.255.0.0");
    Ipv4InterfaceContainer islIf_TSN_DGM = address.Assign(isl_TSN_DGM);
    (void)islIf_TSN_DGM;
    address.SetBase("200.1.0.0", "255.255.0.0");
    Ipv4InterfaceContainer sgwIf = satMgr_DGM.AssignISLIP(sgw, address);

    const uint32_t satelliteIndexCapacity = satellites.GetN();
    std::vector<std::map<Direction, uint32_t>> portMaps(satelliteIndexCapacity);
    auto copyPortMapsByNodeId = [&portMaps](const NodeContainer& sats,
                                             const std::vector<std::map<Direction, uint32_t>>& src) {
        const uint32_t limit = std::min<uint32_t>(sats.GetN(), static_cast<uint32_t>(src.size()));
        for (uint32_t i = 0; i < limit; ++i)
        {
            Ptr<Node> node = sats.Get(i);
            if (!node)
            {
                continue;
            }
            const uint32_t nodeId = node->GetId();
            if (nodeId >= portMaps.size())
            {
                continue;
            }
            portMaps[nodeId] = src[i];
        }
    };
    copyPortMapsByNodeId(satellites_TSN, satMgr_TSN.GetPortMaps());
    copyPortMapsByNodeId(satellites_DGM, satMgr_DGM.GetPortMaps());

    std::vector<std::unordered_map<uint32_t, uint32_t>> neighborPortMaps(satelliteIndexCapacity);
    auto copyNeighborPortMapsByNodeId = [&neighborPortMaps](
                                           const NodeContainer& sats,
                                           const std::vector<std::unordered_map<uint32_t, uint32_t>>& src) {
        const uint32_t limit = std::min<uint32_t>(sats.GetN(), static_cast<uint32_t>(src.size()));
        for (uint32_t i = 0; i < limit; ++i)
        {
            Ptr<Node> node = sats.Get(i);
            if (!node)
            {
                continue;
            }
            const uint32_t nodeId = node->GetId();
            if (nodeId >= neighborPortMaps.size())
            {
                continue;
            }
            neighborPortMaps[nodeId] = src[i];
        }
    };
    copyNeighborPortMapsByNodeId(satellites_TSN, satMgr_TSN.GetNeighborPortMaps());
    copyNeighborPortMapsByNodeId(satellites_DGM, satMgr_DGM.GetNeighborPortMaps());

    std::ofstream file1("portMaps.txt");
    for (size_t nodeId = 0; nodeId < portMaps.size(); ++nodeId)
    {
        const auto& portMap = portMaps[nodeId];
        file1 << "节点 " << nodeId << " PortMaps: ";
        for (const auto& [direction, port] : portMap)
        {
            file1 << direction << ":" << port << " ";
        }
        file1 << std::endl;
    }
    file1.close();

    std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac = userMgr.PopulateArpCaches(allNodes);

    // 5. 初始化 NOCC 兼容对象。这里仅保留拓扑兼容所需状态；
    // 后续路由完全依赖 OSPF 和 MR-RSVP，不再进行外部 Python 路径计算。
    noccMgr.SetMembers(constellations, ip2mac, slot_duration, slot_time);
    noccMgr.SetMembers(DGM.orbitNum, DGM.orbitSat, DGM.phaseFactor, ip2mac, slot_duration, slot_time);

    std::string algoForFile = (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
    std::string dataDir = "Statistics_874/data-" + std::to_string(numBusinesses);
    std::filesystem::create_directories(dataDir);
    std::string interactionFile = dataDir + "/simulation_algorithm_interaction_" +
                                  std::to_string(orbitNum) + "_" + std::to_string(orbitSat) +
                                  "_" + algoForFile + "_" + std::to_string(numBusinesses) + ".txt";
    noccMgr.SetInteractionOutputFile(interactionFile);
    std::ofstream interactionOut(interactionFile);
    if (interactionOut.is_open())
    {
        interactionOut << "=== 仿真与算法交互信息记录 ===" << std::endl;
        interactionOut << "说明: multi_mr_rsvp 已删除 Python/NOCC 路由流程，路由由 OSPF/MR-RSVP 负责。" << std::endl;
        interactionOut << "星座: TSN + DGM" << std::endl;
        interactionOut << "DGM参数: 轨道数=" << orbitNum << ", 每轨卫星数=" << orbitSat << std::endl;
        interactionOut << "算法类型字段保留为: " << algo_type << std::endl;
        interactionOut << "仿真总时长: " << simulate_end << "秒" << std::endl;
        interactionOut << "=================================" << std::endl;
        interactionOut.close();
    }

    noccMgr.SetNumbers(satellites.GetN(), users.GetN());
    noccMgr.SetportMaps(&portMaps);
    noccMgr.SetNeighborPortMaps(&neighborPortMaps);
    noccMgr.m_droppacketcount.resize(10000);
    noccMgr.SetAllNodes(allNodes);
    // OSPF先运行30s完成初始收敛，业务从31s开始发送。
    const double ospfWarmupSeconds = 30.0;
    const double businessStartOffsetSeconds = ospfWarmupSeconds + 1.0;

    // 高优先级 MR-RSVP 全局时间设置：业务模型现在按每条高优先级业务单独安装 RSVP session。
    if (mrRsvpStartTime < ospfWarmupSeconds)
    {
        std::cerr << "高优先级MR-RSVP启动时间 mrRsvpStartTime=" << mrRsvpStartTime
                  << " 早于OSPF预热结束时间 ospfWarmupSeconds=" << ospfWarmupSeconds
                  << "，自动调整为 " << ospfWarmupSeconds+1.0 << std::endl;
        mrRsvpStartTime = ospfWarmupSeconds + 1.0;
    }

    if (mrRsvpStopTime < 0)
    {
        mrRsvpStopTime = businessStartOffsetSeconds + std::max(1.0, simulate_end);
    }

    const bool routeExternalUserThroughMainRuntime =
        mgtEnableExternalEmuMrUserInput && !mgtEnableExternalEmuMrInput;

    ExternalEmuMrRuntime externalRuntime;
    externalRuntime.destinationType =
        routeExternalUserThroughMainRuntime ? ExternalMgtDestinationType::USER
                                            : parsedMgtExternalDestinationType;
    externalRuntime.destinationIndex =
        routeExternalUserThroughMainRuntime
            ? mgtExternalUserDestinationUserIndex
            : ((parsedMgtExternalDestinationType == ExternalMgtDestinationType::USER)
                   ? mgtExternalDestinationUserIndex
                   : mgtExternalDestinationGatewayIndex);
    externalRuntime.state = (mgtEnableExternalEmuMrInput || routeExternalUserThroughMainRuntime)
                                ? ExternalMrState::WAITING_INSTALL_TIME
                                : ExternalMrState::DISABLED;

    ExternalEmuMrRuntime externalUserRuntime;
    externalUserRuntime.destinationType = ExternalMgtDestinationType::USER;
    externalUserRuntime.destinationIndex = mgtExternalUserDestinationUserIndex;
    externalUserRuntime.state = mgtEnableExternalEmuMrUserInput
                                    ? ExternalMrState::WAITING_INSTALL_TIME
                                    : ExternalMrState::DISABLED;
    std::unordered_map<int, std::vector<int>> externalOspfBusinessPaths;
    ExternalMrBuildContext externalBuildContext;
    const double externalInstallTimeSeconds =
        ResolveExternalInstallTimeSeconds(mgtExternalInstallTimeSeconds,
                                          g_businessTrafficStartSeconds,
                                          businessStartOffsetSeconds);

    /******* MGT实时仿真：不创建内部业务 *******/
    BusinessManagerHelper bm;
    std::vector<BusinessExt> businessesExt;
    std::unordered_map<int, std::vector<int>> routingFilePaths;
    std::vector<std::pair<double, double>> businessWindows;
    MixedBusinessApps mixedApps;
    ApplicationContainer serverApps;
    ApplicationContainer clientApps;
    std::map<uint32_t, uint32_t> dropbusiness_map;

    const uint32_t satelliteCount = satellites.GetN();
    const uint32_t dgmSourceSatelliteCount = satellites_DGM.GetN();
    const uint32_t userCount = users.GetN();
    const uint32_t gatewayCount = gateways.GetN();
    simulate_end = std::max(1.0, simulate_end);

    if (satelliteCount == 0 || dgmSourceSatelliteCount == 0 || gatewayCount == 0)
    {
        std::cerr << "MGT实时仿真基础拓扑非法: 卫星数量 satelliteCount=" << satelliteCount
                  << " dgmSourceSatelliteCount=" << dgmSourceSatelliteCount
                  << " 信关站数量 gatewayCount=" << gatewayCount << std::endl;
        return 1;
    }

    if (mgtExternalSourceSatelliteNodeId >= satellites_DGM.GetN())
    {
        std::cerr << "[MGT外部MR][ERROR] reason=source_dgm_satellite_index_out_of_range"
                  << " sourceDgmSatelliteIndex=" << mgtExternalSourceSatelliteNodeId
                  << " dgmSatelliteCount=" << satellites_DGM.GetN()
                  << std::endl;
        return 1;
    }
    Ptr<Node> externalSourceDgmSatellite = satellites_DGM.Get(mgtExternalSourceSatelliteNodeId);
    externalRuntime.sourceSatelliteNode = externalSourceDgmSatellite;
    if (externalRuntime.destinationType == ExternalMgtDestinationType::USER)
    {
        if (externalRuntime.destinationIndex < users.GetN())
        {
            externalRuntime.destinationGatewayNode = users.Get(externalRuntime.destinationIndex);
        }
    }
    else if (externalRuntime.destinationIndex < gateways.GetN())
    {
        externalRuntime.destinationGatewayNode = gateways.Get(externalRuntime.destinationIndex);
    }
    externalRuntime.egressDstMac = routeExternalUserThroughMainRuntime
                                       ? Mac48Address(mgtExternalUserEgressDstMac.c_str())
                                       : Mac48Address(mgtExternalEgressDstMac.c_str());

    externalUserRuntime.sourceSatelliteNode = externalSourceDgmSatellite;
    if (mgtExternalUserDestinationUserIndex < users.GetN())
    {
        externalUserRuntime.destinationGatewayNode = users.Get(mgtExternalUserDestinationUserIndex);
    }
    externalUserRuntime.egressDstMac = Mac48Address(mgtExternalUserEgressDstMac.c_str());

    if (mgtEnableExternalEmuMrInput || routeExternalUserThroughMainRuntime)
    {
        if (!externalRuntime.sourceSatelliteNode)
        {
            std::cerr << "[MGT外部MR][ERROR] reason=source_satellite_node_unresolved"
                      << " sourceSatelliteNodeId=" << mgtExternalSourceSatelliteNodeId
                      << std::endl;
            return 1;
        }
        Ptr<Node> externalDestinationNode = GetExternalMgtDestinationNode(externalRuntime);
        if (!externalDestinationNode)
        {
            std::cerr << "[MGT外部MR][ERROR] reason=destination_node_unresolved"
                      << " destinationType=" << ExternalMgtDestinationTypeToText(parsedMgtExternalDestinationType)
                      << " destinationGatewayIndex=" << mgtExternalDestinationGatewayIndex
                      << " destinationUserIndex=" << mgtExternalDestinationUserIndex
                      << " gatewayCount=" << gateways.GetN()
                      << " userCount=" << users.GetN() << std::endl;
            return 1;
        }
        Ipv4Address externalRecommendedTargetIp;
        if (!GetPreferredDestinationIpv4(externalDestinationNode,
                                         externalRecommendedTargetIp))
        {
            std::cerr << "[MGT外部MR][ERROR] reason=preferred_destination_ip_unresolved"
                      << " destinationType=" << ExternalMgtDestinationTypeToText(parsedMgtExternalDestinationType)
                      << " destinationIndex=" << externalRuntime.destinationIndex
                      << " destinationNodeId="
                      << externalDestinationNode->GetId() << std::endl;
            return 1;
        }
        externalRuntime.recommendedTargetGroundIp = externalRecommendedTargetIp;

        std::cout << "[MGT外部MR] 推荐目标IP=" << externalRuntime.recommendedTargetGroundIp
                  << " 目的类型=" << GetExternalMgtDestinationLabel(externalRuntime)
                  << " 目的节点=" << externalDestinationNode->GetId()
                  << " 当前状态=" << ExternalMrStateToChinese(externalRuntime.state)
                  << std::endl;
    }

    if (mgtEnableExternalEmuMrUserInput)
    {
        if (!externalUserRuntime.sourceSatelliteNode)
        {
            std::cerr << "[MGT外部用户流][ERROR] reason=source_satellite_node_unresolved"
                      << " sourceSatelliteNodeId=" << mgtExternalSourceSatelliteNodeId
                      << std::endl;
            return 1;
        }
        Ptr<Node> externalUserDestinationNode = GetExternalMgtDestinationNode(externalUserRuntime);
        if (!externalUserDestinationNode)
        {
            std::cerr << "[MGT外部用户流][ERROR] reason=destination_user_node_unresolved"
                      << " destinationUserIndex=" << mgtExternalUserDestinationUserIndex
                      << " userCount=" << users.GetN() << std::endl;
            return 1;
        }
        Ipv4Address externalUserRecommendedTargetIp;
        if (!GetPreferredDestinationIpv4(externalUserDestinationNode,
                                         externalUserRecommendedTargetIp))
        {
            std::cerr << "[MGT外部用户流][ERROR] reason=preferred_user_ip_unresolved"
                      << " destinationUserIndex=" << mgtExternalUserDestinationUserIndex
                      << " destinationUserNodeId="
                      << externalUserDestinationNode->GetId() << std::endl;
            return 1;
        }
        externalUserRuntime.recommendedTargetGroundIp = externalUserRecommendedTargetIp;

        std::cout << "[MGT外部用户流] 推荐目标用户IP="
                  << externalUserRuntime.recommendedTargetGroundIp
                  << " 目的用户节点=" << externalUserDestinationNode->GetId()
                  << " 当前状态=" << ExternalMrStateToChinese(externalUserRuntime.state)
                  << std::endl;
        if (mgtEnableExternalEmuMrInput &&
            mgtExternalUserIngressDeviceName == mgtExternalIngressDeviceName)
        {
            std::cout << "[MGT外部用户流] 与地面站外部流共用同一入口物理网卡="
                      << mgtExternalUserIngressDeviceName
                      << "，请用不同入口MAC和/或不同UDP目的端口区分两条外部业务流。"
                      << std::endl;
        }
    }

    noccMgr.SetAllBusinesses(businessesExt);
    numBusinesses = 0;
    noccMgr.m_dropbusiness_map = &dropbusiness_map;

    std::ofstream mgtModelOut(dirName / "mgt_realtime_model.txt",
                              std::ios::out | std::ios::trunc);
    if (mgtModelOut.is_open())
    {
        mgtModelOut << "[MGT实时仿真模型]\n";
        mgtModelOut << "scenario=multi_mr_rsvp_mgt\n";
        mgtModelOut << "internalBusinessTraffic=disabled\n";
        mgtModelOut << "normalInternalFlowCount=0\n";
        mgtModelOut << "highPriorityInternalFlowCount=0\n";
        mgtModelOut << "enableRealtime=" << (enableRealtime ? "true" : "false") << "\n";
        mgtModelOut << "realtimeSynchronizationMode=" << realtimeSynchronizationMode << "\n";
        mgtModelOut << "mgtExternalDestinationType="
                    << ExternalMgtDestinationTypeToText(parsedMgtExternalDestinationType) << "\n";
        mgtModelOut << "mgtExternalDestinationGatewayIndex=" << mgtExternalDestinationGatewayIndex << "\n";
        mgtModelOut << "mgtExternalDestinationUserIndex=" << mgtExternalDestinationUserIndex << "\n";
        mgtModelOut << "mgtEnableExternalEmuMrUserInput="
                    << (mgtEnableExternalEmuMrUserInput ? "true" : "false") << "\n";
        mgtModelOut << "mgtExternalUserDestinationUserIndex=" << mgtExternalUserDestinationUserIndex << "\n";
        mgtModelOut << "mgtExternalUserFlowId=" << mgtExternalUserFlowId << "\n";
        mgtModelOut << "mgtExternalUserSessionId=" << mgtExternalUserSessionId << "\n";
        mgtModelOut << "realtimeHardLimitMs=" << realtimeHardLimitMs << "\n";
        mgtModelOut << "mgtEnableExternalPacketInput="
                    << (mgtEnableExternalPacketInput ? "true" : "false") << "\n";
        mgtModelOut << "mgtBindAddress=" << mgtBindAddress << "\n";
        mgtModelOut << "mgtListenPort=" << mgtListenPort << "\n";
        mgtModelOut << "mgtUdpPortBase=" << mgtUdpPortBase << "\n";
        mgtModelOut << "mgtControlPortBase=" << mgtControlPortBase << "\n";
        mgtModelOut << "simulateEndSeconds=" << simulate_end << "\n";
        mgtModelOut << "satelliteCount=" << satelliteCount << "\n";
        mgtModelOut << "dgmSourceSatelliteCount=" << dgmSourceSatelliteCount << "\n";
        mgtModelOut << "userCount=" << userCount << "\n";
        mgtModelOut << "gatewayCount=" << gatewayCount << "\n";
    }

    std::cout << "[MGT实时仿真] 不创建内部普通UDP业务或高优先级业务；"
              << " businessesExt.size=" << businessesExt.size()
              << " normalClientApps=" << clientApps.GetN()
              << " normalServerApps=" << serverApps.GetN()
              << " highPriorityFlows=" << mixedApps.highPriorityFlows.size()
              << std::endl;

    /***********************/
    std::vector<NodeContainer> allNodes_vector;
    allNodes_vector.push_back(satellites_TSN); // 0 = TSN satellites
    allNodes_vector.push_back(satellites_DGM); // 1 = DGM satellites
    allNodes_vector.push_back(users);          // 2 = users
    allNodes_vector.push_back(gateways);       // 3 = gateways
    allNodes_vector.push_back(nocc);           // 4 = NOCC compatibility node

    Graph graph_TSN = GenerateConstellationGraphWithUsers(allNodes_vector[0],
                                                          allNodes_vector[2],
                                                          allNodes_vector[3],
                                                          TSN);
    std::cout << "TX星座OSPF图构建完成，包含 " << allNodes_vector[0].GetN()
              << " 颗卫星" << std::endl;

    // TSN可以接入地面站和用户：这里保证所有用户都被接入TSN图。
    // 原始可见性已经映射的用户保持不变；未映射用户补接到最近TSN卫星。
    // DGM图仍使用 emptyUsersForDgmAccess，不生成DGM-用户接入映射。
    {
        const uint32_t initialTsnUserMappings =
            static_cast<uint32_t>(graph_TSN.GetUserToSatelliteMap().size());
        uint32_t fallbackNearestTsnUserMappings = 0;
        uint32_t fallbackFailedTsnUserMappings = 0;

        for (uint32_t userIndex = 0; userIndex < users.GetN(); ++userIndex)
        {
            Ptr<Node> userNode = users.Get(userIndex);
            if (!userNode)
            {
                ++fallbackFailedTsnUserMappings;
                continue;
            }

            const int userNodeId = static_cast<int>(userNode->GetId());
            if (graph_TSN.GetUserToSatelliteMap().find(userNodeId) !=
                graph_TSN.GetUserToSatelliteMap().end())
            {
                continue;
            }

            Ptr<MobilityModel> userMobility = userNode->GetObject<MobilityModel>();
            if (!userMobility)
            {
                ++fallbackFailedTsnUserMappings;
                continue;
            }

            int bestTsnSatNodeId = -1;
            double bestDistance = std::numeric_limits<double>::infinity();
            const Vector3D userPosition = userMobility->GetPosition();

            for (uint32_t tsnIndex = 0; tsnIndex < satellites_TSN.GetN(); ++tsnIndex)
            {
                Ptr<Node> tsnSatellite = satellites_TSN.Get(tsnIndex);
                if (!tsnSatellite)
                {
                    continue;
                }

                Ptr<SatellitePositionMobilityModel> satMobility =
                    tsnSatellite->GetObject<SatellitePositionMobilityModel>();
                if (!satMobility)
                {
                    continue;
                }

                const double distance = Magnitude(satMobility->GetPosition() - userPosition);
                if (distance < bestDistance)
                {
                    bestDistance = distance;
                    bestTsnSatNodeId = static_cast<int>(tsnSatellite->GetId());
                }
            }

            if (bestTsnSatNodeId < 0 || !std::isfinite(bestDistance))
            {
                ++fallbackFailedTsnUserMappings;
                continue;
            }

            graph_TSN.addEdge(bestTsnSatNodeId, userNodeId, bestDistance);
            graph_TSN.addEdge(userNodeId, bestTsnSatNodeId, bestDistance);
            graph_TSN.UserToSatelliteMap[userNodeId] = bestTsnSatNodeId;
            ++fallbackNearestTsnUserMappings;
        }

        std::cout << "[TSN用户接入图] initialUserMappings=" << initialTsnUserMappings
                  << " fallbackNearestTsnUserMappings=" << fallbackNearestTsnUserMappings
                  << " fallbackFailedTsnUserMappings=" << fallbackFailedTsnUserMappings
                  << " finalUserMappings=" << graph_TSN.GetUserToSatelliteMap().size()
                  << " requiredUsers=" << users.GetN()
                  << " dgmUserAccessAllowed=false"
                  << std::endl;
    }

    Graph graph_DGM = GenerateGraphDGM(allNodes_vector[1],
                                       emptyUsersForDgmAccess,
                                       allNodes_vector[3],
                                       allNodes_vector[4],
                                       DGM);
    std::cout << "YG星座OSPF图构建完成，包含 " << allNodes_vector[1].GetN()
              << " 颗卫星" << std::endl;

    std::vector<Graph> constellationGraphs = {graph_TSN, graph_DGM};
    std::vector<int> nodeOffsets = {0, 0};
    Graph graph_init = MergeConstellationGraphs(constellationGraphs, nodeOffsets);
    DumpFullGraphToFile(graph_init, "Statistics_874/output/multi_full_graph_init.txt");
      // MergeConstellationGraphs only merges graph edges; it does not merge endpoint maps.
      // Rebuild UserToSatelliteMap/GatewayToSatelliteMap from per-constellation graphs.
      // Graph generators use actual global Node IDs, so these maps can be merged directly.
      UserToSatelliteMap.clear();
      for (const auto& [userNodeId, satNodeId] : graph_TSN.GetUserToSatelliteMap())
      {
          UserToSatelliteMap[userNodeId] = satNodeId;
      }
      const uint32_t suppressedDgmUserMappings =
          static_cast<uint32_t>(graph_DGM.GetUserToSatelliteMap().size());
      if (suppressedDgmUserMappings != 0)
      {
          std::cout << "[GSL接入范围] 已屏蔽DGM用户映射 suppressedDgmUserMappings="
                    << suppressedDgmUserMappings << std::endl;
      }

      GatewayToSatelliteMap.clear();
      for (const auto& [gatewayNodeId, satNodeId] : graph_TSN.GetGatewayToSatelliteMap())
      {
          GatewayToSatelliteMap[gatewayNodeId] = satNodeId;
      }
      for (const auto& [gatewayNodeId, satNodeId] : graph_DGM.GetGatewayToSatelliteMap())
      {
          GatewayToSatelliteMap[gatewayNodeId] = satNodeId;
      }

      uint32_t fallbackGatewayMappings = 0;
      for (uint32_t gi = 0; gi < gateways.GetN(); ++gi)
      {
          const int gatewayNodeId = static_cast<int>(gateways.Get(gi)->GetId());
          if (GatewayToSatelliteMap.find(gatewayNodeId) != GatewayToSatelliteMap.end())
          {
              continue;
          }

          int bestSat = -1;
          double bestWeight = 1.0e300;
          if (gatewayNodeId >= 0 && gatewayNodeId < graph_init.size())
          {
              for (const auto& neighbor : graph_init.getNeighbors(gatewayNodeId))
              {
                  if (neighbor.first >= 0 &&
                      neighbor.first < static_cast<int>(satellites.GetN()) &&
                      neighbor.second < bestWeight)
                  {
                      bestWeight = neighbor.second;
                      bestSat = neighbor.first;
                  }
              }
          }

          if (bestSat >= 0)
          {
              GatewayToSatelliteMap[gatewayNodeId] = bestSat;
              ++fallbackGatewayMappings;
          }
      }

      std::cout << "图映射修复： 端点映射已重建：UserToSatelliteMap="
                << UserToSatelliteMap.size()
                << " GatewayToSatelliteMap=" << GatewayToSatelliteMap.size()
                << " fallbackGatewayMappings=" << fallbackGatewayMappings
                << std::endl;

    const auto physicalNeighborProbe = OspfProbeHelper::ProbeSatelliteNeighborMappings(satellites);
    BackfillNeighborPortMapsFromPhysicalProbe(neighborPortMaps, physicalNeighborProbe);
    const auto participatingIfs =
        BuildParticipatingIslInterfaces(satellites, graph_init, physicalNeighborProbe);

    // RSVP/MR-RSVP QoS state and queue discs are only installed when the
    // MR-RSVP protocol is enabled.  With enableMrRsvp=false, OSPF still runs
    // on the original devices and no RSVP queueing/protocol state is added.
    Ptr<RsvpQosState> rsvpQosState;
    FifoQueueDiscInstallSummary fifoQueueDiscSummary;
    uint32_t rsvpSessionQueueDiscCount = 0;
    if (enableMrRsvp)
    {
        rsvpQosState = CreateObject<RsvpQosState>();
        NetDeviceContainer rsvpOspfQdiscDevices =
            CollectParticipatingIpv4NetDevices(satellites, participatingIfs);
        NetDeviceContainer rsvpAllIpv4QdiscDevices = CollectAllIpv4NetDevices(allNodes);
        NetDeviceContainer rsvpQdiscDevices =
            MergeUniqueNetDevices(rsvpOspfQdiscDevices, rsvpAllIpv4QdiscDevices);
        rsvpSessionQueueDiscCount =
            InstallRsvpSessionQueueDiscs(rsvpQdiscDevices,
                                         rsvpQosState,
                                         "multi-mr-rsvp-all-ipv4");
        std::cout << "[MR-RSVP队列规则安装] 已安装 " << rsvpSessionQueueDiscCount
                  << " RsvpSessionQueueDisc instances before warmup"
                  << " (participatingIslDevices=" << rsvpOspfQdiscDevices.GetN()
                  << ", allIpv4Devices=" << rsvpAllIpv4QdiscDevices.GetN()
                  << ", mergedDevices=" << rsvpQdiscDevices.GetN() << ")"
                  << "; normal traffic uses best-effort FIFO subqueue, high-priority traffic uses RSVP/PQ protected session queues"
                  << std::endl;
    }
    else
    {
        NetDeviceContainer fifoQdiscDevices = CollectAllIpv4NetDevices(allNodes);
        fifoQueueDiscSummary = InstallFifoQueueDiscs(fifoQdiscDevices);
        std::cout << "[MR-RSVP关闭] 跳过OSPF预热前的RsvpQosState和RsvpSessionQueueDisc安装；"
                  << "已安装显式FIFO对照队列 " << fifoQueueDiscSummary.queueDiscType
                  << " fifoQueueDiscCount=" << fifoQueueDiscSummary.fifoQueueDiscCount
                  << " candidateDevices=" << fifoQueueDiscSummary.candidateDeviceCount
                  << " replacedRootQueueDiscCount=" << fifoQueueDiscSummary.replacedRootQueueDiscCount
                  << "; normal and high-priority traffic share root FifoQueueDisc baseline"
                  << std::endl;
    }

    StaticRoutingProbe staticBeforeMyRouting = ProbeStaticRoutingAvailability(satellites);
    OspfAppHelper ospfHelper;
    ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(1.0)));
    ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(4.0)));
    ospfHelper.SetAttribute("LSUInterval", TimeValue(Seconds(1.0)));

    OspfDynamicMetricParams ospfMetricParams;
    ospfMetricParams.delayWeight = 0.5;
    ospfMetricParams.bandwidthWeight = 0.5;
    ospfMetricParams.minMetric = 1;
    ospfMetricParams.maxMetric = 1000;
    ospfMetricParams.nonSatMetric = 1000;
    ospfMetricParams.defaultCapacityBps = 1e9;
    ospfMetricParams.minDelayMs = 0.0;
    ospfMetricParams.maxDelayMs = 50.0;
    ospfMetricParams.metricChangeHysteresisRatio = ospfMetricChangeHysteresisRatio;
    ospfMetricParams.metricChangeHysteresisAbsolute = ospfMetricChangeHysteresisAbsolute;
    ospfMetricParams.bandwidthSensitivityScale = ospfMetricBandwidthSensitivityScale;
    ospfMetricParams.tsnSatelliteCount = satellites_TSN.GetN();
    ospfMetricParams.dgmSatelliteCount = satellites_DGM.GetN();
    ospfMetricParams.crossConstellationMetricPenalty = ospfCrossConstellationMetricPenalty;
    ospfMetricParams.dumpMetricDetails = true;

    OspfApp::MetricsAdjList metrics =
        BuildSatelliteMetricsFromDelayAndResidualBandwidth(satellites,
                                                           graph_init,
                                                           physicalNeighborProbe,
                                                           ospfMetricParams,
                                                           dirName /
                                                               "multi_ospf_initial_dynamic_metrics.txt");
    ApplicationContainer ospfApps;
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        ospfApps.Add(ospfHelper.Install(satellites.Get(i), participatingIfs[i]));
    }
    OspfApp::UpdateAllNodesMetrices(ospfApps, satellites, &metrics);
    // OSPF area plan for TSN + DGM multi-constellation scenario:
    //   - DGM uses one area per orbital plane: areaId = 1..DGM.orbitNum.
    //   - The whole TSN constellation uses one separate area: areaId = DGM.orbitNum + 1.
    //   - TX-YG crosslinks remain inter-area links; their endpoints act as ABRs.
    const uint32_t dgmOrbitSatForArea =
        std::max<uint32_t>(1u, static_cast<uint32_t>(DGM.orbitSat));
    const uint32_t dgmOrbitNumForArea =
        std::max<uint32_t>(1u, static_cast<uint32_t>(DGM.orbitNum));
    const uint32_t tsnAreaId = dgmOrbitNumForArea + 1u;
    std::map<uint32_t, uint32_t> ospfAreaNodeCounts;

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<OspfApp> app = FindOspfApp(satellites.Get(i));
        if (!app)
        {
            continue;
        }

        uint32_t areaId = tsnAreaId;
        if (i >= satellites_TSN.GetN())
        {
            const uint32_t dgmLocalIndex = i - satellites_TSN.GetN();
            const uint32_t dgmOrbitIndex = dgmLocalIndex / dgmOrbitSatForArea;
            areaId = std::min<uint32_t>(dgmOrbitIndex + 1u, dgmOrbitNumForArea);
        }

        app->SetArea(areaId);
        ospfAreaNodeCounts[areaId]++;
    }

    std::ostringstream ospfAreaSummary;
    for (const auto& [areaId, nodeCount] : ospfAreaNodeCounts)
    {
        if (ospfAreaSummary.tellp() > 0)
        {
            ospfAreaSummary << "; ";
        }
        ospfAreaSummary << "区域" << areaId << ":" << nodeCount << "节点";
    }
    std::cout << "[OSPF区域规划] DGM轨道区域=1.." << dgmOrbitNumForArea
              << " TSN区域=" << tsnAreaId
              << " 传统骨干区Area0=无"
              << " 跨区机制=自定义Summary/Area-Proxy"
              << " 各区域节点数=" << ospfAreaSummary.str()
              << std::endl;

    ospfHelper.ConfigureInterfaceAreasFromPartitions(satellites);
    WriteOspfAreaModeSummary(dirName / "ospf_area_mode_summary.txt",
                             dgmOrbitNumForArea,
                             dgmOrbitSatForArea,
                             tsnAreaId,
                             satellites_DGM.GetN(),
                             satellites_TSN.GetN(),
                             ospfAreaNodeCounts);
    const double ospfStopSeconds =
        keepOspfAliveDuringBusiness
            ? businessStartOffsetSeconds + simulate_end + 20.0
            : ospfWarmupSeconds;
    const std::filesystem::path ospfNeighborDebugPath =
        dirName / "multi_ospf_neighbor_debug_nodes.txt";
    {
        std::ofstream clearNeighborDebug(ospfNeighborDebugPath, std::ios::out | std::ios::trunc);
        (void)clearNeighborDebug;
    }
    auto dumpNeighborDebugForNodes = [&satellites, &ospfNeighborDebugPath](
                                         const std::set<uint32_t>& nodeIds,
                                         const std::string& tag) {
        for (uint32_t nodeId : nodeIds)
        {
            if (nodeId >= satellites.GetN())
            {
                continue;
            }
            Ptr<OspfApp> app = FindOspfApp(satellites.Get(nodeId));
            if (!app)
            {
                continue;
            }
            app->DumpNeighborDebug(ospfNeighborDebugPath.string(), tag);
        }
    };
    const std::set<uint32_t> baseNeighborDebugNodes{0, 15, 250};
    Simulator::Schedule(Seconds(std::max(1.0, ospfWarmupSeconds - 1.0)),
                        [dumpNeighborDebugForNodes, baseNeighborDebugNodes]() {
                            dumpNeighborDebugForNodes(baseNeighborDebugNodes, "warmup_before_stop");
                        });
    ScheduleOspfNeighborSnapshotLog(satellites, 29.0, false);
    ScheduleOspfNeighborSnapshotLog(satellites, 40.0, true);
    ScheduleOspfNeighborSnapshotLog(satellites, 50.0, false);
    ospfApps.Start(Seconds(1.0));
    ospfApps.Stop(Seconds(ospfStopSeconds));
    PrintMgtProtocolInstallSummary(enableMrRsvp);
    Ptr<TargetMrSourceRoutingProtocol> targetMrSourceRouting;
    bool targetMrSourceRoutingInstalled = false;
    if (!mgtEnableExternalEmuMrInput)
    {
        targetMrSourceRouting = InstallTargetMrSourceRoutingProtocol(allNodes, 158u);
        targetMrSourceRoutingInstalled = targetMrSourceRouting != nullptr;
    }
    else
    {
        std::cout << "[MR源端路由固定] 外部MGT模式下关闭旧node158固定源端路由"
                  << " 外部源DGM卫星内部编号=" << mgtExternalSourceSatelliteNodeId
                  << " 外部基础流ID=" << mgtExternalFlowId
                  << " 预期动态子流="
                  << GetMrDataPlaneFlowIdLocal(mgtExternalFlowId, 1) << ","
                  << GetMrDataPlaneFlowIdLocal(mgtExternalFlowId, 2) << ","
                  << GetMrDataPlaneFlowIdLocal(mgtExternalFlowId, 3)
                  << std::endl;
    }
    WriteRoutingChainSummary(dirName / "routing_chain_summary.txt", allNodes, 158u);
    WriteMrSourceRouteFixSummary(dirName / "mr_source_route_fix_summary.txt",
                                 targetMrSourceRouting,
                                 targetMrSourceRoutingInstalled);

    HighPriorityUserSourceRouteInstallSummary highPriorityUserSourceRouteSummary;
    if (!enableMrRsvp)
    {
        highPriorityUserSourceRouteSummary =
            InstallHighPrioritySourceFlowRoutes(allNodes,
                                                satellites_TSN,
                                                mixedApps.highPriorityFlows,
                                                satelliteCount,
                                                userCount,
                                                false);
    }
    else
    {
        std::cout << "[高优先级用户源端路由] enableMrRsvp=true，等待MR-RSVP显式数据面刷新后"
                  << "按已安装pathId为用户目的MR子流安装源端专用路由。" << std::endl;
    }
    WriteHighPriorityUserSourceRouteSummary(
        dirName / "fifo_high_priority_user_source_route_summary.txt",
        highPriorityUserSourceRouteSummary,
        !enableMrRsvp);


    // [SCHEDULED-LINK-FAILURE] OSPF 应用启动后，按统一概率调度 ISL 链路周期性断开与恢复。
    // 每个周期开始先恢复上个周期断开的链路，再抽样本周期要断开的链路。
    // 事件在第一次 Simulator::Run() 之前注册；第一次 Run 在 30s 停止，
    // 后续第二次 Run 继续推进时会在失败周期窗口内触发。
    WriteFailureScopeSummary(dirName / "failure_scope_summary.txt",
                             enableScheduledLinkFailure,
                             failureProbability,
                             failurePeriodSeconds,
                             enableTargetedLinkFailure,
                             targetFailureSrcNodeId,
                             targetFailureDstNodeId,
                             targetFailureDownSeconds,
                             targetFailureUpSeconds,
                             enableScheduledGslVisibility,
                             gslVisibilityPeriodSeconds);
    TargetedIslFailureResult targetedFailureResult;
    targetedFailureResult.targetSrcNodeId = targetFailureSrcNodeId;
    targetedFailureResult.targetDstNodeId = targetFailureDstNodeId;
    if (enableTargetedLinkFailure)
    {
        targetedFailureResult = ScheduleTargetedIslLinkFailureAndRecovery(
            isl,
            targetFailureSrcNodeId,
            targetFailureDstNodeId,
            targetFailureDownSeconds,
            targetFailureUpSeconds);
        WriteTargetedFailureSummary(dirName / "targeted_failure_summary.txt",
                                    enableTargetedLinkFailure,
                                    targetedFailureResult,
                                    targetFailureDownSeconds,
                                    targetFailureUpSeconds);
        std::cout << "[定向链路故障][targeted-link-failure] random failureProbability scheduling skipped"
                  << " because enableTargetedLinkFailure=true" << std::endl;
    }
    else if (enableScheduledLinkFailure)
    {
        const double effectiveFailureStartSeconds =
            failureStartSeconds < 0.0 ? businessStartOffsetSeconds : failureStartSeconds;
        const double effectiveFailureStopSeconds =
            failureStopSeconds < 0.0
                ? (businessStartOffsetSeconds + simulate_end)
                : failureStopSeconds;
        if (effectiveFailureStopSeconds <= effectiveFailureStartSeconds)
        {
            NS_FATAL_ERROR("链路断开时间窗口非法：failureStopSeconds 必须大于 failureStartSeconds");
        }
        SchedulePeriodicIslLinkFailureAndRecovery(isl,
                                                  failureProbability,
                                                  failurePeriodSeconds,
                                                  effectiveFailureStartSeconds,
                                                  effectiveFailureStopSeconds);
        WriteTargetedFailureSummary(dirName / "targeted_failure_summary.txt",
                                    enableTargetedLinkFailure,
                                    targetedFailureResult,
                                    targetFailureDownSeconds,
                                    targetFailureUpSeconds);
    }
    else
    {
        WriteTargetedFailureSummary(dirName / "targeted_failure_summary.txt",
                                    enableTargetedLinkFailure,
                                    targetedFailureResult,
                                    targetFailureDownSeconds,
                                    targetFailureUpSeconds);
    }

    // [GSL-VISIBILITY] 按周期检查每颗卫星对信关站的可见性，不可见时断开其GSL设备
    if (enableScheduledGslVisibility)
    {
        const double effectiveGslStartSeconds =
            gslVisibilityStartSeconds < 0.0 ? businessStartOffsetSeconds : gslVisibilityStartSeconds;
        const double effectiveGslStopSeconds =
            gslVisibilityStopSeconds < 0.0
                ? (businessStartOffsetSeconds + simulate_end)
                : gslVisibilityStopSeconds;
        SchedulePeriodicGslVisibilityCheck(satellites,
                                           gateways,
                                           gsl,
                                           gslVisibilityPeriodSeconds,
                                           effectiveGslStartSeconds,
                                           effectiveGslStopSeconds);
    }

    // 高优先级应用不在OSPF预热前安装；
    // OSPF初始收敛完成后，根据enableMrRsvp选择安装完整MR-RSVP协议或仅安装Tagged UDP数据应用。

    if (mgtEnableExternalEmuMrInput)
    {
        if (externalInstallTimeSeconds < 0.0)
        {
            std::cerr << "[MGT外部EMU][ERROR] reason=negative_external_install_time"
                      << " installTimeSeconds=" << externalInstallTimeSeconds << std::endl;
        }
        else
        {
            Simulator::Schedule(Seconds(externalInstallTimeSeconds),
                                [&externalRuntime,
                                 &externalBuildContext,
                                 mgtExternalIngressDeviceName,
                                 mgtExternalIngressMac,
                                 mgtExternalEgressDeviceName,
                                 mgtExternalIngressUdpDstPort,
                                 mgtExternalIngressMaxFrameBytes,
                                 mgtExternalQueueMaxPackets,
                                 mgtExternalBusinessId,
                                 mgtExternalFlowId,
                                 mgtExternalSessionId,
                                 mgtExternalMrGroupId,
                                 mgtExternalControlPort,
                                 mgtExternalDataPort,
                                 mgtExternalMrPathCount,
                                 mgtExternalReservedBandwidthKbps,
                                 mrRsvpStopTime,
                                 mgtExternalEgressSrcIp,
                                 mgtExternalEgressDstIp,
                                 mgtExternalEgressSrcPort,
                                 mgtExternalEgressDstPort,
                                 mgtExternalEgressDstMac]() {
                                    TryInstallExternalMgtSystem(&externalRuntime,
                                                                &externalBuildContext,
                                                                mgtExternalIngressDeviceName,
                                                                mgtExternalIngressMac,
                                                                mgtExternalEgressDeviceName,
                                                                mgtExternalIngressUdpDstPort,
                                                                mgtExternalIngressMaxFrameBytes,
                                                                mgtExternalQueueMaxPackets,
                                                                mgtExternalBusinessId,
                                                                mgtExternalFlowId,
                                                                mgtExternalSessionId,
                                                                mgtExternalMrGroupId,
                                                                mgtExternalControlPort,
                                                                mgtExternalDataPort,
                                                                mgtExternalMrPathCount,
                                                                mgtExternalReservedBandwidthKbps,
                                                                mrRsvpStopTime,
                                                                mgtExternalEgressSrcIp,
                                                                mgtExternalEgressDstIp,
                                                                mgtExternalEgressSrcPort,
                                                                mgtExternalEgressDstPort,
                                                                mgtExternalEgressDstMac);
                                });
        }
    }

    if (mgtEnableExternalEmuMrUserInput)
    {
        if (externalInstallTimeSeconds < 0.0)
        {
            std::cerr << "[MGT外部用户流EMU][ERROR] reason=negative_external_install_time"
                      << " installTimeSeconds=" << externalInstallTimeSeconds << std::endl;
        }
        else
        {
            Simulator::Schedule(Seconds(externalInstallTimeSeconds),
                                [&externalUserRuntime,
                                 &externalRuntime,
                                 &externalBuildContext,
                                 routeExternalUserThroughMainRuntime,
                                 mgtExternalUserIngressDeviceName,
                                 mgtExternalUserIngressMac,
                                 mgtExternalUserEgressDeviceName,
                                 mgtExternalUserIngressUdpDstPort,
                                 mgtExternalUserIngressMaxFrameBytes,
                                 mgtExternalUserQueueMaxPackets,
                                 mgtExternalUserBusinessId,
                                 mgtExternalUserFlowId,
                                 mgtExternalUserSessionId,
                                 mgtExternalUserMrGroupId,
                                 mgtExternalUserControlPort,
                                 mgtExternalUserDataPort,
                                 mgtExternalUserMrPathCount,
                                 mgtExternalUserReservedBandwidthKbps,
                                 mrRsvpStopTime,
                                 mgtExternalUserEgressSrcIp,
                                 mgtExternalUserEgressDstIp,
                                 mgtExternalUserEgressSrcPort,
                                 mgtExternalUserEgressDstPort,
                                 mgtExternalUserEgressDstMac]() {
                                    TryInstallExternalMgtSystem(routeExternalUserThroughMainRuntime
                                                                    ? &externalRuntime
                                                                    : &externalUserRuntime,
                                                                &externalBuildContext,
                                                                mgtExternalUserIngressDeviceName,
                                                                mgtExternalUserIngressMac,
                                                                mgtExternalUserEgressDeviceName,
                                                                mgtExternalUserIngressUdpDstPort,
                                                                mgtExternalUserIngressMaxFrameBytes,
                                                                mgtExternalUserQueueMaxPackets,
                                                                mgtExternalUserBusinessId,
                                                                mgtExternalUserFlowId,
                                                                mgtExternalUserSessionId,
                                                                mgtExternalUserMrGroupId,
                                                                mgtExternalUserControlPort,
                                                                mgtExternalUserDataPort,
                                                                mgtExternalUserMrPathCount,
                                                                mgtExternalUserReservedBandwidthKbps,
                                                                mrRsvpStopTime,
                                                                mgtExternalUserEgressSrcIp,
                                                                mgtExternalUserEgressDstIp,
                                                                mgtExternalUserEgressSrcPort,
                                                                mgtExternalUserEgressDstPort,
                                                                mgtExternalUserEgressDstMac);
                                });
        }
    }

    std::unordered_map<uint32_t, uint64_t> routeSigSnapshot1;
    std::unordered_map<uint32_t, uint64_t> routeSigSnapshot2;
    const double snap1 = std::max(2.0, ospfWarmupSeconds - 6.0);
    const double snap2 = std::max(3.0, ospfWarmupSeconds - 1.0);
    Simulator::Schedule(Seconds(snap1), &CaptureRouteSignatures, satellites, &routeSigSnapshot1);
    Simulator::Schedule(Seconds(snap2), &CaptureRouteSignatures, satellites, &routeSigSnapshot2);

    // 在仿真开始前把 ISL 采样挂到 p2p 设备上。
    // 后面负载均衡能力评估直接使用这里累计的每窗口发送字节。
    auto islTrace = NetworkCapacityHelper::TrackIsl(
        isl,
        graph_init,
        satellites,
        orbitNum,
        orbitSat,
        DGM.ISL_Inner_Orbit,
        DGM.ISL_Inter_Orbit,
        g_islLoadBalanceSamplingIntervalSeconds,
        std::max(1.0, simulate_end));

    if (enableLiveOspfMetricUpdateProbe)
    {
        const double probeStartTime = businessStartOffsetSeconds + liveOspfMetricProbeWindowSeconds;
        Simulator::Schedule(Seconds(probeStartTime),
                            [&satellites,
                             &graph_init,
                             &ospfApps,
                             &physicalNeighborProbe,
                             &ospfMetricParams,
                             &islTrace,
                             &dirName,
                             &liveOspfMetricProbeWindowSeconds,
                             &liveOspfMetricProbeSettleSeconds]() {
                                RunLiveOspfMetricUpdateProbe(satellites,
                                                             graph_init,
                                                             ospfApps,
                                                             physicalNeighborProbe,
                                                             ospfMetricParams,
                                                             islTrace,
                                                             dirName,
                                                             liveOspfMetricProbeWindowSeconds,
                                                             liveOspfMetricProbeSettleSeconds);
                            });
        std::cout << "<实时OSPF度量更新探针> 计划运行时间为 " << probeStartTime << "s"
                  << std::endl;
    }

    // 原 StatisticsCollector/NetworkCapacity/NetworkComplexity/NetworkElasticity 统计接口已删除。
    // 本程序只在仿真结束后输出普通UDP、高优先级MR-RSVP和整体业务的丢包率与发送侧时延相关数据。
    printtime();

    Simulator::Schedule(Seconds(businessStartOffsetSeconds), []() {
        std::cout << "[MGT实时仿真] start real-time network simulation; no internal traffic source"
                  << std::endl;
    });
    Simulator::Schedule(Seconds(businessStartOffsetSeconds + simulate_end), []() {
        std::cout << "[MGT实时仿真] stop real-time network simulation" << std::endl;
    });

    Simulator::Stop(Seconds(ospfWarmupSeconds));
    Simulator::Run();

    const auto aggregatedOspfGraphEdgesForProvider =
        BuildAggregatedOspfAlternateGraphEdgesForProvider(satellites);

    // ===== MGT实时仿真：不安装内部业务源 =====
    std::cout << "[MGT实时仿真] 不安装内部普通UDP或高优先级业务源；"
              << "MR-RSVP/PQ基础能力保留，具体业务会话等待外部输入触发"
              << std::endl;
    // ===== MGT实时仿真：内部业务源跳过结束 =====
    bool routeSignaturesStable = true;
    if (routeSigSnapshot1.size() != routeSigSnapshot2.size() || routeSigSnapshot1.empty())
    {
        routeSignaturesStable = false;
    }
    else
    {
        for (const auto& [satId, sig1] : routeSigSnapshot1)
        {
            auto it = routeSigSnapshot2.find(satId);
            if (it == routeSigSnapshot2.end() || it->second != sig1)
            {
                routeSignaturesStable = false;
                break;
            }
        }
    }
    if (!routeSignaturesStable)
    {
        std::cerr << "OSPF 初始收敛窗口内路由签名未稳定，停止主链接线。" << std::endl;
        return 1;
    }

    const auto neighborProbe = OspfProbeHelper::ProbeSatelliteNeighborMappings(satellites);
    const auto bridgeTable =
        OspfReadonlyBridgeHelper::BuildBridgeTable(satellites, neighborProbe, neighborPortMaps);
    std::unordered_map<int, std::vector<int>> ospfBusinessPaths;
    const auto candidateSummary = OspfReadonlyBridgeHelper::BuildCandidateBusinessPaths(
        businessesExt,
        routingFilePaths,
        bridgeTable,
        UserToSatelliteMap,
        GatewayToSatelliteMap,
        satellites.GetN(),
        users.GetN(),
        gateways.GetN(),
        &ospfBusinessPaths,
        businessesExt.size());
      if (candidateSummary.candidatePathCount != businessesExt.size() ||
          ospfBusinessPaths.size() != businessesExt.size())
      {
          std::cerr << "OSPF 桥接路径数量不完整: candidatePathCount="
                    << candidateSummary.candidatePathCount << " pathMap=" << ospfBusinessPaths.size()
                    << " businesses=" << businessesExt.size() << std::endl;
          return 1;
      }

    uint32_t unsupportedNormalUserDestinations = 0;
    uint32_t allowedHighPriorityUserDestinations = 0;
    uint32_t unsupportedGroundSources = 0;
    for (const auto& business : businessesExt)
    {
        if (business.SourceUserID >= static_cast<int>(satellites.GetN()))
        {
            ++unsupportedGroundSources;
        }
        const bool destinationIsUser =
            business.DestinationUserID >= static_cast<int>(satellites.GetN()) &&
            business.DestinationUserID <
                static_cast<int>(satellites.GetN() + users.GetN());
        if (destinationIsUser && business.MajorType == HighPriority)
        {
            ++allowedHighPriorityUserDestinations;
        }
        else if (destinationIsUser)
        {
            ++unsupportedNormalUserDestinations;
        }
    }
    if (unsupportedNormalUserDestinations != 0)
    {
        std::cerr << "当前场景只允许高优先级业务以用户为目的节点，检测到 "
                  << unsupportedNormalUserDestinations << " 条普通用户目的业务。" << std::endl;
        return 1;
    }
    if (allowedHighPriorityUserDestinations != 0)
    {
        std::cout << "[业务模型] 允许高优先级用户目的业务数量 allowedHighPriorityUserDestinations="
                  << allowedHighPriorityUserDestinations
                  << "，后续将由用户接入卫星路由补齐逻辑承载。" << std::endl;
    }
    if (unsupportedGroundSources != 0)
    {
        std::cerr << "当前 full satellite FIB 初始版本仅覆盖卫星源业务，检测到 "
                  << unsupportedGroundSources << " 条地面源业务。" << std::endl;
        return 1;
    }

    // 收集每颗卫星节点上的真实 satelliteNetDevice；
    // full-FIB 与 MR-RSVP 显式数据面流表都通过 SetFlowTable 下发到这些设备。
    NetDeviceContainer switches = CollectSatelliteSwitchDevicesInSatelliteOrder(satellites);
    const auto gatewayAttachments = BuildGatewayAttachmentInfo(gateways, GatewayToSatelliteMap);
    const auto userAttachments = BuildUserAttachmentInfo(users, UserToSatelliteMap);
    auto fullFibResult = BuildFullSatelliteFibFromBridgeTable(
        satellites,
        gateways,
        users,
        bridgeTable,
        GatewayToSatelliteMap,
        UserToSatelliteMap,
        gatewayAttachments,
        userAttachments);
    std::cout << "[full-FIB] gatewayProjectionEntries=" << fullFibResult.gatewayProjectionEntries
              << " gatewayProjectionSkipped=" << fullFibResult.gatewayProjectionSkipped
              << " userProjectionEntries=" << fullFibResult.userProjectionEntries
              << " userProjectionSkipped=" << fullFibResult.userProjectionSkipped << std::endl;

    externalBuildContext.allNodes = &allNodes;
    externalBuildContext.satellites = &satellites;
    externalBuildContext.gateways = &gateways;
    externalBuildContext.users = &users;
    externalBuildContext.qosState = rsvpQosState;
    externalBuildContext.satelliteFlowtables = &fullFibResult.satelliteFlowtables;
    externalBuildContext.satelliteSwitches = &switches;
    externalBuildContext.satelliteCount = satellites.GetN();
    externalBuildContext.externalOspfBusinessPaths = &externalOspfBusinessPaths;
    externalBuildContext.resultsDir = dirName;
    externalBuildContext.allowTopologyFallbackMrPaths = allowTopologyFallbackMrPaths;
    externalBuildContext.aggregatedOspfGraphEdges = aggregatedOspfGraphEdgesForProvider;
    externalBuildContext.bridgeTable = &bridgeTable;

    if (enableMrRsvp)
    {
        RefreshHighPriorityMrDataPlaneFromExplicitPaths(
            mixedApps,
            ospfBusinessPaths,
            allNodes,
            rsvpQosState,
            fullFibResult.satelliteFlowtables,
            dirName / "multi_high_priority_mr_rsvp_dataplane_refresh.txt",
            allowTopologyFallbackMrPaths);
        HighPriorityUserSourceRouteInstallSummary mrUserSourceRouteSummary =
            InstallHighPrioritySourceFlowRoutes(allNodes,
                                                satellites_TSN,
                                                mixedApps.highPriorityFlows,
                                                satelliteCount,
                                                userCount,
                                                true);
        WriteHighPriorityUserSourceRouteSummary(
            dirName / "mr_high_priority_user_source_route_summary.txt",
            mrUserSourceRouteSummary,
            true);
        WriteHighPriorityMrRsvpInstallSummary(dirName / "multi_high_priority_mr_rsvp_install_summary.txt",
                                              rsvpQosState,
                                              mixedApps.highPriorityFlows,
                                              "final_after_explicit_dataplane_refresh");
        const auto [finalSuccessCount, finalFailedCount] =
            CountHighPriorityFinalInstallResults(mixedApps.highPriorityFlows);
        std::cout << "高优先级设备层MR-RSVP安装完成：安装成功数量 successCount="
                  << finalSuccessCount
                  << "，安装失败数量 failedCount=" << finalFailedCount
                  << "，统计口径 countBasis=finalThreePathProtectionSuccess"
                  << std::endl;
    }
    InstallFullSatelliteFib(switches, satellites.GetN(), fullFibResult.satelliteFlowtables);
    dumpNeighborDebugForNodes(baseNeighborDebugNodes, "after_warmup_before_probe");
    InstallDirectedIslTrafficMonitor(satellites,
                                     graph_init,
                                     physicalNeighborProbe,
                                     ospfMetricParams,
                                     dirName / "multi_ospf_directed_isl_monitor_index.txt");
    Simulator::Schedule(Seconds(dynamicMetricSampleWindowSeconds), [=]() {
        ScheduleDirectedIslMetricSamplingAndPreview(satellites,
                                                    graph_init,
                                                    physicalNeighborProbe,
                                                    dirName /
                                                        "multi_ospf_dynamic_metric_samples.txt",
                                                    dirName /
                                                        "multi_ospf_dynamic_metric_preview.txt",
                                                    ospfMetricParams,
                                                    dynamicMetricSampleWindowSeconds,
                                                    false,
                                                    false);
    });
    StaticRoutingProbe staticAfterMyRouting = ProbeStaticRoutingAvailability(satellites);
    if (staticAfterMyRouting.satellitesWithStatic != 0)
    {
        std::cout << "MyRouting 安装后仍可见 static routing 数量: "
                  << staticAfterMyRouting.satellitesWithStatic << std::endl;
    }

    std::filesystem::create_directories("Statistics_874/output");
    std::string wiringSummaryPath =
        "Statistics_874/output/multi_ospf_initial_mainline_wiring_" + algoForFile + "_" +
        std::to_string(numBusinesses) + ".txt";
    std::ofstream wiringOut(wiringSummaryPath, std::ios::trunc);
    if (wiringOut.is_open())
    {
        wiringOut << "[InitialOspfMainline]" << std::endl;
        wiringOut << "ospfWarmupSeconds=" << ospfWarmupSeconds << std::endl;
        wiringOut << "routeSignaturesStable=" << (routeSignaturesStable ? "true" : "false")
                  << " snapshot1Size=" << routeSigSnapshot1.size()
                  << " snapshot2Size=" << routeSigSnapshot2.size() << std::endl;
        wiringOut << "staticRoutingBeforeMyRouting="
                  << staticBeforeMyRouting.satellitesWithStatic << "/"
                  << staticBeforeMyRouting.totalSatellites << std::endl;
        wiringOut << "staticRoutingAfterMyRouting="
                  << staticAfterMyRouting.satellitesWithStatic << "/"
                  << staticAfterMyRouting.totalSatellites << std::endl;
        wiringOut << "fullFibKey=destination_node_primary_ip_without_flow_id" << std::endl;
        wiringOut << "ospfBusinessPaths=" << ospfBusinessPaths.size() << std::endl;
        wiringOut << "flowtableInitialDownloadMode=full_satellite_fib" << std::endl;
        wiringOut << "flowtableInitialDownloadCount="
                  << (fullFibResult.satelliteDestinationEntries + fullFibResult.gatewayProjectionEntries)
                  << std::endl;
        wiringOut << "fullFibSatelliteDestinationEntries="
                  << fullFibResult.satelliteDestinationEntries << std::endl;
        wiringOut << "fullFibGatewayProjectionEntries="
                  << fullFibResult.gatewayProjectionEntries << std::endl;
        wiringOut << "fullFibReachableSatellitePairs="
                  << fullFibResult.reachableSatellitePairs << std::endl;
        wiringOut << "fullFibUnresolvedSatellitePairs="
                  << fullFibResult.unresolvedSatellitePairs << std::endl;
        wiringOut << "fullFibGatewayProjectionSkipped="
                  << fullFibResult.gatewayProjectionSkipped << std::endl;
        OspfReadonlyBridgeHelper::WriteCandidateSummary(candidateSummary, wiringOut,businessesExt.size());
    }
    // 流表导出已移除：无交换机设备，卫星上不存在 satelliteNetDevice，无法导出流表
    if (wiringOut.is_open())
    {
        wiringOut << "satelliteFlowtableDumpDir=" << (dirName / "satellite_flowtables").string()
                  << std::endl;
        wiringOut << "satelliteFlowtableIndexPath="
                  << (dirName / "satellite_flowtable_index.txt").string() << std::endl;
        wiringOut << "boundaryEmptySatelliteExplanationPath="
                  << (dirName / "boundary_empty_satellite_explanation.txt").string()
                  << std::endl;
        wiringOut << "satelliteFlowtableTotalSatellites=0 (switches removed)" << std::endl;
        wiringOut << "satelliteFlowtableNonEmptySatellites=0" << std::endl;
        wiringOut << "satelliteFlowtableEmptySatellites=0" << std::endl;
        wiringOut << "satelliteFlowtableSatellitesOnAnyBusinessPath=0" << std::endl;
        wiringOut << "satelliteFlowtableOnPathButEmpty=0" << std::endl;
        wiringOut << "satelliteFlowtableNoDeviceSatellites=" << satellites.GetN() << std::endl;
        wiringOut << "satelliteFlowtableDumpFailedSatellites=0"
                  << std::endl;
    }
    std::cout << "OSPF 初始收敛完成时刻: " << Simulator::Now().GetSeconds() << "s" << std::endl;
    std::cout << "OSPF 业务路径数量: " << ospfBusinessPaths.size() << std::endl;
    std::cout << "初始下发模式: full_satellite_fib" << std::endl;
    std::cout << "Full FIB 统计: satEntries=" << fullFibResult.satelliteDestinationEntries
              << " gatewayEntries=" << fullFibResult.gatewayProjectionEntries
              << " reachablePairs=" << fullFibResult.reachableSatellitePairs
              << " unresolvedPairs=" << fullFibResult.unresolvedSatellitePairs
              << " gatewaySkipped=" << fullFibResult.gatewayProjectionSkipped << std::endl;
    std::cout << "卫星流表快照输出已移除；当前已使用 satelliteNetDevice 下发全星座流表" << std::endl;

    const std::filesystem::path dynamicFlowtableRefreshLogPath =
        dirName / "multi_ospf_link_event_flowtable_refresh.txt";
    try
    {
        std::ofstream out(dynamicFlowtableRefreshLogPath, std::ios::out | std::ios::trunc);
        if (out.is_open())
        {
            out << "[LinkEventDrivenFlowtableRefresh]\n"
                << "enabled=" << (enableLinkEventDrivenFlowtableRefresh ? "true" : "false")
                << "\n"
                << "ospfConvergenceProbeIntervalSeconds=" << ospfConvergenceProbeIntervalSeconds
                << "\n"
                << "ospfConvergenceStableSamples=" << ospfConvergenceStableSamples << "\n"
                << "ospfConvergenceTimeoutSeconds=" << ospfConvergenceTimeoutSeconds << "\n"
                << "----\n";
        }
    }
    catch (const std::exception& e)
    {
        std::cerr << "[流表刷新] 无法初始化日志文件 "
                  << dynamicFlowtableRefreshLogPath << ": " << e.what() << std::endl;
    }

    auto appendDynamicFlowtableRefreshLog =
        [dynamicFlowtableRefreshLogPath](const std::string& line) {
            try
            {
                std::ofstream out(dynamicFlowtableRefreshLogPath, std::ios::out | std::ios::app);
                if (out.is_open())
                {
                    out << line << "\n";
                }
            }
            catch (const std::exception&)
            {
            }
        };

    auto linkEventRefreshRuntime = std::make_shared<LinkEventFlowtableRefreshRuntime>();
    linkEventRefreshRuntime->lastAppliedFlowtableHash =
        HashSatelliteFlowtables(fullFibResult.satelliteFlowtables);
    {
        OspfConvergenceDigest initialDigest;
        if (CaptureOspfConvergenceDigest(satellites, &initialDigest))
        {
            linkEventRefreshRuntime->lastAppliedRouteSignatures =
                std::move(initialDigest.routeSignatures);
        }
    }

    if (enableLinkEventDrivenFlowtableRefresh)
    {
        g_linkStateChangeCallback =
            [linkEventRefreshRuntime,
             appendDynamicFlowtableRefreshLog,
             ospfConvergenceProbeIntervalSeconds,
             ospfConvergenceStableSamples,
             ospfConvergenceTimeoutSeconds,
             enableMrRsvp,
             &satellites,
             &gateways,
             &neighborPortMaps,
             &businessesExt,
             &routingFilePaths,
             &users,
             &switches,
             &allNodes,
             &mixedApps,
             &rsvpQosState,
             &gatewayAttachments,
             dirName,
             allowTopologyFallbackMrPaths,
             userAttachments](const std::string& state,
                                  double eventTimeSeconds,
                                  uint32_t nodeId,
                                  uint32_t ifIndex) {
                constexpr double kDedupEpsilonSeconds = 1e-9;

                if (linkEventRefreshRuntime->lastAcceptedEventTimeSeconds >= 0.0 &&
                    std::abs(eventTimeSeconds -
                             linkEventRefreshRuntime->lastAcceptedEventTimeSeconds) <=
                        kDedupEpsilonSeconds &&
                    state == linkEventRefreshRuntime->lastAcceptedEventState)
                {
                    linkEventRefreshRuntime->dedupIgnoredCount++;
                    appendDynamicFlowtableRefreshLog(
                        "event=dedup_ignored state=" + state + " time=" +
                        std::to_string(eventTimeSeconds) + " nodeId=" + std::to_string(nodeId) +
                        " ifIndex=" + std::to_string(ifIndex) + " dedupIgnoredCount=" +
                        std::to_string(linkEventRefreshRuntime->dedupIgnoredCount));
                    return;
                }

                linkEventRefreshRuntime->eventCount++;
                linkEventRefreshRuntime->latestEpoch++;
                const uint64_t epoch = linkEventRefreshRuntime->latestEpoch;
                linkEventRefreshRuntime->lastAcceptedEventTimeSeconds = eventTimeSeconds;
                linkEventRefreshRuntime->lastAcceptedEventState = state;

                appendDynamicFlowtableRefreshLog(
                    "event=accepted state=" + state + " time=" +
                    std::to_string(eventTimeSeconds) + " nodeId=" + std::to_string(nodeId) +
                    " ifIndex=" + std::to_string(ifIndex) + " epoch=" +
                    std::to_string(epoch) + " acceptedEventCount=" +
                    std::to_string(linkEventRefreshRuntime->eventCount));

                auto stableCount = std::make_shared<uint32_t>(0);
                auto hasLastDigest = std::make_shared<bool>(false);
                auto lastDigest = std::make_shared<OspfConvergenceDigest>();
                const double deadlineSeconds = eventTimeSeconds + ospfConvergenceTimeoutSeconds;

                auto probeFn = std::make_shared<std::function<void()>>();
                *probeFn = [linkEventRefreshRuntime,
                            appendDynamicFlowtableRefreshLog,
                            ospfConvergenceProbeIntervalSeconds,
                            ospfConvergenceStableSamples,
                            deadlineSeconds,
                            epoch,
                            eventTimeSeconds,
                            enableMrRsvp,
                            state,
                            stableCount,
                            hasLastDigest,
                            lastDigest,
                            &satellites,
                            &gateways,
                            &neighborPortMaps,
                            &businessesExt,
                            &routingFilePaths,
                            &users,
                            &switches,
                            &allNodes,
                            &mixedApps,
                            &rsvpQosState,
                            &gatewayAttachments,
                            dirName,
                            allowTopologyFallbackMrPaths,
                            userAttachments,
                            probeFn]() mutable {
                    if (epoch != linkEventRefreshRuntime->latestEpoch)
                    {
                        return;
                    }

                    const double nowSeconds = Simulator::Now().GetSeconds();
                    OspfConvergenceDigest currentDigest;
                    const bool digestValid = CaptureOspfConvergenceDigest(satellites, &currentDigest);
                    if (digestValid && *hasLastDigest &&
                        IsOspfConvergenceDigestStable(*lastDigest, currentDigest))
                    {
                        (*stableCount)++;
                    }
                    else if (digestValid)
                    {
                        *lastDigest = currentDigest;
                        *hasLastDigest = true;
                        *stableCount = 1;
                    }
                    else
                    {
                        *hasLastDigest = false;
                        *stableCount = 0;
                    }

                    if (digestValid && *stableCount >= ospfConvergenceStableSamples)
                    {
                        linkEventRefreshRuntime->convergenceSuccessCount++;
                        const double convergenceDelaySeconds =
                            std::max(0.0, nowSeconds - eventTimeSeconds);
                        linkEventRefreshRuntime->lastConvergenceDelaySeconds =
                            convergenceDelaySeconds;
                        linkEventRefreshRuntime->convergenceMeasuredCount++;
                        linkEventRefreshRuntime->sumConvergenceDelaySeconds +=
                            convergenceDelaySeconds;
                        linkEventRefreshRuntime->minConvergenceDelaySeconds =
                            std::min(linkEventRefreshRuntime->minConvergenceDelaySeconds,
                                     convergenceDelaySeconds);
                        linkEventRefreshRuntime->maxConvergenceDelaySeconds =
                            std::max(linkEventRefreshRuntime->maxConvergenceDelaySeconds,
                                     convergenceDelaySeconds);
                        linkEventRefreshRuntime->convergenceDelaySamples.push_back(
                            convergenceDelaySeconds);
                        if (state == "down")
                        {
                            linkEventRefreshRuntime->convergenceDelayDownSamples.push_back(
                                convergenceDelaySeconds);
                        }
                        else if (state == "up")
                        {
                            linkEventRefreshRuntime->convergenceDelayUpSamples.push_back(
                                convergenceDelaySeconds);
                        }

                        uint32_t changedRouterCount = 0;
                        if (!linkEventRefreshRuntime->lastAppliedRouteSignatures.empty())
                        {
                            changedRouterCount = CountChangedHashes(
                                linkEventRefreshRuntime->lastAppliedRouteSignatures,
                                currentDigest.routeSignatures);
                        }
                        else
                        {
                            changedRouterCount = currentDigest.routeSignatures.size();
                        }

                        std::unordered_map<int, std::vector<int>> refreshedBusinessPaths;
                        const auto neighborProbe =
                            OspfProbeHelper::ProbeSatelliteNeighborMappings(satellites);
                        const auto bridgeTable = OspfReadonlyBridgeHelper::BuildBridgeTable(
                            satellites, neighborProbe, neighborPortMaps);
                        const auto candidateSummary =
                            OspfReadonlyBridgeHelper::BuildCandidateBusinessPaths(
                                businessesExt,
                                routingFilePaths,
                                bridgeTable,
                                UserToSatelliteMap,
                                GatewayToSatelliteMap,
                                satellites.GetN(),
                                users.GetN(),
                                gateways.GetN(),
                                &refreshedBusinessPaths,
                                businessesExt.size());
                        if (candidateSummary.candidatePathCount != businessesExt.size() ||
                            refreshedBusinessPaths.size() != businessesExt.size())
                        {
                            linkEventRefreshRuntime->flowtableBuildFailureCount++;
                            appendDynamicFlowtableRefreshLog(
                                "event=apply_failed reason=incomplete_bridge_paths epoch=" +
                                std::to_string(epoch) + " now=" + std::to_string(nowSeconds) +
                                " eventTime=" + std::to_string(eventTimeSeconds) +
                                " convergenceDelaySeconds=" +
                                std::to_string(convergenceDelaySeconds) +
                                " candidatePathCount=" +
                                std::to_string(candidateSummary.candidatePathCount) +
                                " pathMapSize=" +
                                std::to_string(refreshedBusinessPaths.size()) +
                                " businesses=" + std::to_string(businessesExt.size()));
                            return;
                        }

                        auto refreshedFibResult = BuildFullSatelliteFibFromBridgeTable(
                            satellites,
                            gateways,
                            users,
                            bridgeTable,
                            GatewayToSatelliteMap,
                            UserToSatelliteMap,
                            gatewayAttachments,
                            userAttachments);
                        const uint64_t refreshedFlowtableHash =
                            HashSatelliteFlowtables(refreshedFibResult.satelliteFlowtables);
                        if (refreshedFlowtableHash ==
                            linkEventRefreshRuntime->lastAppliedFlowtableHash)
                        {
                            linkEventRefreshRuntime->flowtableNoChangeSkipCount++;
                            linkEventRefreshRuntime->lastAppliedRouteSignatures =
                                std::move(currentDigest.routeSignatures);
                            appendDynamicFlowtableRefreshLog(
                                "event=converged_no_apply state=" + state + " epoch=" +
                                std::to_string(epoch) + " now=" + std::to_string(nowSeconds) +
                                " eventTime=" + std::to_string(eventTimeSeconds) +
                                " convergenceDelaySeconds=" +
                                std::to_string(convergenceDelaySeconds) +
                                " stableCount=" + std::to_string(*stableCount) +
                                " changedRouterCount=" +
                                std::to_string(changedRouterCount) +
                                " noChangeSkipCount=" +
                                std::to_string(
                                    linkEventRefreshRuntime->flowtableNoChangeSkipCount));
                            return;
                        }

                        if (enableMrRsvp)
                        {
                            RefreshHighPriorityMrDataPlaneFromExplicitPaths(
                                mixedApps,
                                refreshedBusinessPaths,
                                allNodes,
                                rsvpQosState,
                                refreshedFibResult.satelliteFlowtables,
                                dirName / "high_priority_mr_rsvp_dataplane_refresh_dynamic.txt",
                                allowTopologyFallbackMrPaths);
                        }

                        InstallFullSatelliteFib(
                            switches, satellites.GetN(), refreshedFibResult.satelliteFlowtables);
                        linkEventRefreshRuntime->lastAppliedFlowtableHash = refreshedFlowtableHash;
                        linkEventRefreshRuntime->lastAppliedRouteSignatures =
                            std::move(currentDigest.routeSignatures);
                        linkEventRefreshRuntime->flowtableApplyCount++;
                        appendDynamicFlowtableRefreshLog(
                            "event=converged_apply state=" + state + " epoch=" +
                            std::to_string(epoch) + " now=" + std::to_string(nowSeconds) +
                            " eventTime=" + std::to_string(eventTimeSeconds) +
                            " convergenceDelaySeconds=" +
                            std::to_string(convergenceDelaySeconds) +
                            " stableCount=" + std::to_string(*stableCount) +
                            " changedRouterCount=" +
                            std::to_string(changedRouterCount) +
                            " applyCount=" +
                            std::to_string(linkEventRefreshRuntime->flowtableApplyCount));
                        return;
                    }

                    if (nowSeconds >= deadlineSeconds)
                    {
                        linkEventRefreshRuntime->convergenceTimeoutCount++;
                        appendDynamicFlowtableRefreshLog(
                            "event=convergence_timeout state=" + state + " epoch=" +
                            std::to_string(epoch) + " now=" + std::to_string(nowSeconds) +
                            " eventTime=" + std::to_string(eventTimeSeconds) +
                            " waitedSeconds=" +
                            std::to_string(std::max(0.0, nowSeconds - eventTimeSeconds)) +
                            " stableCount=" + std::to_string(*stableCount) +
                            " timeoutCount=" +
                            std::to_string(linkEventRefreshRuntime->convergenceTimeoutCount));
                        return;
                    }

                    Simulator::Schedule(Seconds(ospfConvergenceProbeIntervalSeconds), *probeFn);
                };

                Simulator::Schedule(Seconds(ospfConvergenceProbeIntervalSeconds), *probeFn);
            };
    }
    else
    {
        g_linkStateChangeCallback = LinkStateChangeCallback();
    }

    if (enableMrRsvp)
    {
        std::cout << "[MR-RSVP-QoS回填] 已关闭：显式MR数据面刷新已经安装路径QoS预留"
                  << std::endl;
    }

    g_highPriorityTraceFlowIds.clear();
    g_highPriorityTraceSessionIds.clear();
    g_highPriorityForwardTraceRecords.clear();
    g_highPriorityQdiscQueueTraceByHop.clear();
    for (const auto& flow : mixedApps.highPriorityFlows)
    {
        g_highPriorityTraceFlowIds.insert(flow.flowId);
        if (enableMrRsvp)
        {
            for (uint32_t pathId = 1; pathId <= std::max<uint32_t>(1u, flow.pathCount); ++pathId)
            {
                g_highPriorityTraceFlowIds.insert(GetMrDataPlaneFlowIdLocal(flow.flowId, pathId));
                g_highPriorityTraceSessionIds.insert(GetMrChildSessionIdLocal(flow.sessionId, pathId));
            }
        }
        else
        {
            g_highPriorityTraceSessionIds.insert(flow.sessionId);
        }
    }
    satelliteNetDevice::SetForwardTraceCallback(&RecordHighPrioritySatelliteForwardTrace);
    groundNetDevice::SetForwardTraceCallback(&RecordHighPriorityGroundForwardTrace);
    if (!mgtEnableExternalEmuMrInput)
    {
        InstallMrSourceFirstHopTrace(allNodes);
    }
    else
    {
        std::cout << "[MR源端第一跳诊断] legacy node158 first-hop trace disabled for external MGT mode"
                  << std::endl;
    }

    std::cout << "初始流表下发完成，准备进入MGT实时仿真阶段。" << std::endl;

    const double simulationStopTimeSeconds = businessStartOffsetSeconds + simulate_end + 20.0;
    const double externalReceiveStopWarningTimeSeconds = simulationStopTimeSeconds - 30.0;
    if (externalReceiveStopWarningTimeSeconds >= Simulator::Now().GetSeconds() &&
        externalReceiveStopWarningTimeSeconds >= 0.0)
    {
        Simulator::Schedule(Seconds(externalReceiveStopWarningTimeSeconds),
                            [&externalRuntime, &externalUserRuntime, simulationStopTimeSeconds]() {
                                PrintMgtExternalInputReceiveStopNotice(externalRuntime,
                                                                       externalUserRuntime,
                                                                       simulationStopTimeSeconds,
                                                                       false);
                            });
    }
    const double externalReceiveStopFinalNoticeTimeSeconds =
        std::max(0.0, simulationStopTimeSeconds - 0.001);
    if (externalReceiveStopFinalNoticeTimeSeconds >= Simulator::Now().GetSeconds())
    {
        Simulator::Schedule(Seconds(externalReceiveStopFinalNoticeTimeSeconds),
                            [&externalRuntime, &externalUserRuntime, simulationStopTimeSeconds]() {
                                PrintMgtExternalInputReceiveStopNotice(externalRuntime,
                                                                       externalUserRuntime,
                                                                       simulationStopTimeSeconds,
                                                                       true);
                            });
    }

    Simulator::Stop(Seconds(simulationStopTimeSeconds));
    Simulator::Run();

    PrintExternalMrRuntimeFinalSummary(
        externalRuntime.destinationType == ExternalMgtDestinationType::GATEWAY ? "地面站业务流" : "用户业务流",
        externalRuntime);
    PrintExternalMrRuntimeFinalSummary("用户业务流", externalUserRuntime);
    PrintExternalMrOverallFinalSummary(externalRuntime, externalUserRuntime);

    if (enableLinkEventDrivenFlowtableRefresh)
    {
        const auto computeAverage = [](const std::vector<double>& values) -> double {
            if (values.empty())
            {
                return -1.0;
            }
            double sum = 0.0;
            for (double v : values)
            {
                sum += v;
            }
            return sum / static_cast<double>(values.size());
        };
        const double avgDelaySeconds =
            linkEventRefreshRuntime->convergenceMeasuredCount == 0
                ? -1.0
                : (linkEventRefreshRuntime->sumConvergenceDelaySeconds /
                   static_cast<double>(linkEventRefreshRuntime->convergenceMeasuredCount));
        const double minDelaySeconds =
            linkEventRefreshRuntime->convergenceMeasuredCount == 0
                ? -1.0
                : linkEventRefreshRuntime->minConvergenceDelaySeconds;
        const double maxDelaySeconds =
            linkEventRefreshRuntime->convergenceMeasuredCount == 0
                ? -1.0
                : linkEventRefreshRuntime->maxConvergenceDelaySeconds;
        const double downAvgDelaySeconds =
            computeAverage(linkEventRefreshRuntime->convergenceDelayDownSamples);
        const double upAvgDelaySeconds =
            computeAverage(linkEventRefreshRuntime->convergenceDelayUpSamples);

        appendDynamicFlowtableRefreshLog(
            "summary eventCount=" + std::to_string(linkEventRefreshRuntime->eventCount) +
            " dedupIgnoredCount=" +
            std::to_string(linkEventRefreshRuntime->dedupIgnoredCount) +
            " convergenceSuccessCount=" +
            std::to_string(linkEventRefreshRuntime->convergenceSuccessCount) +
            " convergenceTimeoutCount=" +
            std::to_string(linkEventRefreshRuntime->convergenceTimeoutCount) +
            " convergenceMeasuredCount=" +
            std::to_string(linkEventRefreshRuntime->convergenceMeasuredCount) +
            " avgConvergenceDelaySeconds=" + std::to_string(avgDelaySeconds) +
            " minConvergenceDelaySeconds=" + std::to_string(minDelaySeconds) +
            " maxConvergenceDelaySeconds=" + std::to_string(maxDelaySeconds) +
            " downAvgConvergenceDelaySeconds=" + std::to_string(downAvgDelaySeconds) +
            " upAvgConvergenceDelaySeconds=" + std::to_string(upAvgDelaySeconds) +
            " flowtableApplyCount=" +
            std::to_string(linkEventRefreshRuntime->flowtableApplyCount) +
            " flowtableNoChangeSkipCount=" +
            std::to_string(linkEventRefreshRuntime->flowtableNoChangeSkipCount) +
            " flowtableBuildFailureCount=" +
            std::to_string(linkEventRefreshRuntime->flowtableBuildFailureCount));
    }
    satelliteNetDevice::SetForwardTraceCallback(nullptr);
    groundNetDevice::SetForwardTraceCallback(nullptr);
    g_linkStateChangeCallback = LinkStateChangeCallback();

    std::cout << "仿真结束" << std::endl;

    std::ofstream mgtSummary(dirName / "mgt_realtime_summary.txt",
                            std::ios::out | std::ios::trunc);
    if (mgtSummary.is_open())
    {
        mgtSummary << "[MGT实时仿真结束汇总]\n";
        mgtSummary << "scenario=multi_mr_rsvp_mgt\n";
        mgtSummary << "internalBusinessTraffic=disabled\n";
        mgtSummary << "normalInternalFlowCount=0\n";
        mgtSummary << "highPriorityInternalFlowCount=0\n";
        mgtSummary << "enableMrRsvp=" << (enableMrRsvp ? "true" : "false") << "\n";
        mgtSummary << "enableRealtime=" << (enableRealtime ? "true" : "false") << "\n";
        mgtSummary << "realtimeSynchronizationMode=" << realtimeSynchronizationMode << "\n";
        mgtSummary << "realtimeHardLimitMs=" << realtimeHardLimitMs << "\n";
        mgtSummary << "mgtEnableExternalPacketInput="
                   << (mgtEnableExternalPacketInput ? "true" : "false") << "\n";
        mgtSummary << "mgtEnableExternalEmuMrInput="
                   << (mgtEnableExternalEmuMrInput ? "true" : "false") << "\n";
        mgtSummary << "simulateEndSeconds=" << simulate_end << "\n";
        if (mgtEnableExternalEmuMrInput)
        {
            mgtSummary << "note=No internal fixed-rate MyUdpClient/MyUdpServer traffic sources were installed; external-driven RsvpTaggedUdpClient/RsvpMrUdpReceiver may be installed only after external MGT input triggers MR-RSVP.\n";
        }
        else
        {
            mgtSummary << "note=No MyUdpClient/MyUdpServer/RsvpTaggedUdpClient/RsvpMrUdpReceiver traffic applications were installed by this scenario.\n";
        }
    }

    if (!mgtEnableExternalEmuMrInput)
    {
        WriteMrSourceFirstHopTrace(dirName / "multi_mr_source_first_hop_trace.csv",
                                   dirName / "multi_mr_source_first_hop_summary.txt",
                                   enableMrRsvp,
                                   enableTargetedLinkFailure,
                                   targetFailureSrcNodeId,
                                   targetFailureDstNodeId,
                                   targetFailureDownSeconds,
                                   targetFailureUpSeconds);
    }
    else
    {
        std::cout << "[MR源端第一跳诊断] legacy node158 first-hop trace summary disabled for external MGT mode"
                  << std::endl;
    }
    WriteMrSourceRouteFixSummary(dirName / "mr_source_route_fix_summary.txt",
                                 targetMrSourceRouting,
                                 targetMrSourceRoutingInstalled);
    WriteRoutingChainSummary(dirName / "routing_chain_summary.txt", allNodes, 158u);
    WriteQueueModeSummary(dirName / "queue_mode_summary.txt",
                          enableMrRsvp,
                          fifoQueueDiscSummary,
                          rsvpSessionQueueDiscCount,
                          enableMrRsvp && rsvpQosState != nullptr,
                          mixedApps);
    if (enableMrRsvp)
    {
        WriteHighPriorityQdiscQueueTrace(
            dirName / "multi_high_priority_qdisc_queue_trace.csv",
            dirName / "multi_high_priority_qdisc_queue_trace_summary.txt",
            g_highPriorityQdiscQueueTraceByHop);
    }
    WriteHighPriorityForwardTrace(
        dirName / "multi_high_priority_forward_trace.csv",
        dirName / "multi_high_priority_forward_trace_summary.txt",
        g_highPriorityForwardTraceRecords);

    std::cout << "[MGT实时仿真] 已跳过普通/高优先级内部业务端到端tx/rx/loss/delay统计。"
              << std::endl;

    std::ofstream file("gsl_count.txt");

    // ===== 高优先级 MR-RSVP 接收与副本统计已写入 two_class_traffic_stats.txt =====

    // Simulator::Destroy();
    //记录结束时间
    auto end_time = std::chrono::high_resolution_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::seconds>(end_time - start_time);
    std::cout << "仿真时间: " << duration.count() << "秒" << std::endl;
    return 0;
}

void
printtime()
{
    std::cout << "Time  " << Simulator::Now().GetSeconds() << std::endl;
    Simulator::Schedule(Seconds(g_printTimeIntervalSeconds), &printtime);
}
