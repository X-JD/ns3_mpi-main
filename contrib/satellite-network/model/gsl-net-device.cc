/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
/*
 * Copyright (c) 2007, 2008 University of Washington
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation;
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 * (Based on point-to-point network device)
 * Author: Andre Aguas  March 2020
 *         Simon        2020
 */

#include "gsl-net-device.h"

#include "gsl-channel.h"

#include "ns3/error-model.h"
#include "ns3/llc-snap-header.h"
#include "ns3/log.h"
#include "ns3/mac48-address.h"
#include "ns3/node-container.h"
#include "ns3/pointer.h"
#include "ns3/ppp-header.h"
#include "ns3/queue.h"
#include "ns3/simulator.h"
#include "ns3/trace-source-accessor.h"
#include "ns3/uinteger.h"

// #ifdef NS3_MPI
// #include "ns3/mpi-receiver.h"//#################################################我改了这里试试#############################################################
// #endif


namespace ns3
{

NS_LOG_COMPONENT_DEFINE("GSLNetDevice");

NS_OBJECT_ENSURE_REGISTERED(GSLNetDevice);

TypeId
GSLNetDevice::GetTypeId(void)
{
    static TypeId tid =
        TypeId("ns3::GSLNetDevice")
            .SetParent<NetDevice>()
            .SetGroupName("PointToPoint")
            .AddConstructor<GSLNetDevice>()
            .AddAttribute("Mtu",
                          "The MAC-level Maximum Transmission Unit",
                          UintegerValue(DEFAULT_MTU),
                          MakeUintegerAccessor(&GSLNetDevice::SetMtu, &GSLNetDevice::GetMtu),
                          MakeUintegerChecker<uint16_t>())
            .AddAttribute("Address",
                          "The MAC address of this device.",
                          Mac48AddressValue(Mac48Address("ff:ff:ff:ff:ff:ff")),
                          MakeMac48AddressAccessor(&GSLNetDevice::m_address),
                          MakeMac48AddressChecker())
            .AddAttribute("DataRate",
                          "The default data rate for point to point links",
                          DataRateValue(DataRate("32768b/s")),
                          MakeDataRateAccessor(&GSLNetDevice::m_bps),
                          MakeDataRateChecker())
            .AddAttribute("ReceiveErrorModel",
                          "The receiver error model used to simulate packet loss",
                          PointerValue(),
                          MakePointerAccessor(&GSLNetDevice::m_receiveErrorModel),
                          MakePointerChecker<ErrorModel>())
            .AddAttribute("InterframeGap",
                          "The time to wait between packet (frame) transmissions",
                          TimeValue(Seconds(0.0)),
                          MakeTimeAccessor(&GSLNetDevice::m_tInterframeGap),
                          MakeTimeChecker())

            //
            // Transmit queueing discipline for the device which includes its own set
            // of trace hooks.
            //
            .AddAttribute("TxQueue",
                          "A queue to use as the transmit queue in the device.",
                          PointerValue(),
                          MakePointerAccessor(&GSLNetDevice::m_queue),
                          MakePointerChecker<Queue<Packet>>())

            //
            // Trace sources at the "top" of the net device, where packets transition
            // to/from higher layers.
            //
            .AddTraceSource("MacTx",
                            "Trace source indicating a packet has arrived "
                            "for transmission by this device",
                            MakeTraceSourceAccessor(&GSLNetDevice::m_macTxTrace),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("MacTxDrop",
                            "Trace source indicating a packet has been dropped "
                            "by the device before transmission",
                            MakeTraceSourceAccessor(&GSLNetDevice::m_macTxDropTrace),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("MacPromiscRx",
                            "A packet has been received by this device, "
                            "has been passed up from the physical layer "
                            "and is being forwarded up the local protocol stack.  "
                            "This is a promiscuous trace,",
                            MakeTraceSourceAccessor(&GSLNetDevice::m_macPromiscRxTrace),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("MacRx",
                            "A packet has been received by this device, "
                            "has been passed up from the physical layer "
                            "and is being forwarded up the local protocol stack.  "
                            "This is a non-promiscuous trace,",
                            MakeTraceSourceAccessor(&GSLNetDevice::m_macRxTrace),
                            "ns3::Packet::TracedCallback")
#if 0
    // Not currently implemented for this device
    .AddTraceSource ("MacRxDrop", 
                     "Trace source indicating a packet was dropped "
                     "before being forwarded up the stack",
                     MakeTraceSourceAccessor (&GSLNetDevice::m_macRxDropTrace),
                     "ns3::Packet::TracedCallback")
#endif
            //
            // Trace sources at the "bottom" of the net device, where packets transition
            // to/from the channel.
            //
            .AddTraceSource("PhyTxBegin",
                            "Trace source indicating a packet has begun "
                            "transmitting over the channel",
                            MakeTraceSourceAccessor(&GSLNetDevice::m_phyTxBeginTrace),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("PhyTxEnd",
                            "Trace source indicating a packet has been "
                            "completely transmitted over the channel",
                            MakeTraceSourceAccessor(&GSLNetDevice::m_phyTxEndTrace),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("PhyTxDrop",
                            "Trace source indicating a packet has been "
                            "dropped by the device during transmission",
                            MakeTraceSourceAccessor(&GSLNetDevice::m_phyTxDropTrace),
                            "ns3::Packet::TracedCallback")
#if 0
    // Not currently implemented for this device
    .AddTraceSource ("PhyRxBegin", 
                     "Trace source indicating a packet has begun "
                     "being received by the device",
                     MakeTraceSourceAccessor (&GSLNetDevice::m_phyRxBeginTrace),
                     "ns3::Packet::TracedCallback")
#endif
            .AddTraceSource("PhyRxEnd",
                            "Trace source indicating a packet has been "
                            "completely received by the device",
                            MakeTraceSourceAccessor(&GSLNetDevice::m_phyRxEndTrace),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("PhyRxDrop",
                            "Trace source indicating a packet has been "
                            "dropped by the device during reception",
                            MakeTraceSourceAccessor(&GSLNetDevice::m_phyRxDropTrace),
                            "ns3::Packet::TracedCallback")

            //
            // Trace sources designed to simulate a packet sniffer facility (tcpdump).
            // Note that there is really no difference between promiscuous and
            // non-promiscuous traces in a point-to-point link.
            //
            .AddTraceSource("Sniffer",
                            "Trace source simulating a non-promiscuous packet sniffer "
                            "attached to the device",
                            MakeTraceSourceAccessor(&GSLNetDevice::m_snifferTrace),
                            "ns3::Packet::TracedCallback")
            .AddTraceSource("PromiscSniffer",
                            "Trace source simulating a promiscuous packet sniffer "
                            "attached to the device",
                            MakeTraceSourceAccessor(&GSLNetDevice::m_promiscSnifferTrace),
                            "ns3::Packet::TracedCallback");
    return tid;
}

GSLNetDevice::GSLNetDevice()
    : txcount(0),
      rxcount(0),
      is_satellite(true),
      m_txMachineState(READY),
      m_channel(0),
      m_linkUp(false),
      m_currentPkt(0)

{
    NS_LOG_FUNCTION(this);
    has_downlink_queue = false;
    // std::cout << "have_sent:" << have_sent << std::endl;
    // #ifdef NS3_MPI
    // Ptr<MpiReceiver> mpiRec = CreateObject<MpiReceiver>();
    // mpiRec->SetReceiveCallback(MakeCallback(&GSLNetDevice::DoMpiReceive, this));//#################################################我改了这里试试#############################################################
    // this->AggregateObject(mpiRec);
    // #endif
}

GSLNetDevice::~GSLNetDevice()
{
    NS_LOG_FUNCTION(this);
}

void
GSLNetDevice::AddHeader(Ptr<Packet> p, uint16_t protocolNumber)
{
    NS_LOG_FUNCTION(this << p << protocolNumber);
    PppHeader ppp;
    ppp.SetProtocol(EtherToPpp(protocolNumber));//EtherToPpp函数将以太网协议号转换为PPP协议号
    p->AddHeader(ppp);
}

bool
GSLNetDevice::ProcessHeader(Ptr<Packet> p, uint16_t& param)
{
    NS_LOG_FUNCTION(this << p << param);
    PppHeader ppp;
    p->RemoveHeader(ppp);
    param = PppToEther(ppp.GetProtocol());//PppToEther函数将PPP协议号转换为以太网协议号
    return true;
}

void
GSLNetDevice::DoDispose()
{
    NS_LOG_FUNCTION(this);
    m_node = 0;
    m_channel = 0;
    m_receiveErrorModel = 0;
    m_currentPkt = 0;
    m_queue = 0;
    while (!m_queueDests.empty())
    {
        m_queueDests.pop();
    }
    NetDevice::DoDispose();
}

void
GSLNetDevice::SetDataRate(DataRate bps)
{
    NS_LOG_FUNCTION(this);
    m_bps = bps;
}

void
GSLNetDevice::SetInterframeGap(Time t)
{
    NS_LOG_FUNCTION(this << t.GetSeconds());
    m_tInterframeGap = t;
}

bool
GSLNetDevice::TransmitStart(Ptr<Packet> p, const Address dest)
{
    NS_LOG_FUNCTION(this << p);

    if (!p)
    {
        NS_LOG_WARN("GSLNetDevice::TransmitStart drop: null packet");
        return false;
    }

    if (!m_channel)
    {
        NS_LOG_WARN("GSLNetDevice::TransmitStart drop: null channel");
        m_phyTxDropTrace(p);
        return false;
    }

    Mac48Address address48 = Mac48Address::ConvertFrom(dest);
    auto it = m_channel->m_link.find(address48);
    if (it == m_channel->m_link.end() || !(it->second))
    {
        NS_LOG_WARN("GSLNetDevice::TransmitStart drop: destination MAC not reachable: "
                    << address48);
        m_phyTxDropTrace(p);
        return false;
    }

    Ptr<GSLNetDevice> dst = it->second;
    Ptr<Node> dstNode = dst->GetNode();
    if (!dstNode)
    {
        NS_LOG_WARN("GSLNetDevice::TransmitStart drop: destination device has no node");
        m_phyTxDropTrace(p);
        return false;
    }

    DataRate rate = dst->IsSatellite() ? m_bps : dst->GetDataRate();
    if (rate.GetBitRate() == 0)
    {
        NS_LOG_WARN("GSLNetDevice::TransmitStart drop: zero data rate toward " << address48);
        m_phyTxDropTrace(p);
        return false;
    }

    if (m_txMachineState != READY)
    {
        NS_LOG_WARN("GSLNetDevice::TransmitStart drop: transmitter is busy");
        m_phyTxDropTrace(p);
        return false;
    }

    m_txMachineState = BUSY;
    m_currentPkt = p;
    m_phyTxBeginTrace(m_currentPkt);

    Time txTime = rate.CalculateBytesTxTime(p->GetSize());
    Time txCompleteTime = txTime + m_tInterframeGap;

    bool result = m_channel->TransmitStart(p, this, dest, txTime);
    if (!result)
    {
        m_phyTxDropTrace(p);
        m_currentPkt = nullptr;
        m_txMachineState = READY;
        return false;
    }

    Simulator::Schedule(txCompleteTime, &GSLNetDevice::TransmitComplete, this, dest);

    NS_LOG_FUNCTION(this << " done");
    return true;
}

void
GSLNetDevice::TransmitComplete(const Address dest)
{
    NS_LOG_FUNCTION(this);

    //
    // This function is called to when we're all done transmitting a packet.
    // We try and pull another packet off of the transmit queue.  If the queue
    // is empty, we are done, otherwise we need to start transmitting the
    // next packet.
    //
    NS_ASSERT_MSG(m_txMachineState == BUSY, "Must be BUSY if transmitting");
    m_txMachineState = READY;

    NS_ASSERT_MSG(m_currentPkt != nullptr, "GSLNetDevice::TransmitComplete(): m_currentPkt zero");

    m_phyTxEndTrace(m_currentPkt);//phytxendtrace是传输结束的跟踪
    m_currentPkt = 0;
    txcount++;
    Ptr<Packet> p = m_queue->Dequeue();
    if (p == nullptr)
    {
        NS_LOG_INFO("No pending packets in device queue after tx complete");
        return;
    }
    Address next_dest = m_queueDests.front();//queueDests是目标地址的队列
    m_queueDests.pop();

    //
    // Got another packet off of the queue, so start the transmit process again.
    //
    m_snifferTrace(p);
    m_promiscSnifferTrace(p);
    TransmitStart(p, next_dest);
}

bool
GSLNetDevice::Attach(Ptr<GSLChannel> ch)
{
    NS_LOG_FUNCTION(this << &ch);

    m_channel = ch;

    m_channel->Attach(this);//attach函数将设备添加到通道中

    //
    // This device is up whenever it is attached to a channel.  A better plan
    // would be to have the link come up when both devices are attached, but this
    // is not done for now.
    //
    NotifyLinkUp();//notifylinkup函数通知通道已连接
    return true;
}

void
GSLNetDevice::SetQueue(Ptr<Queue<Packet>> q)
{
    NS_LOG_FUNCTION(this << q);
    m_queue = q;
}

void
GSLNetDevice::SetReceiveErrorModel(Ptr<ErrorModel> em)
{
    NS_LOG_FUNCTION(this << em);
    m_receiveErrorModel = em;
}

void
GSLNetDevice::Receive(Ptr<Packet> packet)
{
    NS_LOG_FUNCTION(this << packet << this->GetNode()->GetId());
    uint16_t protocol = 0;
    NS_LOG_INFO("node is " << this->GetNode()->GetId() << " " << Simulator::Now());
    NS_LOG_INFO("systemid is " << this->GetNode()->GetSystemId());

    if (m_receiveErrorModel && m_receiveErrorModel->IsCorrupt(packet))
    {
        //
        // If we have an error model and it indicates that it is time to lose a
        // corrupted packet, don't forward this packet up, let it go.
        //
        m_phyRxDropTrace(packet);
    }
    else
    {
        //
        // Hit the trace hooks.  All of these hooks are in the same place in this
        // device because it is so simple, but this is not usually the case in
        // more complicated devices.
        //
        m_snifferTrace(packet);
        m_promiscSnifferTrace(packet);
        m_phyRxEndTrace(packet);//phyrxendtrace是接收结束的跟踪

        //
        // Trace sinks will expect complete packets, not packets without some of the
        // headers.
        //
        Ptr<Packet> originalPacket = packet->Copy();

        //
        // Strip off the point-to-point protocol header and forward this packet
        // up the protocol stack.  Since this is a simple point-to-point link,
        // there is no difference in what the promisc callback sees and what the
        // normal receive callback sees.
        //
        ProcessHeader(packet, protocol);

        if (!m_promiscCallback.IsNull())
        {
            m_macPromiscRxTrace(originalPacket);
            //   the from address is incorrect (because it is unknown), but no effect is noticed on
            // traffic reception
            //   a solution would require changes to NS3 core to support send and receive that
            //   receive a
            // 'from' argument for distributed simulator
            m_promiscCallback(this,
                              packet,
                              protocol,
                              GetAddress(),
                              GetAddress(),
                              NetDevice::PACKET_HOST);
        }

        m_macRxTrace(originalPacket);
        m_rxCallback(this, packet, protocol, GetAddress());
        rxcount++;
    }
}

Ptr<Queue<Packet>>
GSLNetDevice::GetQueue(void) const
{
    NS_LOG_FUNCTION(this);

    return m_queue;
}

void
GSLNetDevice::NotifyLinkUp(void)
{
    NS_LOG_FUNCTION(this);
    m_linkUp = true;
    m_linkChangeCallbacks();//linkchangecallbacks是链接变化的回调函数
}

void
GSLNetDevice::SetIfIndex(const uint32_t index)//interface
{
    NS_LOG_FUNCTION(this);
    m_ifIndex = index;
}

uint32_t
GSLNetDevice::GetIfIndex(void) const
{
    return m_ifIndex;
}

Ptr<Channel>
GSLNetDevice::GetChannel(void) const
{
    return m_channel;
}

void
GSLNetDevice::SetAddress(Address address)
{
    NS_LOG_FUNCTION(this << address);
    m_address = Mac48Address::ConvertFrom(address);
}

Address
GSLNetDevice::GetAddress(void) const
{
    return m_address;
}

bool
GSLNetDevice::IsLinkUp(void) const
{
    NS_LOG_FUNCTION(this);
    return m_linkUp;
}

void
GSLNetDevice::AddLinkChangeCallback(Callback<void> callback)
{
    NS_LOG_FUNCTION(this);
    m_linkChangeCallbacks.ConnectWithoutContext(callback);
}

bool
GSLNetDevice::IsBroadcast(void) const
{
    NS_LOG_FUNCTION(this);
    return true; // We return true such that the normal Internet stack can be installed, because ARP
                 // needs true here
}

Address
GSLNetDevice::GetBroadcast(void) const
{
    NS_LOG_FUNCTION(this);
    throw std::runtime_error("Broadcast not supported (only ARP would use broadcast, whose cache "
                             "should have already been filled).");
}

bool
GSLNetDevice::IsMulticast(void) const
{
    NS_LOG_FUNCTION(this);
    return false;
}

Address
GSLNetDevice::GetMulticast(Ipv4Address multicastGroup) const
{
    NS_LOG_FUNCTION(this);
    throw std::runtime_error("Multicast not supported.");
}

Address
GSLNetDevice::GetMulticast(Ipv6Address addr) const
{
    NS_LOG_FUNCTION(this << addr);
    throw std::runtime_error("Multicast not supported.");
}

bool
GSLNetDevice::IsPointToPoint(void) const
{
    NS_LOG_FUNCTION(this);
    return true;
}

bool
GSLNetDevice::IsBridge(void) const
{
    NS_LOG_FUNCTION(this);
    return false;
}

bool
GSLNetDevice::Send(Ptr<Packet> packet, const Address& dest, uint16_t protocolNumber)
{
    NS_LOG_FUNCTION(this << packet << dest << protocolNumber);
    NS_LOG_INFO("p=" << packet << ", dest=" << &dest);
    NS_LOG_INFO("UID is " << packet->GetUid());
    NS_LOG_INFO("node is " << this->GetNode()->GetId() << " " << Simulator::Now());
    NS_LOG_INFO("systemid is " << this->GetNode()->GetSystemId());

    //    if(packet->GetUid() > 245000 && packet->GetUid() < 246000)
    //    {
    //
    //        std::cout << Simulator::Now() << "  UID:  " << packet->GetUid()<<" "
    //        <<m_queue->GetNPackets()<<std::endl;
    //
    //    }
    //
    // If IsLinkUp() is false it means there is no channel to send any packet
    // over so we just hit the drop trace on the packet and return an error.
    //
    if (IsLinkUp() == false)
    {
        m_macTxDropTrace(packet);
        return false;
    }
    // std::cout << m_bps<<std::endl;
    //        std::cout<< m_queue->GetMaxSize()<<std::endl;
    // Stick a point to point protocol header on the packet in preparation for
    // shoving it out the door.
    //
    AddHeader(packet, protocolNumber);

    m_macTxTrace(packet);
    if (this->has_downlink_queue)
    {
        if (m_downlinkQueue->Enqueue(packet))
        {
            m_downlinkQueue->PushDest(dest);
            if (m_txMachineState == READY)
            {
                packet = m_downlinkQueue->Dequeue();
                Address next_dest = m_downlinkQueue->PopDest();
                // 当有数据包到达时，同时触发两种嗅探器，记录传输的包
                m_snifferTrace(packet);
                m_promiscSnifferTrace(packet);
                bool ret = TransmitStart(packet, next_dest);
                return ret;
            }
            return true;
        }
        else
        {
            m_macTxDropTrace(packet);
            if (m_txMachineState == READY)
            {
                packet = m_downlinkQueue->Dequeue();
                Address next_dest = m_downlinkQueue->PopDest();
                m_snifferTrace(packet);
                m_promiscSnifferTrace(packet);
                bool ret = TransmitStart(packet, next_dest);
                return ret;
            }
            return true;
        }
        return false;
    }
    else
    {
        // if (m_queue->Enqueue(packet))
        // {
        //     m_queueDests.push(dest);
        //     //
        //     // If the channel is ready for transition we send the packet right now
        //     //
        //     if (m_txMachineState == READY)
        //     {
        //         packet = m_queue->Dequeue();
        //         Address next_dest = m_queueDests.front();
        //         m_queueDests.pop();
        //         m_snifferTrace(packet);
        //         m_promiscSnifferTrace(packet);
        //         bool ret = TransmitStart(packet, next_dest);
        //         return ret;
        //     }
        //     return true;
        // }
        // else
        // {
        //     m_macTxDropTrace(packet);
        //     if (m_txMachineState == READY)
        //     {
        //         packet = m_queue->Dequeue();
        //         Address next_dest = m_queueDests.front();
        //         m_queueDests.pop();
        //         m_snifferTrace(packet);
        //         m_promiscSnifferTrace(packet);
        //         bool ret = TransmitStart(packet, next_dest);
        //         return ret;
        //     }

        //     return true;
        // }
        // return false;
        if (m_queue->Enqueue(packet))
        {
            m_queueDests.push(dest);
            //
            // If the channel is ready for transition we send the packet right now
            //
            if (m_txMachineState == READY)
            {
                packet = m_queue->Dequeue();
                Address next_dest = m_queueDests.front();
                m_queueDests.pop();
                m_snifferTrace(packet);
                m_promiscSnifferTrace(packet);
                bool ret = TransmitStart(packet, next_dest);
                return ret;
            }
            return true;
        }

        // Enqueue may fail (overflow)

        m_macTxDropTrace(packet);
        return false;
    }

    // Enqueue may fail (overflow)：drop the packet，顺便把一个发了
}

bool
GSLNetDevice::SendFrom(Ptr<Packet> packet,
                       const Address& source,
                       const Address& dest,
                       uint16_t protocolNumber)
{
    NS_LOG_FUNCTION(this << packet << source << dest << protocolNumber);
    return false;
}

Ptr<Node>
GSLNetDevice::GetNode(void) const
{
    return m_node;
}

void
GSLNetDevice::SetNode(Ptr<Node> node)
{
    NS_LOG_FUNCTION(this);
    m_node = node;
}

bool
GSLNetDevice::NeedsArp(void) const
{
    NS_LOG_FUNCTION(this);
    return true;
}

void
GSLNetDevice::SetReceiveCallback(NetDevice::ReceiveCallback cb)
{
    m_rxCallback = cb;
}

void
GSLNetDevice::SetPromiscReceiveCallback(NetDevice::PromiscReceiveCallback cb)
{
    m_promiscCallback = cb;
}

bool
GSLNetDevice::SupportsSendFrom(void) const
{
    NS_LOG_FUNCTION(this);
    return false;
}

void
GSLNetDevice::DoMpiReceive(Ptr<Packet> p)
{
    NS_LOG_FUNCTION(this << p);
    Receive(p);
}

bool
GSLNetDevice::SetMtu(uint16_t mtu)
{
    NS_LOG_FUNCTION(this << mtu);
    m_mtu = mtu;
    return true;
}

uint16_t
GSLNetDevice::GetMtu(void) const
{
    NS_LOG_FUNCTION(this);
    return m_mtu;
}

uint16_t
GSLNetDevice::PppToEther(uint16_t proto)
{
    NS_LOG_FUNCTION_NOARGS();
    switch (proto)
    {
    case 0x0021:
        return 0x0800; // IPv4
    case 0x0057:
        return 0x86DD; // IPv6
    default:
        NS_ASSERT_MSG(false, "PPP Protocol number not defined!");
    }
    return 0;
}

uint16_t
GSLNetDevice::EtherToPpp(uint16_t proto)
{
    NS_LOG_FUNCTION_NOARGS();
    switch (proto)
    {
    case 0x0800:
        return 0x0021; // IPv4
    case 0x86DD:
        return 0x0057; // IPv6
    default:
        NS_ASSERT_MSG(false, "PPP Protocol number not defined!");
    }
    return 0;
}

bool
GSLNetDevice::IsSatellite()
{
    return this->is_satellite;
}

void
GSLNetDevice::Set_satellite(bool a)
{
    this->is_satellite = a;
}

DataRate
GSLNetDevice::GetDataRate() const
{
    return m_bps;
}

void
GSLNetDevice::SetDownlinkQueue(Ptr<DownlinkQueue<Packet>> queue)
{
    m_downlinkQueue = queue;
}
} // namespace ns3
