/*
* Copyright (c) 2007,2008,2009 INRIA, UDCAST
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
* Author: Amine Ismail <amine.ismail@sophia.inria.fr>
*                      <amine.ismail@udcast.com>
*/
#include "my-udp-client.h"

#include "ns3/seq-ts-header.h"

#include "ns3/inet-socket-address.h"
#include "ns3/inet6-socket-address.h"
#include "ns3/ipv4-address.h"
#include "ns3/ipv6-address.h"
#include "ns3/log.h"
#include "ns3/mpi-interface.h"
#include "ns3/nstime.h"
#include "ns3/packet.h"
#include "ns3/random-variable-stream.h"
#include "ns3/simulator.h"
#include "ns3/socket-factory.h"
#include "ns3/socket.h"
#include "ns3/uinteger.h"
#include "ns3/timeslottable.h"
#include "ns3/flowid-header.h"
#include "ns3/flow-id-tag.h"
#include "ns3/boolean.h"
#include "ns3/double.h"

#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <fstream>
#include <filesystem>
#include <string>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("MyUdpClient");

NS_OBJECT_ENSURE_REGISTERED(MyUdpClient);

namespace {
std::string AppendRankSuffixIfNeeded(const std::string& path)
{
   if (!MpiInterface::IsEnabled())
   {
      return path;
   }
   uint32_t systemId = MpiInterface::GetSystemId();
   std::string suffix = "_rank" + std::to_string(systemId);
   std::size_t dot = path.rfind('.');
   std::size_t slash = path.find_last_of("/\\");
   if (dot != std::string::npos && (slash == std::string::npos || dot > slash))
   {
      return path.substr(0, dot) + suffix + path.substr(dot);
   }
   return path + suffix;
}
} // namespace

TypeId
MyUdpClient::GetTypeId()
{
   static TypeId tid =
       TypeId("ns3::MyUdpClient")
           .SetParent<Application>()
           .SetGroupName("Applications")
           .AddConstructor<MyUdpClient>()
           .AddAttribute(
               "MaxPackets",
               "The maximum number of packets the application will send (zero means infinite)",
               UintegerValue(100),
               MakeUintegerAccessor(&MyUdpClient::m_count),
               MakeUintegerChecker<uint32_t>())
           .AddAttribute("Interval",
                         "The time to wait between packets",
                         TimeValue(Seconds(1.0)),
                         MakeTimeAccessor(&MyUdpClient::m_interval),
                         MakeTimeChecker())
           .AddAttribute("EnableSendJitter",
                         "Enable optional per-packet proportional send interval jitter.",
                         BooleanValue(false),
                         MakeBooleanAccessor(&MyUdpClient::m_enableSendJitter),
                         MakeBooleanChecker())
           .AddAttribute("SendJitterFraction",
                         "Fractional jitter range for the send interval, e.g., 0.05 means +/-5%.",
                         DoubleValue(0.0),
                         MakeDoubleAccessor(&MyUdpClient::m_sendJitterFraction),
                         MakeDoubleChecker<double>(0.0))
           .AddAttribute("RemoteAddress",
                         "The destination Address of the outbound packets",
                         AddressValue(),
                         MakeAddressAccessor(&MyUdpClient::m_peerAddress),
                         MakeAddressChecker())
           .AddAttribute("RemotePort",
                         "The destination port of the outbound packets",
                         UintegerValue(100),
                         MakeUintegerAccessor(&MyUdpClient::m_peerPort),
                         MakeUintegerChecker<uint16_t>())
           .AddAttribute("PacketSize",
                         "Size of packets generated. The minimum packet size is 12 bytes which is "
                         "the size of the header carrying the sequence number and the time stamp.",
                         UintegerValue(1024),
                         MakeUintegerAccessor(&MyUdpClient::m_size),
                         MakeUintegerChecker<uint32_t>(12, 65507))
           .AddTraceSource("Tx",
                           "A new packet is created and sent",
                           MakeTraceSourceAccessor(&MyUdpClient::m_txTrace),
                           "ns3::Packet::TracedCallback")
           .AddTraceSource("TxWithAddresses",
                           "A new packet is created and sent",
                           MakeTraceSourceAccessor(&MyUdpClient::m_txTraceWithAddresses),
                           "ns3::Packet::TwoAddressTracedCallback");
   return tid;
}

MyUdpClient::MyUdpClient()
{
   NS_LOG_FUNCTION(this);
   m_sent = 0;
   m_totalTx = 0;
   m_socket = nullptr;
   m_sendEvent = EventId();
   m_data = nullptr;
   m_dataSize = 0;
   m_enableSendJitter = false;
   m_sendJitterFraction = 0.0;
   m_sendJitterRv = nullptr;
}

MyUdpClient::~MyUdpClient()
{
   NS_LOG_FUNCTION(this);
}

void
MyUdpClient::SetRemote(Address ip, uint16_t port)
{
   NS_LOG_FUNCTION(this << ip << port);
   m_peerAddress = ip;
   m_peerPort = port;
}

void
MyUdpClient::SetRemote(Address addr)
{
   NS_LOG_FUNCTION(this << addr);
   m_peerAddress = addr;
}

void
MyUdpClient::DoDispose()
{
   NS_LOG_FUNCTION(this);
   Application::DoDispose();
}

void
MyUdpClient::SetFill(std::string fill)
{
   uint32_t dataSize = fill.size();

   if (dataSize != m_dataSize)
   {
       delete[] m_data;
       m_data = new uint8_t[dataSize];
       m_dataSize = dataSize;
   }

   memcpy(m_data, fill.c_str(), dataSize);

   //
   // Overwrite packet size attribute.
   //
   m_size = dataSize;
}

void
MyUdpClient::StartApplication()
{
   NS_LOG_FUNCTION(this);

   if (!m_socket)
   {
       TypeId tid = TypeId::LookupByName("ns3::UdpSocketFactory");
       m_socket = Socket::CreateSocket(GetNode(), tid);
       if (Ipv4Address::IsMatchingType(m_peerAddress))
       {
           if (m_socket->Bind() == -1)
           {
               NS_FATAL_ERROR("Failed to bind socket");
           }
           m_socket->Connect(
               InetSocketAddress(Ipv4Address::ConvertFrom(m_peerAddress), m_peerPort));
       }
       else if (Ipv6Address::IsMatchingType(m_peerAddress))
       {
           if (m_socket->Bind6() == -1)
           {
               NS_FATAL_ERROR("Failed to bind socket");
           }
           m_socket->Connect(
               Inet6SocketAddress(Ipv6Address::ConvertFrom(m_peerAddress), m_peerPort));
       }
       else if (InetSocketAddress::IsMatchingType(m_peerAddress))
       {
           if (m_socket->Bind() == -1)
           {
               NS_FATAL_ERROR("Failed to bind socket");
           }
           m_socket->Connect(m_peerAddress);
       }
       else if (Inet6SocketAddress::IsMatchingType(m_peerAddress))
       {
           if (m_socket->Bind6() == -1)
           {
               NS_FATAL_ERROR("Failed to bind socket");
           }
           m_socket->Connect(m_peerAddress);
       }
       else
       {
           NS_ASSERT_MSG(false, "Incompatible address type: " << m_peerAddress);
       }
   }

#ifdef NS3_LOG_ENABLE
   std::stringstream peerAddressStringStream;
   if (Ipv4Address::IsMatchingType(m_peerAddress))
   {
       peerAddressStringStream << Ipv4Address::ConvertFrom(m_peerAddress);
   }
   else if (Ipv6Address::IsMatchingType(m_peerAddress))
   {
       peerAddressStringStream << Ipv6Address::ConvertFrom(m_peerAddress);
   }
   else if (InetSocketAddress::IsMatchingType(m_peerAddress))
   {
       peerAddressStringStream << InetSocketAddress::ConvertFrom(m_peerAddress).GetIpv4();
   }
   else if (Inet6SocketAddress::IsMatchingType(m_peerAddress))
   {
       peerAddressStringStream << Inet6SocketAddress::ConvertFrom(m_peerAddress).GetIpv6();
   }
   m_peerAddressString = peerAddressStringStream.str();
#endif // NS3_LOG_ENABLE

   m_socket->SetRecvCallback(MakeNullCallback<void, Ptr<Socket>>());
   m_socket->SetAllowBroadcast(true);
   m_sendEvent = Simulator::Schedule(Seconds(0.0), &MyUdpClient::Send, this);
}

void
MyUdpClient::StopApplication()
{
   NS_LOG_FUNCTION(this);
   Simulator::Cancel(m_sendEvent);
}

void
MyUdpClient::Send()
{
   NS_LOG_FUNCTION(this);
   NS_ASSERT(m_sendEvent.IsExpired());

   Address from;
   Address to;
   m_socket->GetSockName(from);//获取本地地址
   m_socket->GetPeerName(to);//获取远程地址
   SeqTsHeader seqTs;
   seqTs.SetSeq(m_sent);
   auto m_node = this->GetNode();
//   Ptr<TimeSlotTable> timeSlotTable = m_node->GetObject<TimeSlotTable>();
//   NS_ASSERT(timeSlotTable != nullptr);
//   if(timeSlotTable->IsInTimeslot())
//   {
    if(m_dropbusiness_map->find(m_flowId) != m_dropbusiness_map->end() && m_dropbusiness_map->at(m_flowId) == 0)
    {
       Ptr<Packet> p;
       if (m_dataSize)
       {
           p = Create<Packet>(m_data, m_dataSize);
           m_size = m_dataSize + seqTs.GetSerializedSize();
           //        uint8_t buffer[1024];
           //        p->CopyData(buffer, 1024);
           //        std::cout << "Size of packet: " << p->GetSize() << std::endl;
           //        for (uint32_t i = 0; i < p->GetSize(); i++)
           //        {
           //            std::cout << buffer[i];
           //        }
           //        std::cout << std::endl;
       }
       else
       {
           NS_ABORT_IF(m_size < seqTs.GetSerializedSize());//指定总大小m_size
           p = Create<Packet>(m_size - seqTs.GetSerializedSize());
       }
       // Trace before adding header, for consistency with PacketSink
       m_txTrace(p);
       m_txTraceWithAddresses(p, from, to);

       p->AddHeader(seqTs);

       p->FlowID = m_flowId;
       FlowIdTag flowIdTag;
       flowIdTag.SetFlowId(m_flowId);
       p->AddPacketTag(flowIdTag);
    //    std::cout << "=== MyUdpClient Send Debug ===" << std::endl;
    //    std::cout << "packet->FlowID: " << p->FlowID << std::endl;
    //    std::cout << "m_flowId: " << m_flowId << std::endl;
    //    std::cout << "flowIdHeader.GetFlowId(): " << flowIdHeader.GetFlowId() << std::endl;
    //    std::cout << "packet size: " << p->GetSize() << std::endl;
    //    NS_LOG_INFO("Sending packet with FlowId: " << m_flowId); // 打印 flowId

       if ((m_socket->Send(p)) >= 0)
       {
           ++m_sent;
           m_totalTx += p->GetSize();

           // 写入发送日志到文件
           static int packetCount = 0;
           static std::ofstream outputFile;
           static bool outputFileOpened = false;
           
           packetCount++;  // 数据包计数器
           
           // 每第1、2、3...个数据包都写入文件（与server保持一致）
           if (packetCount % 1 == 0) {
               // 第一次打开文件
               if (!outputFileOpened) {
                   std::filesystem::create_directories("Statistics_874/output");
                   std::string algoForOutput = (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
                   std::string outputFilePath = AppendRankSuffixIfNeeded(
                       "Statistics_874/output/数据包发送日志_" + algoForOutput + "_" +
                       std::to_string(numBusinesses) + ".txt");
                   outputFile.open(outputFilePath, std::ios::trunc);
                   outputFileOpened = true;
               }
               
               // 写入日志
               if (outputFile.is_open()) {
                   outputFile << "TraceDelay: TX " << p->GetSize() << " bytes to ";
                   
                   if (Ipv4Address::IsMatchingType(m_peerAddress))
                   {
                       outputFile << Ipv4Address::ConvertFrom(m_peerAddress);
                   }
                   else if (Ipv6Address::IsMatchingType(m_peerAddress))
                   {
                       outputFile << Ipv6Address::ConvertFrom(m_peerAddress);
                   }
                   else if (InetSocketAddress::IsMatchingType(m_peerAddress))
                   {
                       outputFile << InetSocketAddress::ConvertFrom(m_peerAddress).GetIpv4();
                   }
                   else if (Inet6SocketAddress::IsMatchingType(m_peerAddress))
                   {
                       outputFile << Inet6SocketAddress::ConvertFrom(m_peerAddress).GetIpv6();
                   }
                   
                   outputFile << " Sequence Number: " << seqTs.GetSeq()
                             << " Flow ID: " << m_flowId
                             << " Uid: " << p->GetUid() << " TXtime: "
                             << seqTs.GetTs() << '\n';
               }
           }

#ifdef NS3_LOG_ENABLE
           NS_LOG_INFO("TraceDelay TX " << m_size << " bytes to " << m_peerAddressString
                                        << " Uid: " << p->GetUid()
                                        << " Time: " << (Simulator::Now()).GetNanoSeconds());
#endif // NS3_LOG_ENABLE
       }
#ifdef NS3_LOG_ENABLE
       else
       {
           NS_LOG_INFO("Error while sending " << m_size << " bytes to " << m_peerAddressString);
       }
#endif // NS3_LOG_ENABLE

    }
//   }
   ScheduleNextTx();
}

void
MyUdpClient::ScheduleNextTx()
{
   if (m_sent >= m_count && m_count != 0)
   {
       return;
   }

   Time interval = m_interval;
   if (m_enableSendJitter && m_sendJitterFraction > 0.0)
   {
       if (!m_sendJitterRv)
       {
           m_sendJitterRv = CreateObject<UniformRandomVariable>();
       }
       const double jitter = m_sendJitterRv->GetValue(-m_sendJitterFraction, m_sendJitterFraction);
       interval = Seconds(std::max(1e-9, m_interval.GetSeconds() * (1.0 + jitter)));
   }

   m_sendEvent = Simulator::Schedule(interval, &MyUdpClient::Send, this);
}

} // Namespace ns3
