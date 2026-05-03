#include "ground-device.h"
#include "device-packet-helpers.h"
#include "ns3/flow-id-tag.h"
#include "ns3/seq-ts-header.h"
#include "ns3/tcp-l4-protocol.h"
#include "ns3/udp-l4-protocol.h"

#include <utility>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("groundNetDevice");

NS_OBJECT_ENSURE_REGISTERED(groundNetDevice);
groundNetDevice::ForwardTraceCallback groundNetDevice::m_forwardTraceCallback;

TypeId
groundNetDevice::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::groundNetDevice")
            .SetParent<NetDevice>()
            .SetGroupName("ground")
            .AddConstructor<groundNetDevice>()
            .AddAttribute("FlowTableLookupDelay",
                          "A real switch will have an overhead for looking up in the flow table. "
                          "For the default, we simulate a standard TCAM on an FPGA.",
                          TimeValue(NanoSeconds(30)),
                          MakeTimeAccessor(&groundNetDevice::m_lookupDelay),
                          MakeTimeChecker())
            .AddAttribute("Flags", // Note: The Controller can configure this value, overriding the
                                   // user's setting.
                          "Flags to turn different functionality on/off, such as whether to inform "
                          "the controller when a flow expires, or how to handle fragments.",
                          UintegerValue(0), // Look at the ofp_config_flags enum in
                                            // openflow/include/openflow.h for options.
                          MakeUintegerAccessor(&groundNetDevice::m_flags),
                          MakeUintegerChecker<uint16_t>());
    return tid;
}

void
groundNetDevice::SetForwardTraceCallback(ForwardTraceCallback callback)
{
    m_forwardTraceCallback = std::move(callback);
}

groundNetDevice::groundNetDevice()
    : m_node(nullptr),
      m_ifIndex(0),
      m_mtu(0xffff)
{
    NS_LOG_FUNCTION_NOARGS();

    m_channel = CreateObject<BridgeChannel>();
    // time_init(); // OFSI's clock; needed to use the buffer storage system.
    // // m_lastTimeout = time_now ();

    m_ports.reserve(MAX_PORTS);
    m_flowTable = std::make_unique<FlowTable>();
}

groundNetDevice::~groundNetDevice()
{
    NS_LOG_FUNCTION_NOARGS();
}

void
groundNetDevice::DoDispose()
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
groundNetDevice::AddSwitchPort(Ptr<NetDevice> switchPort)
{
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

    if (m_ports.size() < MAX_PORTS)//判断端口是否已满
    {
        sat::Port p;
        p.config = 0;
        p.netdev = switchPort;
        m_ports.push_back(p);//添加端口
        m_portIndexCache[PeekPointer(switchPort)] = m_ports.size() - 1;

        NS_LOG_DEBUG("RegisterProtocolHandler for " << switchPort->GetInstanceTypeId().GetName());
        m_node->RegisterProtocolHandler(MakeCallback(&groundNetDevice::ReceiveFromDevice, this),
                                        0,//优先级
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
groundNetDevice::SetIfIndex(const uint32_t index)//interface
{
    NS_LOG_FUNCTION_NOARGS();
    m_ifIndex = index;
}

// 接口索引
uint32_t
groundNetDevice::GetIfIndex() const
{
    NS_LOG_FUNCTION_NOARGS();
    return m_ifIndex;
}

Ptr<Channel>
groundNetDevice::GetChannel() const
{
    NS_LOG_FUNCTION_NOARGS();
    return m_channel;
}

void
groundNetDevice::SetAddress(Address address)
{
    NS_LOG_FUNCTION_NOARGS();
    m_address = Mac48Address::ConvertFrom(address);
}

Address
groundNetDevice::GetAddress() const
{
    NS_LOG_FUNCTION_NOARGS();
    return m_address;
}

// 数据包最大尺寸
bool
groundNetDevice::SetMtu(const uint16_t mtu)//set most transfer unit
{
    NS_LOG_FUNCTION_NOARGS();
    m_mtu = mtu;
    return true;
}

uint16_t
groundNetDevice::GetMtu() const
{
    NS_LOG_FUNCTION_NOARGS();
    return m_mtu;
}

bool
groundNetDevice::IsLinkUp() const
{
    NS_LOG_FUNCTION_NOARGS();//NS_LOG_FUNCTION_NOARGS()是NS_LOG_FUNCTION的简化，用于记录函数调用信息
    return true;
}

void
groundNetDevice::AddLinkChangeCallback(Callback<void> callback)
{
}

// 广播设备
bool
groundNetDevice::IsBroadcast() const
{
    NS_LOG_FUNCTION_NOARGS();
    return true;
}

Address
groundNetDevice::GetBroadcast() const
{
    NS_LOG_FUNCTION_NOARGS();
    return Mac48Address("ff:ff:ff:ff:ff:ff");
}

// 多播
bool
groundNetDevice::IsMulticast() const
{
    NS_LOG_FUNCTION_NOARGS();
    return true;
}

Address
groundNetDevice::GetMulticast(Ipv4Address multicastGroup) const
{
    NS_LOG_FUNCTION(this << multicastGroup);
    Mac48Address multicast = Mac48Address::GetMulticast(multicastGroup);
    return multicast;
}

bool
groundNetDevice::IsPointToPoint() const
{
    NS_LOG_FUNCTION_NOARGS();
    return false;
}

bool
groundNetDevice::IsBridge() const
{
    NS_LOG_FUNCTION_NOARGS();
    return true;
}

bool
groundNetDevice::Send(Ptr<Packet> packet, const Address& dest, uint16_t protocolNumber)//protocol number指的是协议号，用于标识数据包的协议类型
{
    NS_LOG_FUNCTION_NOARGS();
    return SendFrom(packet, m_address, dest, protocolNumber);
}

bool
groundNetDevice::SendFrom(Ptr<Packet> packet,
                          const Address& src,
                          const Address& dest,
                          uint16_t protocolNumber)
{
    NS_LOG_FUNCTION_NOARGS();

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
groundNetDevice::GetNode() const
{
    NS_LOG_FUNCTION_NOARGS();
    return m_node;
}

void
groundNetDevice::SetNode(Ptr<Node> node)
{
    NS_LOG_FUNCTION_NOARGS();
    m_node = node;
}

bool
groundNetDevice::NeedsArp() const
{
    NS_LOG_FUNCTION_NOARGS();
    return true;
}

void
groundNetDevice::SetReceiveCallback(NetDevice::ReceiveCallback cb)
{
    NS_LOG_FUNCTION_NOARGS();
    m_rxCallback = cb;
}

void
groundNetDevice::SetPromiscReceiveCallback(NetDevice::PromiscReceiveCallback cb)//promiscuous mode指的是允许网卡接收所有经过它的数据流量，而不仅仅是发给它的数据包。
{
    NS_LOG_FUNCTION_NOARGS();
    m_promiscRxCallback = cb;
}

void
groundNetDevice::SetIp2MacMappings(std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac)
{
    m_ip2mac = std::move(ip2mac);
    m_ip2macCache.clear();
    m_ip2macCacheValid = false;
}

bool
groundNetDevice::SupportsSendFrom() const
{
    NS_LOG_FUNCTION_NOARGS();
    return true;
}

Address
groundNetDevice::GetMulticast(Ipv6Address addr) const
{
    NS_LOG_FUNCTION(this << addr);
    return Mac48Address::GetMulticast(addr);
}

void
groundNetDevice::ReceiveFromDevice(Ptr<NetDevice> netdev,
                                   Ptr<const Packet> packet,
                                   uint16_t protocol,
                                   const Address& src,
                                   const Address& dst,
                                   PacketType packetType)
{
    NS_LOG_FUNCTION_NOARGS();
    NS_LOG_INFO("--------------------------------------------");
    NS_LOG_DEBUG("UID is " << packet->GetUid());
    // std::cout << "UID is " << packet->GetUid() << std::endl;
    if (!m_promiscRxCallback.IsNull())
    {
        m_promiscRxCallback(this, packet, protocol, src, dst, packetType);
    }

    if (protocol == 0x0800 && IsLocalIpv4Destination(m_node, packet))
    {
        return;
    }

//    Mac48Address dst48 = Mac48Address::ConvertFrom(dst);
//    NS_LOG_INFO("Received packet from " << Mac48Address::ConvertFrom(src) << " looking for "
//                                        << dst48);
    // std::cout << "Received packet from " << Mac48Address::ConvertFrom(src) << " looking for "
    // << dst48 << std::endl;
    auto portIt = m_portIndexCache.find(PeekPointer(netdev));
    if (portIt != m_portIndexCache.end())
    {
        RunThroughFlowTable(packet->Copy());
        return;
    }

    for (size_t i = 0; i < m_ports.size(); i++)
    {
        if (m_ports[i].netdev == netdev)//判断端口是否是接收到的数据包的源端口
        {
            m_portIndexCache[PeekPointer(netdev)] = i;
            // std::cout << "groundNetDevice::Receive" << std::endl;
            RunThroughFlowTable(packet->Copy());
            break;
        }
    }
}

void
groundNetDevice::OutputPacket(Ptr<const Packet> packet, int out_port, Ipv4Address gw)
{
    if (out_port >= 0 && out_port < MAX_PORTS)
    {
        sat::Port& p = m_ports[out_port];
        NS_LOG_INFO("Sending packet " << packet->GetUid() << " over port " << out_port);
        // Address src = p.netdev->GetAddress();
        // std::cout << dest << std::endl;
        Mac48Address nexthop = LookupNextHopMac(gw);
        if (p.netdev->Send(packet->Copy(), nexthop, 0x0800))
        {
            p.tx_packets++;
        }
        else
        {
            p.tx_dropped++;
        }
        return;
    }

    NS_LOG_DEBUG("can't forward to bad port " << out_port);
}

Mac48Address
groundNetDevice::LookupNextHopMac(Ipv4Address gw) const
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
groundNetDevice::RebuildIp2MacCache() const
{
    m_ip2macCache.clear();
    m_ip2macCache.reserve(m_ip2mac.size());
    for (const auto& entry : m_ip2mac)
    {
        m_ip2macCache[entry.first.Get()] = entry.second;
    }
    m_ip2macCacheValid = true;
}

void
groundNetDevice::RunThroughFlowTable(Ptr<Packet> packet)
{

    // 提取 IPv4 头部
    Ipv4Header header;
    packet->PeekHeader(header);//PeekHeader()函数用于查看数据包的头部，但不移动数据包的读取指针。
    Ipv4Address srcIp = header.GetSource();
    Ipv4Address dstIp = header.GetDestination();

    // 从标签中获取FlowID
    uint32_t flowId = GetPacketFlowId(packet);
    const bool hasFlowTag = (flowId != 9999999);
    uint32_t sequence = 0;
    const bool hasSequence = TryGetPacketSequence(packet, sequence);

    const auto debugMatch = m_flowTable->LookupFlowForDebug(dstIp, flowId, false);
    // 查找匹配的流表条目
    std::pair<int, Ipv4Address> out = m_flowTable->MatchFlow(dstIp, flowId);
    int outport = out.first;
    Ipv4Address gw = out.second;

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
        trace.matchedKey = debugMatch.matchedKey;
        trace.action = action;
        trace.outputPort = outport;
        trace.outNodeIndex = debugMatch.matched ? debugMatch.entry.outNodeIndex : -1;
        trace.nextHopIp = (outport >= 0) ? gw : (debugMatch.matched ? debugMatch.entry.gwIp
                                                                     : Ipv4Address::GetZero());
        trace.reason = reason;
        m_forwardTraceCallback(trace);
    }

    if (outport >= 0)
    {
        OutputPacket(packet, outport, gw);
    }
    else if (outport == -1)
    {
        NS_LOG_WARN("Packet dropped");
    }
    else if (outport == -3)
    {
        NS_LOG_INFO("Changing flow table based on packet");
        ChangeFlowTable(packet); // 调用修改流表的方法
    }
    else
    {
        NS_LOG_WARN("No matching flow entry found");
    }
}

Ptr<Ipv4Route>
groundNetDevice::SearchRoute(Ptr<Packet> packet)
{
    // 提取 IPv4 头部
    Ipv4Header header;
    packet->PeekHeader(header);
    Ipv4Address srcIp = header.GetSource();
    Ipv4Address dstIp = header.GetDestination();

    // std::cout << "=== SearchRoute Debug ===" << std::endl;
    // std::cout << "packet->FlowID: " << packet->FlowID << std::endl;
    // std::cout << "hasFlowId: " << hasFlowId << std::endl;
    // std::cout << "flowId: " << flowId << std::endl;
    // std::cout << "dstIp: " << dstIp << std::endl;
    // std::cout << "packet size: " << packet->GetSize() << std::endl;
    // NS_LOG_INFO("flowId: " << flowId << " dstIp: " << dstIp);

    // 从标签中获取FlowID
    uint32_t flowId = GetPacketFlowId(packet);


    // 查找匹配的流表条目
    std::pair<int, Ipv4Address> out = m_flowTable->MatchFlow(dstIp, flowId);
    int outport = out.first;
    Ipv4Address gw = out.second;
    NS_LOG_INFO("outport: " << outport << " gw: " << gw);

    if (outport >= 0)
    {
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
        return nullptr; // 表示需要修改流表
    }
    else
    {
        NS_LOG_WARN("No matching flow entry found");
        return nullptr; // 表示未找到匹配条目
    }
}

void
groundNetDevice::AddFlowEntry(FlowEntry entry)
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
groundNetDevice::GetNSwitchPorts() const
{
    NS_LOG_FUNCTION_NOARGS();
    return m_ports.size();
}

sat::Port
groundNetDevice::GetSwitchPort(uint32_t n) const
{
    NS_LOG_FUNCTION_NOARGS();
    return m_ports[n];
}

int
groundNetDevice::GetSwitchPortIndex(sat::Port p)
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
groundNetDevice::ChangeFlowTable(Ptr<Packet> packet)
{
    ns3::Ipv4Header header;
    packet->RemoveHeader(header);

    // 获取packet中的数据
    std::string data;
    data.resize(packet->GetSize());
    packet->CopyData(reinterpret_cast<uint8_t*>(&data[0]), packet->GetSize());//CopyData()函数用于将数据包中的数据复制到指定的内存区域。
    // std::cout << data << std::endl;
    handledata(data);
//    m_flowTable->PrintFlowTable();
}

void
groundNetDevice::handledata(std::string data)
{
    size_t startPos = data.find("start");
    if (startPos != std::string::npos)
    {
        m_flowTable->ClearFlowTable();
        data = data.substr(startPos + 5);
        //std::cout << "Data: " << data << std::endl;
        // std::cout << "startPos" << startPos << std::endl;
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
            if (std::getline(iss, dst, ',') && 
                std::getline(iss, pri, ',') && std::getline(iss, gw, ',') &&
                std::getline(iss, act, ',') && std::getline(iss, port, ',') &&
                std::getline(iss, index))
            {
                // 创建 FlowEntry 并添加到流表中
                FlowEntry thisentry(dst, gw, pri, act, port, index);
                m_flowTable->AddFlowEntry(thisentry);
            }
        }
    }

    }

}
void
groundNetDevice::GetFlowtable()
{
    m_flowTable->PrintFlowTable();
}

void
groundNetDevice::SetFlowTable(std::vector<std::string> flowtable)
{
    // 清空现有流表
    // m_flowTable->ClearFlowTable();

    for (const auto& entry : flowtable)
    {
        if (!entry.empty())
        {
            std::istringstream iss(entry);
            std::string dst, gw, pri, act, port, index, flowId;

            // 按 , 分割流表项的各个部分
            if (std::getline(iss, dst, ',') && 
                std::getline(iss, gw, ',') && 
                std::getline(iss, pri, ',') &&
                std::getline(iss, act, ',') && 
                std::getline(iss, port, ',') &&
                std::getline(iss, index, ','))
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
groundNetDevice::ExportFlowTableEntries() const
{
    if (!m_flowTable)
    {
        return {};
    }
    return m_flowTable->ExportNewFlowEntries();
}

std::vector<std::pair<uint32_t, FlowEntry>>
groundNetDevice::ExportOldFlowTableEntries() const
{
    if (!m_flowTable)
    {
        return {};
    }
    return m_flowTable->ExportOldFlowEntries();
}

} // namespace ns3
