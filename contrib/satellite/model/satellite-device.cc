#include "satellite-device.h"
#include "device-packet-helpers.h"

#include "ns3/flow-id-tag.h"
#include "ns3/ipv4-header.h"
#include "ns3/log.h"
#include "ns3/mpi-interface.h"
#include "ns3/seq-ts-header.h"
#include "ns3/simulator.h"
#include "ns3/tcp-l4-protocol.h"
#include "ns3/udp-header.h"
#include "ns3/udp-l4-protocol.h"

#include <algorithm>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("satelliteNetDevice");

NS_OBJECT_ENSURE_REGISTERED(satelliteNetDevice);
satelliteNetDevice::ForwardTraceCallback satelliteNetDevice::m_forwardTraceCallback;

namespace
{

static bool enableMgtSatdevEntryDiag = false;

bool
IsMgtDiagFlow(uint32_t flowId)
{
    return flowId == 300u || flowId == 30001u || flowId == 30002u || flowId == 30003u;
}

bool
IsMgtSatdevEntryDiagFlow(uint32_t flowId)
{
    return flowId == 0u || flowId == 1u || flowId == 101u || flowId == 102u || flowId == 103u ||
           IsMgtDiagFlow(flowId);
}

bool
IsMgtExternalMrChildFlowForDeviceDiag(uint32_t flowId)
{
    return flowId == 30001u || flowId == 30002u || flowId == 30003u;
}

struct MgtDiagFlowIds
{
    uint32_t packetFlowId{0};
    bool hasFlowIdTag{false};
    uint32_t flowIdTag{9999999};
};

MgtDiagFlowIds
GetMgtDiagFlowIds(Ptr<const Packet> packet)
{
    MgtDiagFlowIds ids;
    if (!packet)
    {
        return ids;
    }
    ids.packetFlowId = packet->FlowID;
    FlowIdTag tag;
    ids.hasFlowIdTag = packet->PeekPacketTag(tag);
    if (ids.hasFlowIdTag)
    {
        ids.flowIdTag = tag.GetFlowId();
    }
    return ids;
}

bool
ShouldPrintMgtFlowtableDiag(const MgtDiagFlowIds& ids, uint32_t resolvedFlowId)
{
    return IsMgtDiagFlow(ids.packetFlowId) || IsMgtDiagFlow(ids.flowIdTag) ||
           IsMgtDiagFlow(resolvedFlowId);
}

bool
ShouldPrintMgtExternalMrChildDeviceDiag(const MgtDiagFlowIds& ids, uint32_t resolvedFlowId)
{
    return IsMgtExternalMrChildFlowForDeviceDiag(ids.packetFlowId) ||
           IsMgtExternalMrChildFlowForDeviceDiag(ids.flowIdTag) ||
           IsMgtExternalMrChildFlowForDeviceDiag(resolvedFlowId);
}

bool
IsMgtPrimaryPathNode(uint32_t nodeId)
{
    switch (nodeId)
    {
    case 0:
    case 1:
    case 2:
    case 3:
    case 136:
    case 121:
    case 120:
    case 119:
    case 118:
    case 117:
    case 116:
    case 808:
        return true;
    default:
        return false;
    }
}

uint32_t
PeekIpv4ProtocolForMgtDiag(Ptr<const Packet> packet)
{
    if (!packet)
    {
        return 0;
    }
    Ipv4Header header;
    if (packet->PeekHeader(header) == 0)
    {
        return 0;
    }
    return header.GetProtocol();
}

void
PrintMgtSatdevEntryDiag(Ptr<Node> node,
                        uint32_t devIf,
                        const std::string& func,
                        Ptr<const Packet> packet)
{
    if (!enableMgtSatdevEntryDiag)
    {
        return;
    }

    static uint32_t totalCount = 0;
    static uint32_t timeWindowCount = 0;
    static uint32_t childFlowCount = 0;
    const double now = Simulator::Now().GetSeconds();
    const uint32_t nodeId = node ? node->GetId() : UINT32_MAX;
    const MgtDiagFlowIds ids = GetMgtDiagFlowIds(packet);
    if (!IsMgtSatdevEntryDiagFlow(ids.packetFlowId) &&
        !(ids.hasFlowIdTag && IsMgtSatdevEntryDiagFlow(ids.flowIdTag)))
    {
        return;
    }
    const bool isChildFlow = ShouldPrintMgtExternalMrChildDeviceDiag(ids, 0);
    const bool inTimeWindow = now >= 75.0 && now <= 82.0 && timeWindowCount < 50;
    if (!isChildFlow &&
        (totalCount >= 200 ||
        !(IsMgtPrimaryPathNode(nodeId) || ids.packetFlowId != 0 || ids.hasFlowIdTag ||
          inTimeWindow)))
    {
        return;
    }
    if (isChildFlow)
    {
        if (childFlowCount >= 1000)
        {
            return;
        }
        ++childFlowCount;
    }
    if (inTimeWindow)
    {
        ++timeWindowCount;
    }
    ++totalCount;
    std::cout << "[MGT-DIAG][SATDEV-ENTRY] time=" << now
              << " node=" << nodeId
              << " devIf=" << devIf
              << " func=" << func
              << " packetSize=" << (packet ? packet->GetSize() : 0)
              << " packetFlowId=" << ids.packetFlowId
              << " hasFlowIdTag=" << (ids.hasFlowIdTag ? "true" : "false")
              << " flowIdTag=" << ids.flowIdTag
              << " protocol=" << PeekIpv4ProtocolForMgtDiag(packet)
              << std::endl;
}

struct MgtTxPeerInfo
{
    bool hasChannel{false};
    std::string peerNodeId{"NA"};
    std::string peerDevIf{"NA"};
};

MgtTxPeerInfo
InspectMgtTxPeer(Ptr<NetDevice> outDevice, Ptr<Node> selfNode)
{
    MgtTxPeerInfo info;
    if (!outDevice)
    {
        return info;
    }
    Ptr<Channel> channel = outDevice->GetChannel();
    info.hasChannel = channel != nullptr;
    if (!channel)
    {
        return info;
    }
    for (uint32_t i = 0; i < channel->GetNDevices(); ++i)
    {
        Ptr<NetDevice> peerDev = channel->GetDevice(i);
        if (!peerDev || peerDev == outDevice)
        {
            continue;
        }
        Ptr<Node> peerNode = peerDev->GetNode();
        if (peerNode && peerNode != selfNode)
        {
            info.peerNodeId = std::to_string(peerNode->GetId());
            info.peerDevIf = std::to_string(peerDev->GetIfIndex());
            return info;
        }
    }
    return info;
}

bool
TryResolvePeerDeviceAddressForFlowtableForward(Ptr<NetDevice> outDevice,
                                               Ptr<Node> selfNode,
                                               uint32_t expectedNextNodeId,
                                               Address& peerAddress,
                                               uint32_t& peerNodeId,
                                               uint32_t& peerDevIf)
{
    peerNodeId = UINT32_MAX;
    peerDevIf = UINT32_MAX;
    if (expectedNextNodeId == UINT32_MAX)
    {
        return false;
    }
    if (!outDevice)
    {
        return false;
    }
    Ptr<Channel> channel = outDevice->GetChannel();
    if (!channel)
    {
        return false;
    }
    for (uint32_t i = 0; i < channel->GetNDevices(); ++i)
    {
        Ptr<NetDevice> peerDev = channel->GetDevice(i);
        if (!peerDev || peerDev == outDevice)
        {
            continue;
        }
        Ptr<Node> peerNode = peerDev->GetNode();
        if (!peerNode || peerNode == selfNode)
        {
            continue;
        }
        if (peerNodeId == UINT32_MAX)
        {
            peerNodeId = peerNode->GetId();
            peerDevIf = peerDev->GetIfIndex();
        }
        if (peerNode->GetId() != expectedNextNodeId)
        {
            continue;
        }
        peerAddress = peerDev->GetAddress();
        peerNodeId = peerNode->GetId();
        peerDevIf = peerDev->GetIfIndex();
        return true;
    }
    return false;
}

void
PrintMgtFlowtableDropDiag(Ptr<Node> node,
                          uint32_t inDevIf,
                          int outport,
                          const std::string& outDevIf,
                          const MgtDiagFlowIds& ids,
                          uint32_t resolvedFlowId,
                          Ptr<const Packet> packet,
                          const std::string& reason)
{
    if (!ShouldPrintMgtExternalMrChildDeviceDiag(ids, resolvedFlowId))
    {
        return;
    }
    std::cout << "[MGT-DIAG][FLOWTABLE-DROP] time=" << Simulator::Now().GetSeconds()
              << " node=" << (node ? node->GetId() : UINT32_MAX)
              << " reason=" << reason
              << " resolvedFlowId=" << resolvedFlowId
              << " packetFlowId=" << ids.packetFlowId
              << " flowIdTag=" << ids.flowIdTag
              << " outport=" << outport
              << " outDevIf=" << outDevIf
              << " packetSize=" << (packet ? packet->GetSize() : 0)
              << " inDevIf=" << inDevIf
              << std::endl;
}

void
PrintMgtFlowtableConsumeDiag(Ptr<Node> node,
                             const MgtDiagFlowIds& ids,
                             uint32_t resolvedFlowId,
                             int outport,
                             int expectedNextNodeId,
                             const std::string& reason,
                             bool sendResult,
                             bool drop)
{
    if (!ShouldPrintMgtExternalMrChildDeviceDiag(ids, resolvedFlowId))
    {
        return;
    }
    std::cout << "[MGT-DIAG][" << (drop ? "FLOWTABLE-CONSUME-DROP" : "FLOWTABLE-CONSUME")
              << "] time=" << Simulator::Now().GetSeconds()
              << " node=" << (node ? node->GetId() : UINT32_MAX)
              << " resolvedFlowId=" << resolvedFlowId
              << " packetFlowId=" << ids.packetFlowId
              << " flowIdTag=" << ids.flowIdTag
              << " reason=" << reason
              << " outport=" << outport
              << " expectedNextNodeId="
              << (expectedNextNodeId >= 0 ? std::to_string(expectedNextNodeId) : "NA")
              << " sendResult=" << (sendResult ? "true" : "false")
              << std::endl;
}

void
PrintMgtFlowtableFallthroughDiag(Ptr<Node> node,
                                 const MgtDiagFlowIds& ids,
                                 uint32_t resolvedFlowId,
                                 const std::string& reason)
{
    if (!ShouldPrintMgtExternalMrChildDeviceDiag(ids, resolvedFlowId))
    {
        return;
    }
    std::cout << "[MGT-DIAG][FLOWTABLE-FALLTHROUGH] time=" << Simulator::Now().GetSeconds()
              << " node=" << (node ? node->GetId() : UINT32_MAX)
              << " resolvedFlowId=" << resolvedFlowId
              << " packetFlowId=" << ids.packetFlowId
              << " flowIdTag=" << ids.flowIdTag
              << " reason=" << reason
              << std::endl;
}

std::string
MgtPacketTypeToString(NetDevice::PacketType packetType)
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

bool
TryGetMgtMac48Address(const Address& address, Mac48Address& out)
{
    if (!Mac48Address::IsMatchingType(address))
    {
        return false;
    }
    out = Mac48Address::ConvertFrom(address);
    return true;
}

std::string
MgtAddressToString(const Address& address)
{
    Mac48Address mac;
    if (!TryGetMgtMac48Address(address, mac))
    {
        return "NA";
    }
    std::ostringstream oss;
    oss << mac;
    return oss.str();
}

bool
ShouldAcceptMgtExternalMrL2Frame(Ptr<NetDevice> netdev,
                                 const Address& dst,
                                 NetDevice::PacketType packetType,
                                 std::string& reason)
{
    if (!netdev)
    {
        reason = "netdev_missing";
        return false;
    }

    Mac48Address dstMac;
    Mac48Address selfMac;
    const bool hasDstMac = TryGetMgtMac48Address(dst, dstMac);
    const bool hasSelfMac = TryGetMgtMac48Address(netdev->GetAddress(), selfMac);
    if (hasDstMac && hasSelfMac)
    {
        if (dstMac == selfMac)
        {
            reason = "dst_mac_matches_port";
            return true;
        }

        if (dstMac == Mac48Address("ff:ff:ff:ff:ff:ff"))
        {
            reason = "dst_mac_broadcast";
            return true;
        }

        if (netdev->IsBroadcast())
        {
            Mac48Address broadcastMac;
            if (TryGetMgtMac48Address(netdev->GetBroadcast(), broadcastMac) &&
                dstMac == broadcastMac)
            {
                reason = "dst_mac_matches_device_broadcast";
                return true;
            }
        }

        if (packetType == NetDevice::PACKET_MULTICAST)
        {
            reason = "packet_type_multicast";
            return true;
        }

        reason = (packetType == NetDevice::PACKET_OTHERHOST)
                     ? "otherhost_dst_mac_mismatch"
                     : "dst_mac_mismatch";
        return false;
    }

    if (packetType == NetDevice::PACKET_HOST)
    {
        reason = "packet_type_host_no_mac";
        return true;
    }
    if (packetType == NetDevice::PACKET_BROADCAST)
    {
        reason = "packet_type_broadcast_no_mac";
        return true;
    }
    if (packetType == NetDevice::PACKET_MULTICAST)
    {
        reason = "packet_type_multicast_no_mac";
        return true;
    }

    reason = "packet_type_otherhost_no_mac";
    return false;
}

void
PrintMgtSatdevL2FilterDiag(Ptr<Node> node,
                           uint32_t switchIf,
                           Ptr<NetDevice> netdev,
                           const MgtDiagFlowIds& ids,
                           uint32_t resolvedFlowId,
                           const Address& src,
                           const Address& dst,
                           NetDevice::PacketType packetType,
                           const std::string& reason,
                           bool accepted)
{
    if (!ShouldPrintMgtExternalMrChildDeviceDiag(ids, resolvedFlowId))
    {
        return;
    }

    static uint32_t l2FilterDiagCount = 0;
    if (l2FilterDiagCount >= 2000)
    {
        return;
    }
    ++l2FilterDiagCount;

    std::cout << "[MGT-DIAG][" << (accepted ? "SATDEV-L2-ACCEPT" : "SATDEV-L2-DROP")
              << "] time=" << Simulator::Now().GetSeconds()
              << " node=" << (node ? node->GetId() : UINT32_MAX)
              << " switchIf=" << switchIf
              << " portDevIf=" << (netdev ? std::to_string(netdev->GetIfIndex()) : "NA")
              << " packetFlowId=" << ids.packetFlowId
              << " hasFlowIdTag=" << (ids.hasFlowIdTag ? "true" : "false")
              << " flowIdTag=" << ids.flowIdTag
              << " resolvedFlowId=" << resolvedFlowId
              << " packetType=" << MgtPacketTypeToString(packetType)
              << " src=" << MgtAddressToString(src)
              << " dst=" << MgtAddressToString(dst)
              << " self=" << (netdev ? MgtAddressToString(netdev->GetAddress()) : "NA")
              << " reason=" << reason
              << std::endl;
}


} // namespace

TypeId
satelliteNetDevice::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::satelliteNetDevice")
            .SetParent<NetDevice>()
            .SetGroupName("satellite")
            .AddConstructor<satelliteNetDevice>()
            .AddAttribute("FlowTableLookupDelay",
                          "A real switch will have an overhead for looking up in the flow table. "
                          "For the default, we simulate a standard TCAM on an FPGA.",
                          TimeValue(NanoSeconds(30)),
                          MakeTimeAccessor(&satelliteNetDevice::m_lookupDelay),
                          MakeTimeChecker())
            .AddAttribute("Flags", // Note: The Controller can configure this value, overriding the
                                   // user's setting.
                          "Flags to turn different functionality on/off, such as whether to inform "
                          "the controller when a flow expires, or how to handle fragments.",
                          UintegerValue(0), // Look at the ofp_config_flags enum in
                                            // openflow/include/openflow.h for options.
                          MakeUintegerAccessor(&satelliteNetDevice::m_flags),
                          MakeUintegerChecker<uint16_t>());
    return tid;
}

void
satelliteNetDevice::SetForwardTraceCallback(ForwardTraceCallback callback)
{
    m_forwardTraceCallback = std::move(callback);
}

satelliteNetDevice::satelliteNetDevice()
    : m_node(nullptr),
      m_ifIndex(0),
      m_mtu(0xffff),
      m_tokenBucketCapacity(62500000 * 4), // 4*500Mbps = 2000Mbps = 250MB/s = 250000000字节/秒
      m_tokenBucketTokens(62500000 * 4),   // 初始令牌数量等于容量
      m_lastTokenUpdate(Simulator::Now()),
      m_tokenRate(62500000 * 4), // 令牌产生速率：4*500Mbps = 2000Mbps = 250MB/s = 250000000字节/秒
      m_droppedPackets(0),       // 初始化丢包计数
      m_totalReceivedPackets(0), // 初始化总接收包计数
      droppacketcount(nullptr)
{
    NS_LOG_FUNCTION_NOARGS();

    m_channel = CreateObject<BridgeChannel>();
    // time_init(); // OFSI's clock; needed to use the buffer storage system.
    // // m_lastTimeout = time_now ();

    m_ports.reserve(MAX_PORTS);
    m_flowTable = std::make_unique<FlowTable>();
}

satelliteNetDevice::~satelliteNetDevice()
{
    NS_LOG_FUNCTION_NOARGS();
}

void
satelliteNetDevice::DoDispose()
{
    NS_LOG_FUNCTION_NOARGS();

    for (auto b = m_ports.begin(), e = m_ports.end(); b != e; b++)
    {
        // SendPortStatus(*b, OFPPR_DELETE);
        b->netdev = nullptr;
    }
    m_ports.clear();
    m_portIndexCache.clear();
    m_channel = nullptr;
    m_node = nullptr;
    m_flowTable.reset();
    NetDevice::DoDispose();
}

int
satelliteNetDevice::AddSwitchPort(Ptr<NetDevice> switchPort)
{
    // 获取设备的 IP 地址（通过接口索引）
    // uint32_t ifaceIndex = ipv4->GetInterfaceForDevice(switchPort);  // 获取设备的接口索引
    // Ipv4InterfaceAddress ifaceAddr = ipv4->GetAddress(ifaceIndex, 0);
    // Ipv4Address ipAddress = ifaceAddr.GetLocal();
    // std::cout << "Device's IP: " << ipAddress << std::endl;
    NS_LOG_FUNCTION_NOARGS();
    NS_ASSERT(switchPort != this);
    if (!Mac48Address::IsMatchingType(switchPort->GetAddress()))
    {
        NS_FATAL_ERROR("Device does not support eui 48 addresses: cannot be added to switch.");
    }
    if (m_address == Mac48Address())
    {
        m_address = Mac48Address::ConvertFrom(switchPort->GetAddress());
    }

    if (m_ports.size() < MAX_PORTS)
    {
        sat::Port p;
        p.config = 0;
        p.netdev = switchPort;
        p.isGslPort = switchPort->GetInstanceTypeId().GetName().find("GSLNetDevice") !=
                      std::string::npos;
        m_ports.push_back(p);
        m_portIndexCache[PeekPointer(switchPort)] = m_ports.size() - 1;

        NS_LOG_DEBUG("RegisterProtocolHandler for " << switchPort->GetInstanceTypeId().GetName());
        m_node->RegisterProtocolHandler(MakeCallback(&satelliteNetDevice::ReceiveFromDevice, this),
                                        0,
                                        switchPort,
                                        true);
        m_channel->AddChannel(switchPort->GetChannel());
    }
    else
    {
        return EXFULL;
    }

    return 0;
}

void
satelliteNetDevice::SetIfIndex(const uint32_t index)
{
    NS_LOG_FUNCTION_NOARGS();
    m_ifIndex = index;
}

// 接口索引
uint32_t
satelliteNetDevice::GetIfIndex() const
{
    NS_LOG_FUNCTION_NOARGS();
    return m_ifIndex;
}

Ptr<Channel>
satelliteNetDevice::GetChannel() const
{
    NS_LOG_FUNCTION_NOARGS();
    return m_channel;
}

void
satelliteNetDevice::SetAddress(Address address)
{
    NS_LOG_FUNCTION_NOARGS();
    m_address = Mac48Address::ConvertFrom(address);
}

Address
satelliteNetDevice::GetAddress() const
{
    NS_LOG_FUNCTION_NOARGS();
    return m_address;
}

// 数据包最大尺寸
bool
satelliteNetDevice::SetMtu(const uint16_t mtu)
{
    NS_LOG_FUNCTION_NOARGS();
    m_mtu = mtu;
    return true;
}

uint16_t
satelliteNetDevice::GetMtu() const
{
    NS_LOG_FUNCTION_NOARGS();
    return m_mtu;
}

bool
satelliteNetDevice::IsLinkUp() const
{
    NS_LOG_FUNCTION_NOARGS();
    return true;
}

void
satelliteNetDevice::AddLinkChangeCallback(Callback<void> callback)
{
}

// 广播设备
bool
satelliteNetDevice::IsBroadcast() const
{
    NS_LOG_FUNCTION_NOARGS();
    return true;
}

Address
satelliteNetDevice::GetBroadcast() const
{
    NS_LOG_FUNCTION_NOARGS();
    return Mac48Address("ff:ff:ff:ff:ff:ff");
}

// 多播
bool
satelliteNetDevice::IsMulticast() const
{
    NS_LOG_FUNCTION_NOARGS();
    return true;
}

Address
satelliteNetDevice::GetMulticast(Ipv4Address multicastGroup) const
{
    NS_LOG_FUNCTION(this << multicastGroup);
    Mac48Address multicast = Mac48Address::GetMulticast(multicastGroup);
    return multicast;
}

bool
satelliteNetDevice::IsPointToPoint() const
{
    NS_LOG_FUNCTION_NOARGS();
    return false;
}

bool
satelliteNetDevice::IsBridge() const
{
    NS_LOG_FUNCTION_NOARGS();
    return true;
}

bool
satelliteNetDevice::Send(Ptr<Packet> packet, const Address& dest, uint16_t protocolNumber)
{
    NS_LOG_FUNCTION_NOARGS();
    PrintMgtSatdevEntryDiag(m_node, m_ifIndex, "Send", packet);
    return SendFrom(packet, m_address, dest, protocolNumber);
}

bool
satelliteNetDevice::SendFrom(Ptr<Packet> packet,
                             const Address& src,
                             const Address& dest,
                             uint16_t protocolNumber)
{
    NS_LOG_FUNCTION_NOARGS();
    PrintMgtSatdevEntryDiag(m_node, m_ifIndex, "SendFrom", packet);

    // uint32_t packet_uid = save_buffer(buffer);
    // sat::SwitchPacketMetadata data;
    // data.packet = packet;
    // data.buffer = buffer;
    // data.protocolNumber = protocolNumber;
    // data.src = Address(src);
    // data.dst = Address(dest);
    // m_packetData.insert(std::make_pair(packet_uid, data));

    RunThroughFlowTable(packet);

    return true;
}

Ptr<Node>
satelliteNetDevice::GetNode() const
{
    NS_LOG_FUNCTION_NOARGS();
    return m_node;
}

void
satelliteNetDevice::SetNode(Ptr<Node> node)
{
    NS_LOG_FUNCTION_NOARGS();
    m_node = node;
}

bool
satelliteNetDevice::NeedsArp() const
{
    NS_LOG_FUNCTION_NOARGS();
    return true;
}

void
satelliteNetDevice::SetReceiveCallback(NetDevice::ReceiveCallback cb)
{
    NS_LOG_FUNCTION_NOARGS();
    m_rxCallback = cb;
}

void
satelliteNetDevice::SetPromiscReceiveCallback(NetDevice::PromiscReceiveCallback cb)
{
    NS_LOG_FUNCTION_NOARGS();
    m_promiscRxCallback = cb;
}

void
satelliteNetDevice::SetIp2MacMappings(std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac)
{
    m_ip2mac = std::move(ip2mac);
    m_ip2macCache.clear();
    m_ip2macCacheValid = false;
}

bool
satelliteNetDevice::SupportsSendFrom() const
{
    NS_LOG_FUNCTION_NOARGS();
    return true;
}

Address
satelliteNetDevice::GetMulticast(Ipv6Address addr) const
{
    NS_LOG_FUNCTION(this << addr);
    return Mac48Address::GetMulticast(addr);
}

void
satelliteNetDevice::ReceiveFromDevice(Ptr<NetDevice> netdev,
                                      Ptr<const Packet> packet,
                                      uint16_t protocol,
                                      const Address& src,
                                      const Address& dst,
                                      PacketType packetType)
{
    NS_LOG_FUNCTION_NOARGS();
    PrintMgtSatdevEntryDiag(m_node, m_ifIndex, "ReceiveFromDevice", packet);
    NS_LOG_INFO("--------------------------------------------");
    NS_LOG_DEBUG("UID is " << packet->GetUid());
    // std::cout << "UID is " << packet->GetUid() << std::endl;

    // // 检查并打印FlowID标签
    // FlowIdTag flowIdTag;
    // if (packet->PeekPacketTag(flowIdTag))
    // {
    //     std::cout << "ReceiveFromDevice: 接收数据包UID=" << packet->GetUid()
    //               << " 的FlowID标签=" << flowIdTag.GetFlowId() << std::endl;
    // }

    // MGT外部MR子流必须先按L2目的地址过滤，再调用promisc回调。
    // 否则在多接入/桥接信道上，gateway可能提前收到发往其他端口MAC的中间链路帧，
    // 导致同一pathId/mrSeq多次进入RsvpMrUdpReceiver。
    const MgtDiagFlowIds l2DiagIds = GetMgtDiagFlowIds(packet);
    const uint32_t l2ResolvedFlowId =
        l2DiagIds.hasFlowIdTag ? l2DiagIds.flowIdTag : l2DiagIds.packetFlowId;
    if (ShouldPrintMgtExternalMrChildDeviceDiag(l2DiagIds, l2ResolvedFlowId))
    {
        std::string l2FilterReason;
        const bool l2Accepted =
            ShouldAcceptMgtExternalMrL2Frame(netdev, dst, packetType, l2FilterReason);
        PrintMgtSatdevL2FilterDiag(m_node,
                                   m_ifIndex,
                                   netdev,
                                   l2DiagIds,
                                   l2ResolvedFlowId,
                                   src,
                                   dst,
                                   packetType,
                                   l2FilterReason,
                                   l2Accepted);
        if (!l2Accepted)
        {
            return;
        }
    }

    if (ShouldPrintMgtExternalMrChildDeviceDiag(l2DiagIds, l2ResolvedFlowId))
    {
        static uint32_t promiscSkipDiagCount = 0;
        if (promiscSkipDiagCount < 1000)
        {
            ++promiscSkipDiagCount;
            std::cout << "[MGT-DIAG][SATDEV-PROMISC-SKIP] time="
                      << Simulator::Now().GetSeconds()
                      << " node=" << (m_node ? m_node->GetId() : UINT32_MAX)
                      << " switchIf=" << m_ifIndex
                      << " portDevIf=" << (netdev ? std::to_string(netdev->GetIfIndex()) : "NA")
                      << " packetFlowId=" << l2DiagIds.packetFlowId
                      << " flowIdTag=" << l2DiagIds.flowIdTag
                      << " resolvedFlowId=" << l2ResolvedFlowId
                      << " reason=mgt_child_flowtable_only_before_promisc_callback"
                      << std::endl;
        }
    }
    else if (!m_promiscRxCallback.IsNull())
    {
        m_promiscRxCallback(this, packet, protocol, src, dst, packetType);
    }

    if (protocol == 0x0800 && IsLocalIpv4Destination(m_node, packet))
    {
        return;
    }

    Mac48Address dst48 = Mac48Address::ConvertFrom(dst);
    NS_LOG_INFO("Received packet from " << Mac48Address::ConvertFrom(src) << " looking for "
                                        << dst48);
    // std::cout << "Received packet from " << Mac48Address::ConvertFrom(src) << " looking for "
    // << dst48 << std::endl;

    auto portIt = m_portIndexCache.find(PeekPointer(netdev));
    if (portIt != m_portIndexCache.end())
    {
        size_t i = portIt->second;
        // 检查是否是GSL设备，如果是则进行令牌桶限速
        if (m_ports[i].isGslPort)
        {
            // 增加总接收包计数
            m_totalReceivedPackets++;

            // 对GSL设备进行令牌桶限速检查
            uint32_t packetSize = packet->GetSize();
            if (!CheckTokenBucket(packetSize))
            {
                // 令牌不足，丢弃数据包
                m_droppedPackets++;
                NS_LOG_WARN("Token bucket limit exceeded, dropping packet with UID: "
                            << packet->GetUid() << " (Dropped: " << m_droppedPackets << "/"
                            << m_totalReceivedPackets << ", Drop rate: " << GetDropRate() * 100
                            << "%)");
                NS_LOG_WARN("Token bucket limit exceeded, dropping packet with UID: "
                            << packet->GetUid());
                return; // 直接返回，不处理这个数据包
            }
            else
            {
                NS_LOG_INFO("Token bucket check passed, processing packet with UID: "
                            << packet->GetUid() << " (Dropped: " << m_droppedPackets << "/"
                            << m_totalReceivedPackets << ", Drop rate: " << GetDropRate() * 100
                            << "%)");
            }
        }

        const bool consumed = RunThroughFlowTable(packet->Copy());
        if (consumed)
        {
            return;
        }
        // Do NOT return here — allow the packet to fall through to the
        // non-cached path below, which may handle it via ARP learning or
        // other fallback mechanisms. The previous unconditional "return"
        // dropped every packet that was not consumed by the flow table
        // on a cached incoming port.
    }

    for (size_t i = 0; i < m_ports.size(); i++)
    {
        if (m_ports[i].netdev == netdev)
        {
            m_portIndexCache[PeekPointer(netdev)] = i;
            // // std::cout << "satelliteNetDevice::Receive" << std::endl;
            // std::cout<<"satelliteNetDevice::Receive"<<std::endl;
            // // 打印device类型
            // std::cout<<"device类型:
            // "<<m_ports[i].netdev->GetInstanceTypeId().GetName()<<std::endl;

            // 检查是否是GSL设备，如果是则进行令牌桶限速
            if (m_ports[i].isGslPort)
            {
                // 增加总接收包计数
                m_totalReceivedPackets++;

                // 对GSL设备进行令牌桶限速检查
                uint32_t packetSize = packet->GetSize();
                if (!CheckTokenBucket(packetSize))
                {
                    // 令牌不足，丢弃数据包
                    m_droppedPackets++;
                    NS_LOG_WARN("Token bucket limit exceeded, dropping packet with UID: "
                                << packet->GetUid() << " (Dropped: " << m_droppedPackets << "/"
                                << m_totalReceivedPackets << ", Drop rate: " << GetDropRate() * 100
                                << "%)");
                    NS_LOG_WARN("Token bucket limit exceeded, dropping packet with UID: "
                                << packet->GetUid());
                    return; // 直接返回，不处理这个数据包
                }
                else
                {
                    NS_LOG_INFO("Token bucket check passed, processing packet with UID: "
                                << packet->GetUid() << " (Dropped: " << m_droppedPackets << "/"
                                << m_totalReceivedPackets << ", Drop rate: " << GetDropRate() * 100
                                << "%)");
                }
            }

            const bool consumed = RunThroughFlowTable(packet->Copy());
            if (consumed)
            {
                return;
            }
            break;
        }
    }
}

bool
satelliteNetDevice::OutputPacket(Ptr<const Packet> packet,
                                 int out_port,
                                 Ipv4Address gw,
                                 int expectedNextNodeId)
{
    const MgtDiagFlowIds mgtDiagIds = GetMgtDiagFlowIds(packet);
    const uint32_t resolvedFlowId = GetPacketFlowId(packet);
    if (!packet)
    {
        NS_LOG_WARN("satelliteNetDevice::OutputPacket drop: null packet");
        PrintMgtFlowtableDropDiag(m_node,
                                  m_ifIndex,
                                  out_port,
                                  "NA",
                                  mgtDiagIds,
                                  resolvedFlowId,
                                  packet,
                                  "null_packet");
        PrintMgtFlowtableConsumeDiag(m_node,
                                     mgtDiagIds,
                                     resolvedFlowId,
                                     out_port,
                                     expectedNextNodeId,
                                     "null_packet",
                                     false,
                                     true);
        return false;
    }

    if (out_port < 0 || static_cast<size_t>(out_port) >= m_ports.size())
    {
        NS_LOG_DEBUG("can't forward to bad port " << out_port
                                                  << ", portCount=" << m_ports.size());
        PrintMgtFlowtableDropDiag(m_node,
                                  m_ifIndex,
                                  out_port,
                                  "NA",
                                  mgtDiagIds,
                                  resolvedFlowId,
                                  packet,
                                  "invalid_outport");
        PrintMgtFlowtableConsumeDiag(m_node,
                                     mgtDiagIds,
                                     resolvedFlowId,
                                     out_port,
                                     expectedNextNodeId,
                                     "invalid_outport",
                                     false,
                                     true);
        return false;
    }

    sat::Port& p = m_ports[static_cast<size_t>(out_port)];
    NS_LOG_INFO("Sending packet " << packet->GetUid() << " over port " << out_port);
    const bool hasOutDevice = p.netdev != nullptr;
    const std::string outDevIf = hasOutDevice ? std::to_string(p.netdev->GetIfIndex()) : "NA";
    const MgtTxPeerInfo peerInfo = InspectMgtTxPeer(p.netdev, m_node);
    if (ShouldPrintMgtExternalMrChildDeviceDiag(mgtDiagIds, resolvedFlowId))
    {
        std::cout << "[MGT-DIAG][FLOWTABLE-TX-ATTEMPT] time=" << Simulator::Now().GetSeconds()
                  << " node=" << (m_node ? m_node->GetId() : UINT32_MAX)
                  << " inDevIf=" << m_ifIndex
                  << " outport=" << out_port
                  << " outDevIf=" << outDevIf
                  << " resolvedFlowId=" << resolvedFlowId
                  << " packetFlowId=" << mgtDiagIds.packetFlowId
                  << " flowIdTag=" << mgtDiagIds.flowIdTag
                  << " packetSize=" << packet->GetSize()
                  << " packetUid=" << packet->GetUid()
                  << " hasOutDevice=" << (hasOutDevice ? "true" : "false")
                  << " hasChannel=" << (peerInfo.hasChannel ? "true" : "false")
                  << " expectedNextNodeId="
                  << (expectedNextNodeId >= 0 ? std::to_string(expectedNextNodeId) : "NA")
                  << " peerNodeId=" << peerInfo.peerNodeId
                  << " peerDevIf=" << peerInfo.peerDevIf
                  << std::endl;
    }

    if (!p.netdev)
    {
        p.tx_dropped++;
        NS_LOG_WARN("satelliteNetDevice::OutputPacket drop: null output NetDevice on port "
                    << out_port);
        PrintMgtFlowtableDropDiag(m_node,
                                  m_ifIndex,
                                  out_port,
                                  outDevIf,
                                  mgtDiagIds,
                                  resolvedFlowId,
                                  packet,
                                  "out_device_missing");
        PrintMgtFlowtableConsumeDiag(m_node,
                                     mgtDiagIds,
                                     resolvedFlowId,
                                     out_port,
                                     expectedNextNodeId,
                                     "out_device_missing",
                                     false,
                                     true);
        return false;
    }

    Ptr<Node> devNode = p.netdev->GetNode();
    Ptr<Ipv4> devIpv4 = devNode ? devNode->GetObject<Ipv4>() : nullptr;
    if (devIpv4)
    {
        const int32_t ifIndex = devIpv4->GetInterfaceForDevice(p.netdev);
        if (ifIndex >= 0 && !devIpv4->IsUp(static_cast<uint32_t>(ifIndex)))
        {
            p.tx_dropped++;
            NS_LOG_WARN("satelliteNetDevice::OutputPacket drop: output interface is down, node="
                        << devNode->GetId() << " ifIndex=" << ifIndex
                        << " port=" << out_port);
            PrintMgtFlowtableDropDiag(m_node,
                                      m_ifIndex,
                                      out_port,
                                      outDevIf,
                                      mgtDiagIds,
                                      resolvedFlowId,
                                      packet,
                                      "output_interface_down");
            PrintMgtFlowtableConsumeDiag(m_node,
                                         mgtDiagIds,
                                         resolvedFlowId,
                                         out_port,
                                         expectedNextNodeId,
                                         "output_interface_down",
                                         false,
                                         true);
            return false;
        }
    }

    if (!p.netdev->GetChannel())
    {
        p.tx_dropped++;
        NS_LOG_WARN("satelliteNetDevice::OutputPacket drop: output NetDevice has no channel, port="
                    << out_port);
        PrintMgtFlowtableDropDiag(m_node,
                                  m_ifIndex,
                                  out_port,
                                  outDevIf,
                                  mgtDiagIds,
                                  resolvedFlowId,
                                  packet,
                                  "channel_missing");
        PrintMgtFlowtableConsumeDiag(m_node,
                                     mgtDiagIds,
                                     resolvedFlowId,
                                     out_port,
                                     expectedNextNodeId,
                                     "channel_missing",
                                     false,
                                     true);
        return false;
    }

    Mac48Address nexthop = LookupNextHopMac(gw);
    bool usePeerAddressFallback = false;
    Address peerFallbackAddress;
    uint32_t fallbackPeerNodeId = UINT32_MAX;
    uint32_t fallbackPeerDevIf = UINT32_MAX;
    if (nexthop == Mac48Address())
    {
        const bool isMgtChildFlow =
            ShouldPrintMgtExternalMrChildDeviceDiag(mgtDiagIds, resolvedFlowId);
        const bool hasExpectedNextNode = expectedNextNodeId >= 0;
        if (ShouldPrintMgtExternalMrChildDeviceDiag(mgtDiagIds, resolvedFlowId) &&
            hasExpectedNextNode &&
            TryResolvePeerDeviceAddressForFlowtableForward(p.netdev,
                                                           m_node,
                                                           static_cast<uint32_t>(expectedNextNodeId),
                                                           peerFallbackAddress,
                                                           fallbackPeerNodeId,
                                                           fallbackPeerDevIf))
        {
            usePeerAddressFallback = true;
            std::cout << "[MGT-DIAG][FLOWTABLE-MAC-FALLBACK] time="
                      << Simulator::Now().GetSeconds()
                      << " node=" << (m_node ? m_node->GetId() : UINT32_MAX)
                      << " resolvedFlowId=" << resolvedFlowId
                      << " packetFlowId=" << mgtDiagIds.packetFlowId
                      << " flowIdTag=" << mgtDiagIds.flowIdTag
                      << " outport=" << out_port
                      << " outDevIf=" << outDevIf
                      << " expectedNextNodeId=" << expectedNextNodeId
                      << " peerNodeId=" << fallbackPeerNodeId
                      << " peerDevIf=" << fallbackPeerDevIf
                      << " reason=use_expected_peer_device_address_after_next_hop_mac_unresolved"
                      << std::endl;
        }
        else
        {
            if (isMgtChildFlow)
            {
                if (!hasExpectedNextNode)
                {
                    std::cout << "[MGT-DIAG][FLOWTABLE-MAC-FALLBACK-SKIP] time="
                              << Simulator::Now().GetSeconds()
                              << " node=" << (m_node ? m_node->GetId() : UINT32_MAX)
                              << " resolvedFlowId=" << resolvedFlowId
                              << " packetFlowId=" << mgtDiagIds.packetFlowId
                              << " flowIdTag=" << mgtDiagIds.flowIdTag
                              << " outport=" << out_port
                              << " outDevIf=" << outDevIf
                              << " expectedNextNodeId=NA"
                              << " foundPeerNodeId=NA"
                              << " reason=expected_next_node_unavailable"
                              << std::endl;
                }
                else
                {
                    TryResolvePeerDeviceAddressForFlowtableForward(p.netdev,
                                                                   m_node,
                                                                   static_cast<uint32_t>(
                                                                       expectedNextNodeId),
                                                                   peerFallbackAddress,
                                                                   fallbackPeerNodeId,
                                                                   fallbackPeerDevIf);
                    const std::string foundPeerText =
                        (fallbackPeerNodeId == UINT32_MAX) ? "NA"
                                                           : std::to_string(fallbackPeerNodeId);
                    const std::string skipReason =
                        (fallbackPeerNodeId == UINT32_MAX)
                            ? "no_peer_matching_expected_next_node"
                            : "peer_node_mismatch";
                    std::cout << "[MGT-DIAG][FLOWTABLE-MAC-FALLBACK-SKIP] time="
                              << Simulator::Now().GetSeconds()
                              << " node=" << (m_node ? m_node->GetId() : UINT32_MAX)
                              << " resolvedFlowId=" << resolvedFlowId
                              << " packetFlowId=" << mgtDiagIds.packetFlowId
                              << " flowIdTag=" << mgtDiagIds.flowIdTag
                              << " outport=" << out_port
                              << " outDevIf=" << outDevIf
                              << " expectedNextNodeId=" << expectedNextNodeId
                              << " foundPeerNodeId=" << foundPeerText
                              << " reason=" << skipReason
                              << std::endl;
                    std::cout << "[MGT-DIAG][FLOWTABLE-MAC-FALLBACK-FAILED] time="
                              << Simulator::Now().GetSeconds()
                              << " node=" << (m_node ? m_node->GetId() : UINT32_MAX)
                              << " resolvedFlowId=" << resolvedFlowId
                              << " packetFlowId=" << mgtDiagIds.packetFlowId
                              << " flowIdTag=" << mgtDiagIds.flowIdTag
                              << " outport=" << out_port
                              << " outDevIf=" << outDevIf
                              << " expectedNextNodeId=" << expectedNextNodeId
                              << " foundPeerNodeId=" << foundPeerText
                              << " reason=no_expected_peer_device_address_available"
                              << std::endl;
                }
            }
            p.tx_dropped++;
            NS_LOG_WARN("satelliteNetDevice::OutputPacket drop: next-hop MAC unresolved for gw="
                        << gw << " port=" << out_port);
            PrintMgtFlowtableDropDiag(m_node,
                                      m_ifIndex,
                                      out_port,
                                      outDevIf,
                                      mgtDiagIds,
                                      resolvedFlowId,
                                      packet,
                                      "next_hop_mac_unresolved");
            PrintMgtFlowtableConsumeDiag(m_node,
                                         mgtDiagIds,
                                         resolvedFlowId,
                                         out_port,
                                         expectedNextNodeId,
                                         "next_hop_mac_unresolved",
                                         false,
                                         true);
            return false;
        }
    }

    // MGT外部MR子流的中间跳使用私有EtherType，避免底层端口IPv4协议栈同时处理并产生旁路重复转发。
    // 最后一跳到gateway 808时恢复IPv4 EtherType，让RsvpMrUdpReceiver正常收包。
    uint16_t outputProtocol = 0x0800;
    const bool isMgtChildFlowForOutput =
        ShouldPrintMgtExternalMrChildDeviceDiag(mgtDiagIds, resolvedFlowId);
    if (isMgtChildFlowForOutput && expectedNextNodeId != 808)
    {
        outputProtocol = 0x88B5;
    }
    if (isMgtChildFlowForOutput)
    {
        std::cout << "[MGT-DIAG][FLOWTABLE-WIRE-PROTOCOL] time="
                  << Simulator::Now().GetSeconds()
                  << " node=" << (m_node ? m_node->GetId() : UINT32_MAX)
                  << " outport=" << out_port
                  << " outDevIf=" << outDevIf
                  << " resolvedFlowId=" << resolvedFlowId
                  << " packetFlowId=" << mgtDiagIds.packetFlowId
                  << " flowIdTag=" << mgtDiagIds.flowIdTag
                  << " expectedNextNodeId="
                  << (expectedNextNodeId >= 0 ? std::to_string(expectedNextNodeId) : "NA")
                  << " wireProtocol=0x" << std::hex << outputProtocol << std::dec
                  << " reason="
                  << (outputProtocol == 0x0800 ? "gateway_final_hop_ipv4"
                                                : "mgt_child_transit_private_ethertype")
                  << std::endl;
    }

    const bool sendResult = usePeerAddressFallback
                                ? p.netdev->Send(packet->Copy(), peerFallbackAddress, outputProtocol)
                                : p.netdev->Send(packet->Copy(), nexthop, outputProtocol);
    if (ShouldPrintMgtExternalMrChildDeviceDiag(mgtDiagIds, resolvedFlowId))
    {
        std::cout << "[MGT-DIAG][FLOWTABLE-TX-RESULT] time=" << Simulator::Now().GetSeconds()
                  << " node=" << (m_node ? m_node->GetId() : UINT32_MAX)
                  << " outport=" << out_port
                  << " outDevIf=" << outDevIf
                  << " resolvedFlowId=" << resolvedFlowId
                  << " packetFlowId=" << mgtDiagIds.packetFlowId
                  << " flowIdTag=" << mgtDiagIds.flowIdTag
                  << " packetSize=" << packet->GetSize()
                  << " packetUid=" << packet->GetUid()
                  << " expectedNextNodeId="
                  << (expectedNextNodeId >= 0 ? std::to_string(expectedNextNodeId) : "NA")
                  << " sendResult=" << (sendResult ? "true" : "false")
                  << std::endl;
    }
    if (sendResult)
    {
        p.tx_packets++;
        PrintMgtFlowtableConsumeDiag(m_node,
                                     mgtDiagIds,
                                     resolvedFlowId,
                                     out_port,
                                     expectedNextNodeId,
                                     "tx_success",
                                     true,
                                     false);
    }
    else
    {
        p.tx_dropped++;
        PrintMgtFlowtableDropDiag(m_node,
                                  m_ifIndex,
                                  out_port,
                                  outDevIf,
                                  mgtDiagIds,
                                  resolvedFlowId,
                                  packet,
                                  "send_return_false");
        PrintMgtFlowtableConsumeDiag(m_node,
                                     mgtDiagIds,
                                     resolvedFlowId,
                                     out_port,
                                     expectedNextNodeId,
                                     "send_failed",
                                     false,
                                     true);
    }
    return sendResult;
}

Mac48Address
satelliteNetDevice::LookupNextHopMac(Ipv4Address gw) const
{
    if (!m_ip2macCacheValid)
    {
        RebuildIp2MacCache();
    }

    auto it = m_ip2macCache.find(gw.Get());
    if (it != m_ip2macCache.end())
    {
        return it->second;
    }

    return Mac48Address();
}

void
satelliteNetDevice::RebuildIp2MacCache() const
{
    m_ip2macCache.clear();
    m_ip2macCache.reserve(m_ip2mac.size());
    for (const auto& entry : m_ip2mac)
    {
        m_ip2macCache[entry.first.Get()] = entry.second;
    }
    m_ip2macCacheValid = true;
}

bool
satelliteNetDevice::RunThroughFlowTable(Ptr<Packet> packet)
{
    PrintMgtSatdevEntryDiag(m_node, m_ifIndex, "RunThroughFlowTable", packet);
    // //打印进程号
    // uint32_t systemId = MpiInterface::GetSystemId();

    // 提取 IPv4 头部
    Ipv4Header header;
    packet->PeekHeader(header);
    Ipv4Address srcIp = header.GetSource();
    Ipv4Address dstIp = header.GetDestination();

    // 从标签中获取FlowID
    uint32_t flowId = GetPacketFlowId(packet);
    const bool hasFlowTag = (flowId != 9999999);
    uint32_t sequence = 0;
    const bool hasSequence = TryGetPacketSequence(packet, sequence);

    const auto debugMatch = m_flowTable->LookupFlowForDebug(dstIp, flowId, true);
    // 查找匹配的流表条目
    std::pair<int, Ipv4Address> out = m_flowTable->MatchFlowForSatellite(dstIp, flowId);
    int outport = out.first;
    Ipv4Address gw = out.second;
    const MgtDiagFlowIds mgtDiagIds = GetMgtDiagFlowIds(packet);
    const bool isMgtChildFlow = ShouldPrintMgtExternalMrChildDeviceDiag(mgtDiagIds, flowId);
    const int expectedNextNodeId =
        (debugMatch.matched && debugMatch.entry.action == "forward")
            ? debugMatch.entry.outNodeIndex
            : -1;

    std::string action = "unknown";
    std::string reason = "unknown";
    if (outport >= 0)
    {
        action = "forward";
        reason = debugMatch.matched ? "matched_flow_entry" : "forward_without_debug_match";
    }
    else if (outport == -1)
    {
        action = "drop";
        reason = "matched_drop_rule";
    }
    else if (outport == -3)
    {
        action = "change";
        reason = "matched_change_rule";
    }
    else if (outport == -4)
    {
        action = "drop";
        reason = "old_flow_blocked_on_satellite_downlink";
    }
    else if (outport == -100)
    {
        action = "drop";
        reason = "no_matching_flow_entry";
    }
    else
    {
        action = "drop";
        reason = "unknown_negative_outport";
    }

    if (m_forwardTraceCallback)
    {
        ForwardDecisionTrace trace;
        trace.timeSeconds = Simulator::Now().GetSeconds();
        trace.packetUid = packet ? packet->GetUid() : 0;
        trace.flowId = flowId;
        trace.hasFlowTag = hasFlowTag;
        trace.sequence = sequence;
        trace.hasSequence = hasSequence;
        trace.currentNodeId = m_node ? m_node->GetId() : UINT32_MAX;
        trace.srcIp = srcIp;
        trace.dstIp = dstIp;
        trace.matched = debugMatch.matched;
        trace.matchedByFlowId = debugMatch.matchedByFlowId;
        trace.matchedFromOldTable = debugMatch.fromOldTable;
        trace.blockedOldSatelliteDownlink = debugMatch.blockedOldSatelliteDownlink;
        trace.matchedKey = debugMatch.matchedKey;
        trace.action = action;
        trace.outputPort = outport;
        trace.outNodeIndex = debugMatch.matched ? debugMatch.entry.outNodeIndex : -1;
        trace.nextHopIp = (outport >= 0) ? gw : (debugMatch.matched ? debugMatch.entry.gwIp
                                                                     : Ipv4Address::GetZero());
        trace.reason = reason;
        m_forwardTraceCallback(trace);
    }
    static uint32_t mgtDiagFlowtableHitCount = 0;
    static uint32_t mgtDiagFlowtableDropCount = 0;
    if (ShouldPrintMgtFlowtableDiag(mgtDiagIds, flowId))
    {
        if (outport >= 0 && mgtDiagFlowtableHitCount < 100)
        {
            ++mgtDiagFlowtableHitCount;
            std::cout << "[MGT-DIAG][FLOWTABLE-HIT] time=" << Simulator::Now().GetSeconds()
                      << " node=" << (m_node ? m_node->GetId() : UINT32_MAX)
                      << " devIf=" << m_ifIndex
                      << " packetFlowId=" << mgtDiagIds.packetFlowId
                      << " flowIdTag=" << mgtDiagIds.flowIdTag
                      << " resolvedFlowId=" << flowId
                      << " outport=" << outport
                      << " expectedNextNodeId="
                      << (expectedNextNodeId >= 0 ? std::to_string(expectedNextNodeId) : "NA")
                      << " packetSize=" << (packet ? packet->GetSize() : 0)
                      << std::endl;
        }
        else if (outport < 0 && outport != -3 && mgtDiagFlowtableDropCount < 100)
        {
            ++mgtDiagFlowtableDropCount;
            std::cout << "[MGT-DIAG][FLOWTABLE-DROP] time=" << Simulator::Now().GetSeconds()
                      << " node=" << (m_node ? m_node->GetId() : UINT32_MAX)
                      << " devIf=" << m_ifIndex
                      << " packetFlowId=" << mgtDiagIds.packetFlowId
                      << " flowIdTag=" << mgtDiagIds.flowIdTag
                      << " resolvedFlowId=" << flowId
                      << " reason=" << reason
                      << " outport=" << outport
                      << " packetSize=" << (packet ? packet->GetSize() : 0)
                      << std::endl;
        }
    }
    // std::cout<<"gw: "<<gw<<std::endl;
    // if(flowId == 0){
    //     outport = -1;
    // }
    // if (m_node->GetId() == 26)
    // {
    //     m_txcount1++;
    //     std::cout << "txcount1: " << m_txcount1 << std::endl;
    // }
    if (outport >= 0)
    {
        static uint32_t mgtDiagFlowtableTxCount = 0;
        if (mgtDiagFlowtableTxCount < 100 && ShouldPrintMgtFlowtableDiag(mgtDiagIds, flowId))
        {
            ++mgtDiagFlowtableTxCount;
            std::cout << "[MGT-DIAG][FLOWTABLE-TX] time=" << Simulator::Now().GetSeconds()
                      << " node=" << (m_node ? m_node->GetId() : UINT32_MAX)
                      << " outport=" << outport
                      << " resolvedFlowId=" << flowId
                      << " expectedNextNodeId="
                      << (expectedNextNodeId >= 0 ? std::to_string(expectedNextNodeId) : "NA")
                      << " packetSize=" << (packet ? packet->GetSize() : 0)
                      << std::endl;
        }
        const bool sendResult = OutputPacket(packet, outport, gw, expectedNextNodeId);
        if (isMgtChildFlow)
        {
            return true;
        }
        (void) sendResult;
        // if (m_node->GetId() == 26)
        // {
        //     m_txcount2++;
        //     std::cout << "txcount2: " << m_txcount2 << std::endl;
        // }
    }
    else if (outport == -1)
    {
        PrintMgtFlowtableDropDiag(m_node,
                                  m_ifIndex,
                                  outport,
                                  "NA",
                                  mgtDiagIds,
                                  flowId,
                                  packet,
                                  "matched_drop_rule");
        // if (flowId < droppacketcount->size())
        // {
        //     droppacketcount->at(flowId)++;
        // }
        NS_LOG_WARN("Packet dropped");
        if (isMgtChildFlow && debugMatch.matched)
        {
            PrintMgtFlowtableConsumeDiag(m_node,
                                         mgtDiagIds,
                                         flowId,
                                         outport,
                                         expectedNextNodeId,
                                         "matched_drop_rule",
                                         false,
                                         true);
            return true;
        }
    }
    else if (outport == -3)
    {
        NS_LOG_INFO("Changing flow table based on packet");
        ChangeFlowTable(packet); // 调用修改流表的方法
        if (isMgtChildFlow && debugMatch.matched)
        {
            PrintMgtFlowtableConsumeDiag(m_node,
                                         mgtDiagIds,
                                         flowId,
                                         outport,
                                         expectedNextNodeId,
                                         "matched_change_rule",
                                         false,
                                         true);
            return true;
        }
    }
    else if (outport == -4)
    {
        PrintMgtFlowtableDropDiag(m_node,
                                  m_ifIndex,
                                  outport,
                                  "NA",
                                  mgtDiagIds,
                                  flowId,
                                  packet,
                                  "old_flow_blocked_on_satellite_downlink");
        CountDroppedFlow(flowId);
        // LogBlockedLastHopDrop(packet, flowId, dstIp);
        NS_LOG_WARN("Old flow entry is blocked on satellite downlink");
        if (isMgtChildFlow && debugMatch.matched)
        {
            PrintMgtFlowtableConsumeDiag(m_node,
                                         mgtDiagIds,
                                         flowId,
                                         outport,
                                         expectedNextNodeId,
                                         "old_flow_blocked_on_satellite_downlink",
                                         false,
                                         true);
            return true;
        }
    }
    else
    {
        PrintMgtFlowtableDropDiag(m_node,
                                  m_ifIndex,
                                  outport,
                                  "NA",
                                  mgtDiagIds,
                                  flowId,
                                  packet,
                                  "no_matching_flow_entry");
        CountDroppedFlow(flowId);
        NS_LOG_WARN("No matching flow entry found");
        if (isMgtChildFlow)
        {
            PrintMgtFlowtableFallthroughDiag(m_node,
                                             mgtDiagIds,
                                             flowId,
                                             debugMatch.matched ? "non_forward_flowtable_result"
                                                                : "no_flowtable_hit");
        }
    }
    return false;
}

void
satelliteNetDevice::CountDroppedFlow(uint32_t flowId)
{
    if (droppacketcount != nullptr && flowId < droppacketcount->size())
    {
        droppacketcount->at(flowId)++;
    }
}

void
satelliteNetDevice::LogBlockedLastHopDrop(Ptr<Packet> packet, uint32_t flowId, Ipv4Address dstIp) const
{
    NS_LOG_DEBUG("[LastHopDrop] time=" << Simulator::Now().GetSeconds()
                                       << "s nodeId=" << (m_node ? m_node->GetId() : UINT32_MAX)
                                       << " flowId=" << flowId
                                       << " dstIp=" << dstIp
                                       << " packetUid=" << (packet ? packet->GetUid() : 0)
                                       << " reason=old-flow-blocked-on-satellite-downlink");
}

void
satelliteNetDevice::ChangeFlowTable(Ptr<Packet> packet)
{
    ns3::Ipv4Header header;
    packet->RemoveHeader(header);
    m_flowTable->ClearFlowTable();
    // 获取packet中的数据
    std::string data;
    data.resize(packet->GetSize());
    packet->CopyData(reinterpret_cast<uint8_t*>(const_cast<char*>(data.data())), packet->GetSize());
    // std::cout << "Data: " << data << std::endl;

    handledata(data);
    //    m_flowTable->PrintFlowTable();
}

bool
satelliteNetDevice::CheckTokenBucket(uint32_t packetSize)
{
    // 计算从上次更新到现在的时间间隔
    Time now = Simulator::Now();
    Time timeDiff = now - m_lastTokenUpdate;

    // 计算这段时间内应该产生的令牌数量
    double tokensToAdd = m_tokenRate * timeDiff.GetSeconds();

    // 更新令牌数量，但不能超过容量
    m_tokenBucketTokens = std::min(m_tokenBucketCapacity, m_tokenBucketTokens + tokensToAdd);

    // 更新上次令牌更新时间
    m_lastTokenUpdate = now;

    // 检查是否有足够的令牌处理这个数据包
    if (m_tokenBucketTokens >= packetSize)
    {
        // 消耗令牌
        m_tokenBucketTokens -= packetSize;
        return true; // 允许通过
    }
    else
    {
        return false; // 丢弃数据包
    }
}

double
satelliteNetDevice::GetDropRate() const
{
    if (m_totalReceivedPackets == 0)
    {
        return 0.0;
    }
    return static_cast<double>(m_droppedPackets) / static_cast<double>(m_totalReceivedPackets);
}

void
satelliteNetDevice::PrintTokenBucketStats() const
{
    std::cout << "=== Token Bucket Statistics ===" << std::endl;
    std::cout << "Total Received Packets: " << m_totalReceivedPackets << std::endl;
    std::cout << "Dropped Packets: " << m_droppedPackets << std::endl;
    std::cout << "Drop Rate: " << GetDropRate() * 100 << "%" << std::endl;
    std::cout << "Current Tokens: " << m_tokenBucketTokens << " bytes" << std::endl;
    std::cout << "Token Bucket Capacity: " << m_tokenBucketCapacity << " bytes" << std::endl;
    std::cout << "Token Rate: " << m_tokenRate << " bytes/second" << std::endl;
    std::cout << "===============================" << std::endl;
}

void
satelliteNetDevice::PrintTokenBucketStats(std::ofstream& file) const
{
    file << "=== Token Bucket Statistics ===" << std::endl;
    file << "Total Received Packets: " << m_totalReceivedPackets << std::endl;
    file << "Dropped Packets: " << m_droppedPackets << std::endl;
    file << "Drop Rate: " << GetDropRate() * 100 << "%" << std::endl;
    file << "Current Tokens: " << m_tokenBucketTokens << " bytes" << std::endl;
    file << "Token Bucket Capacity: " << m_tokenBucketCapacity << " bytes" << std::endl;
    file << "Token Rate: " << m_tokenRate << " bytes/second" << std::endl;
    file << "===============================" << std::endl;
}

void
satelliteNetDevice::handledata(std::string data)
{
    size_t startPos = data.find("start");
    if (startPos != std::string::npos)
    {
        data = data.substr(startPos + 5);
    }
    // std::cout<<Simulator::Now()<<std::endl;
    // std::cout << "Data: " << data << std::endl;
    // 使用 stringstream 来解析数据
    std::stringstream ss(data);
    std::string entry;

    while (std::getline(ss, entry, ';'))
    { // 按 ; 分割流表项
        if (!entry.empty())
        {
            std::istringstream iss(entry);
            std::string dst, gw, pri, act, port, index;

            // 按 , 分割流表项的各个部分
            if (std::getline(iss, dst, ',') && std::getline(iss, pri, ',') &&
                std::getline(iss, gw, ',') && std::getline(iss, act, ',') &&
                std::getline(iss, port, ',') && std::getline(iss, index))
            {
                // 创建 FlowEntry 并添加到流表中
                FlowEntry thisentry(dst, gw, pri, act, port, index);
                m_flowTable->AddFlowEntry(thisentry);
            }
        }
    }
}

Ptr<Ipv4Route>
satelliteNetDevice::SearchRoute(Ptr<Packet> packet)
{
    // std::cout<<"SearchRoute"<<std::endl;
    // std::cout<<"packet->GetUid(): "<<packet->GetUid()<<std::endl;
    // std::cout<<"packet->GetSize(): "<<packet->GetSize()<<std::endl;
    // std::cout<<"packet->GetFlowID(): "<<packet->FlowID<<std::endl;

    // 提取 IPv4 头部
    Ipv4Header header;
    packet->PeekHeader(header);
    Ipv4Address srcIp = header.GetSource();
    Ipv4Address dstIp = header.GetDestination();

    uint32_t flowId = packet->FlowID;

    // 查找匹配的流表条目
    std::pair<int, Ipv4Address> out = m_flowTable->MatchFlowForSatellite(dstIp, flowId);
    int outport = out.first;
    Ipv4Address gw = out.second;
    const MgtDiagFlowIds mgtDiagIds = GetMgtDiagFlowIds(packet);
    NS_LOG_DEBUG("[SearchRoute] nodeID=" << (m_node ? m_node->GetId() : UINT32_MAX)
                                         << " dstIp=" << dstIp
                                         << " flowId=" << flowId
                                         << " outport=" << outport
                                         << " gw=" << gw);

    if (m_forwardTraceCallback)
    {
        uint32_t sequence = 0;
        const bool hasSequence = TryGetPacketSequence(packet, sequence);
        const auto debugMatch = m_flowTable->LookupFlowForDebug(dstIp, flowId, true);

        std::string action = "unknown";
        std::string reason = "unknown";
        if (outport >= 0)
        {
            action = "forward";
            reason = debugMatch.matched ? "search_route_matched_flow_entry"
                                        : "search_route_forward_without_debug_match";
        }
        else if (outport == -1)
        {
            action = "drop";
            reason = "search_route_matched_drop_rule";
        }
        else if (outport == -3)
        {
            action = "change";
            reason = "search_route_matched_change_rule";
        }
        else if (outport == -4)
        {
            action = "drop";
            reason = "search_route_old_flow_blocked_on_satellite_downlink";
        }
        else if (outport == -100)
        {
            action = "drop";
            reason = "search_route_no_matching_flow_entry";
        }
        else
        {
            action = "drop";
            reason = "search_route_unknown_negative_outport";
        }

        ForwardDecisionTrace trace;
        trace.timeSeconds = Simulator::Now().GetSeconds();
        trace.packetUid = packet ? packet->GetUid() : 0;
        trace.flowId = flowId;
        trace.hasFlowTag = (flowId != 9999999);
        trace.sequence = sequence;
        trace.hasSequence = hasSequence;
        trace.currentNodeId = m_node ? m_node->GetId() : UINT32_MAX;
        trace.srcIp = srcIp;
        trace.dstIp = dstIp;
        trace.matched = debugMatch.matched;
        trace.matchedByFlowId = debugMatch.matchedByFlowId;
        trace.matchedFromOldTable = debugMatch.fromOldTable;
        trace.blockedOldSatelliteDownlink = debugMatch.blockedOldSatelliteDownlink;
        trace.matchedKey = debugMatch.matchedKey;
        trace.action = action;
        trace.outputPort = outport;
        trace.outNodeIndex = debugMatch.matched ? debugMatch.entry.outNodeIndex : -1;
        trace.nextHopIp = (outport >= 0) ? gw : (debugMatch.matched ? debugMatch.entry.gwIp
                                                                   : Ipv4Address::GetZero());
        trace.reason = reason;
        m_forwardTraceCallback(trace);
    }
    static uint32_t mgtDiagSearchHitCount = 0;
    static uint32_t mgtDiagSearchDropCount = 0;
    if (ShouldPrintMgtFlowtableDiag(mgtDiagIds, flowId))
    {
        if (outport >= 0 && mgtDiagSearchHitCount < 100)
        {
            ++mgtDiagSearchHitCount;
            std::cout << "[MGT-DIAG][FLOWTABLE-HIT] time=" << Simulator::Now().GetSeconds()
                      << " node=" << (m_node ? m_node->GetId() : UINT32_MAX)
                      << " devIf=" << m_ifIndex
                      << " packetFlowId=" << mgtDiagIds.packetFlowId
                      << " flowIdTag=" << mgtDiagIds.flowIdTag
                      << " resolvedFlowId=" << flowId
                      << " outport=" << outport
                      << " packetSize=" << (packet ? packet->GetSize() : 0)
                      << std::endl;
        }
        else if (outport < 0 && outport != -3 && mgtDiagSearchDropCount < 100)
        {
            ++mgtDiagSearchDropCount;
            std::cout << "[MGT-DIAG][FLOWTABLE-DROP] time=" << Simulator::Now().GetSeconds()
                      << " node=" << (m_node ? m_node->GetId() : UINT32_MAX)
                      << " devIf=" << m_ifIndex
                      << " packetFlowId=" << mgtDiagIds.packetFlowId
                      << " flowIdTag=" << mgtDiagIds.flowIdTag
                      << " resolvedFlowId=" << flowId
                      << " reason="
                      << (outport == -1 ? "search_route_matched_drop_rule"
                                        : (outport == -4
                                               ? "search_route_old_flow_blocked_on_satellite_downlink"
                                               : "search_route_no_matching_flow_entry"))
                      << " outport=" << outport
                      << " packetSize=" << (packet ? packet->GetSize() : 0)
                      << std::endl;
        }
    }

    if (outport >= 0)
    {
        static uint32_t mgtDiagSearchTxCount = 0;
        if (mgtDiagSearchTxCount < 100 && ShouldPrintMgtFlowtableDiag(mgtDiagIds, flowId))
        {
            ++mgtDiagSearchTxCount;
            std::cout << "[MGT-DIAG][FLOWTABLE-TX] time=" << Simulator::Now().GetSeconds()
                      << " node=" << (m_node ? m_node->GetId() : UINT32_MAX)
                      << " outport=" << outport
                      << " resolvedFlowId=" << flowId
                      << " packetSize=" << (packet ? packet->GetSize() : 0)
                      << std::endl;
        }
        Ptr<Ipv4Route> route = Create<Ipv4Route>();
        route->SetSource(srcIp);
        route->SetDestination(dstIp);
        route->SetGateway(gw);
        route->SetOutputDevice(m_node->GetObject<Ipv4>()->GetNetDevice(outport + 1));
        return route;
    }
    else if (outport == -1)
    {
        NS_LOG_WARN("Packet dropped");
        return nullptr; // 表示丢弃数据包
    }
    else if (outport == -3)
    {
        NS_LOG_INFO("Changing flow table based on packet");
        ChangeFlowTable(packet); // 调用修改流表的方法
        return nullptr;          // 表示需要修改流表
    }
    else if (outport == -4)
    {
        CountDroppedFlow(flowId);
        // LogBlockedLastHopDrop(packet, flowId, dstIp);
        NS_LOG_WARN("Old flow entry is blocked on satellite downlink");
        return nullptr;
    }
    else
    {
        NS_LOG_WARN("No matching flow entry found");
        return nullptr; // 表示未找到匹配条目
    }
}

int32_t
satelliteNetDevice::LookupPortIndexForNetDevice(Ptr<NetDevice> dev) const
{
    if (!dev) return -1;
    auto it = m_portIndexCache.find(PeekPointer(dev));
    if (it != m_portIndexCache.end())
    {
        return static_cast<int32_t>(it->second);
    }
    return -1;
}

void
satelliteNetDevice::AddFlowEntry(FlowEntry entry)
{
    if (m_flowTable)
    {
        m_flowTable->AddFlowEntry(entry);
    }
    else
    {
        NS_LOG_ERROR("Flow Table is not initialized!");
    }
}

uint32_t
satelliteNetDevice::GetNSwitchPorts() const
{
    NS_LOG_FUNCTION_NOARGS();
    return m_ports.size();
}

sat::Port
satelliteNetDevice::GetSwitchPort(uint32_t n) const
{
    NS_LOG_FUNCTION_NOARGS();
    return m_ports[n];
}

int
satelliteNetDevice::GetSwitchPortIndex(sat::Port p)
{
    for (size_t i = 0; i < m_ports.size(); i++)
    {
        if (m_ports[i].netdev == p.netdev)
        {
            return i;
        }
    }
    return -1;
}

void
satelliteNetDevice::GetFlowtable()
{
    m_flowTable->PrintFlowTable();
}

void
satelliteNetDevice::SetFlowTable(std::vector<std::string> flowtable)
{
    // 清空现有流表
    m_flowTable->ClearFlowTable();

    for (const auto& entry : flowtable)
    {
        if (!entry.empty())
        {
            std::istringstream iss(entry);
            std::string dst, gw, pri, act, port, index, flowId;

            // 按 , 分割流表项的各个部分
            if (std::getline(iss, dst, ',') && std::getline(iss, gw, ',') &&
                std::getline(iss, pri, ',') && std::getline(iss, act, ',') &&
                std::getline(iss, port, ',') && std::getline(iss, index, ','))
            {
                // 检查是否有 flowId 字段
                if (std::getline(iss, flowId))
                {
                    // 有 flowId 的情况
                    FlowEntry thisentry(dst, gw, pri, act, port, index, flowId);
                    m_flowTable->AddFlowEntry(thisentry);
                    // m_flowTable->PrintFlowTable();
                }
                else
                {
                    // 无 flowId 的情况
                    FlowEntry thisentry(dst, gw, pri, act, port, index);
                    m_flowTable->AddFlowEntry(thisentry);
                }
            }
        }
    }
}

std::vector<std::pair<uint32_t, FlowEntry>>
satelliteNetDevice::ExportFlowTableEntries() const
{
    if (!m_flowTable)
    {
        return {};
    }
    return m_flowTable->ExportNewFlowEntries();
}

std::vector<std::pair<uint32_t, FlowEntry>>
satelliteNetDevice::ExportOldFlowTableEntries() const
{
    if (!m_flowTable)
    {
        return {};
    }
    return m_flowTable->ExportOldFlowEntries();
}

} // namespace ns3
