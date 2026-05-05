/*
*  Copyright (c) 2007,2008,2009 INRIA, UDCAST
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

#include "my-udp-server.h"

#include "ns3/packet-loss-counter.h"
#include "ns3/seq-ts-header.h"

#include "ns3/inet-socket-address.h"
#include "ns3/inet6-socket-address.h"
#include "ns3/ipv4-address.h"
#include "ns3/log.h"
#include "ns3/mpi-interface.h"
#include "ns3/nstime.h"
#include "ns3/packet.h"
#include "ns3/simulator.h"
#include "ns3/socket-factory.h"
#include "ns3/socket.h"
#include "ns3/uinteger.h"
#include "ns3/flowid-header.h"
#include "ns3/flow-id-tag.h"
#include"fstream"
#include <vector>
#include <filesystem>
#include <string>
#include <limits>
#include <cmath>
#include <algorithm>


namespace ns3
{

NS_LOG_COMPONENT_DEFINE("MyUdpServer");

NS_OBJECT_ENSURE_REGISTERED(MyUdpServer);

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
MyUdpServer::GetTypeId()
{
   static TypeId tid =
       TypeId("ns3::MyUdpServer")
           .SetParent<Application>()
           .SetGroupName("Applications")
           .AddConstructor<MyUdpServer>()
           .AddAttribute("Port",
                         "Port on which we listen for incoming packets.",
                         UintegerValue(100),
                         MakeUintegerAccessor(&MyUdpServer::m_port),
                         MakeUintegerChecker<uint16_t>())
           .AddAttribute("PacketWindowSize",
                         "The size of the window used to compute the packet loss. This value "
                         "should be a multiple of 8.",
                         UintegerValue(32),
                         MakeUintegerAccessor(&MyUdpServer::GetPacketWindowSize,
                                              &MyUdpServer::SetPacketWindowSize),
                         MakeUintegerChecker<uint16_t>(8, 256))
           .AddTraceSource("Rx",
                           "A packet has been received",
                           MakeTraceSourceAccessor(&MyUdpServer::m_rxTrace),
                           "ns3::Packet::TracedCallback")
           .AddTraceSource("RxWithAddresses",
                           "A packet has been received",
                           MakeTraceSourceAccessor(&MyUdpServer::m_rxTraceWithAddresses),
                           "ns3::Packet::TwoAddressTracedCallback");
   return tid;
}

MyUdpServer::MyUdpServer()
   : m_lossCounter(0)
{
   NS_LOG_FUNCTION(this);
   m_received = 0;
   m_receivedBytes = 0;
   m_delaySampleCount = 0;
   m_delaySumMs = 0.0;
   m_delayMinMs = std::numeric_limits<double>::max();
   m_delayMaxMs = 0.0;
   m_jitterSampleCount = 0;
   m_jitterSumMs = 0.0;
   m_hasPreviousDelaySample = false;
   m_previousDelayMs = 0.0;
}

MyUdpServer::~MyUdpServer()
{
   NS_LOG_FUNCTION(this);
}

uint16_t
MyUdpServer::GetPacketWindowSize() const
{
   NS_LOG_FUNCTION(this);
   return m_lossCounter.GetBitMapSize();
}

void
MyUdpServer::SetPacketWindowSize(uint16_t size)
{
   NS_LOG_FUNCTION(this << size);
   m_lossCounter.SetBitMapSize(size);
   for (auto& pair : m_lossCounterByFlowId)
   {
       pair.second->SetBitMapSize(size);
   }
}

uint32_t
MyUdpServer::GetLost() const
{
   NS_LOG_FUNCTION(this);
   return m_lossCounter.GetLost();
}

uint64_t
MyUdpServer::GetReceived() const
{ 
   NS_LOG_FUNCTION(this);
   return m_received;
}

uint64_t
MyUdpServer::GetReceivedBytes() const
{
   NS_LOG_FUNCTION(this);
   return m_receivedBytes;
}

uint64_t
MyUdpServer::GetDelaySampleCount() const
{
   return m_delaySampleCount;
}

double
MyUdpServer::GetDelaySumMs() const
{
   return m_delaySumMs;
}

double
MyUdpServer::GetAverageDelayMs() const
{
   return m_delaySampleCount == 0 ? 0.0 : m_delaySumMs / static_cast<double>(m_delaySampleCount);
}

double
MyUdpServer::GetMinDelayMs() const
{
   return m_delaySampleCount == 0 ? 0.0 : m_delayMinMs;
}

double
MyUdpServer::GetMaxDelayMs() const
{
   return m_delaySampleCount == 0 ? 0.0 : m_delayMaxMs;
}

double
MyUdpServer::GetP95DelayMs() const
{
   if (m_delaySamplesMs.empty())
   {
      return 0.0;
   }
   std::vector<double> samples = m_delaySamplesMs;
   std::sort(samples.begin(), samples.end());
   const std::size_t index = static_cast<std::size_t>(
      std::ceil(0.95 * static_cast<double>(samples.size()))) - 1;
   return samples[std::min(index, samples.size() - 1)];
}

uint64_t
MyUdpServer::GetJitterSampleCount() const
{
   return m_jitterSampleCount;
}

double
MyUdpServer::GetJitterSumMs() const
{
   return m_jitterSumMs;
}

double
MyUdpServer::GetJitterMs() const
{
   return m_jitterSampleCount == 0 ? 0.0 : m_jitterSumMs / static_cast<double>(m_jitterSampleCount);
}

std::vector<double>
MyUdpServer::GetDelaySamplesMs() const
{
   return m_delaySamplesMs;
}

uint64_t
MyUdpServer::GetDelaySampleCountByFlowId(uint32_t flowId) const
{
   auto it = m_delaySampleCountByFlowId.find(flowId);
   return it == m_delaySampleCountByFlowId.end() ? 0 : it->second;
}

double
MyUdpServer::GetAverageDelayMsByFlowId(uint32_t flowId) const
{
   auto countIt = m_delaySampleCountByFlowId.find(flowId);
   auto sumIt = m_delaySumMsByFlowId.find(flowId);
   if (countIt == m_delaySampleCountByFlowId.end() || sumIt == m_delaySumMsByFlowId.end() || countIt->second == 0)
   {
      return 0.0;
   }
   return sumIt->second / static_cast<double>(countIt->second);
}

double
MyUdpServer::GetMinDelayMsByFlowId(uint32_t flowId) const
{
   auto it = m_delayMinMsByFlowId.find(flowId);
   return it == m_delayMinMsByFlowId.end() ? 0.0 : it->second;
}

double
MyUdpServer::GetMaxDelayMsByFlowId(uint32_t flowId) const
{
   auto it = m_delayMaxMsByFlowId.find(flowId);
   return it == m_delayMaxMsByFlowId.end() ? 0.0 : it->second;
}

double
MyUdpServer::GetP95DelayMsByFlowId(uint32_t flowId) const
{
   auto it = m_delaySamplesMsByFlowId.find(flowId);
   if (it == m_delaySamplesMsByFlowId.end() || it->second.empty())
   {
      return 0.0;
   }
   std::vector<double> samples = it->second;
   std::sort(samples.begin(), samples.end());
   const std::size_t index = static_cast<std::size_t>(
      std::ceil(0.95 * static_cast<double>(samples.size()))) - 1;
   return samples[std::min(index, samples.size() - 1)];
}

uint64_t
MyUdpServer::GetJitterSampleCountByFlowId(uint32_t flowId) const
{
   auto it = m_jitterSampleCountByFlowId.find(flowId);
   return it == m_jitterSampleCountByFlowId.end() ? 0 : it->second;
}

double
MyUdpServer::GetJitterSumMsByFlowId(uint32_t flowId) const
{
   auto it = m_jitterSumMsByFlowId.find(flowId);
   return it == m_jitterSumMsByFlowId.end() ? 0.0 : it->second;
}

double
MyUdpServer::GetJitterMsByFlowId(uint32_t flowId) const
{
   const uint64_t samples = GetJitterSampleCountByFlowId(flowId);
   return samples == 0 ? 0.0 : GetJitterSumMsByFlowId(flowId) / static_cast<double>(samples);
}

std::vector<double>
MyUdpServer::GetDelaySamplesMsByFlowId(uint32_t flowId) const
{
   auto it = m_delaySamplesMsByFlowId.find(flowId);
   if (it == m_delaySamplesMsByFlowId.end())
   {
      return {};
   }
   return it->second;
}

uint64_t
MyUdpServer::GetReceivedByFlowId(uint32_t flowId) const
{
   NS_LOG_FUNCTION(this << flowId);
   auto it = m_receivedByFlowId.find(flowId);
   if (it != m_receivedByFlowId.end())
   {
       return it->second;
   }
   return 0;
}

uint64_t
MyUdpServer::GetReceivedBytesByFlowId(uint32_t flowId) const
{
   NS_LOG_FUNCTION(this << flowId);
   auto it = m_receivedBytesByFlowId.find(flowId);
   if (it != m_receivedBytesByFlowId.end())
   {
       return it->second;
   }
   return 0;
}

uint32_t
MyUdpServer::GetLostByFlowId(uint32_t flowId) const
{
   NS_LOG_FUNCTION(this << flowId);
   auto it = m_lossCounterByFlowId.find(flowId);
   if (it != m_lossCounterByFlowId.end())
   {
       return it->second->GetLost();
   }
   return 0;
}

std::vector<uint32_t>
MyUdpServer::GetFlowIds() const
{
   NS_LOG_FUNCTION(this);
   std::vector<uint32_t> flowIds;
   for (const auto& pair : m_receivedByFlowId)
   {
    //    if(std::find(flowIds.begin(), flowIds.end(), pair.first) == flowIds.end())
           flowIds.push_back(pair.first);
   }
   return flowIds;
}

void
MyUdpServer::DoDispose()//功能为释放资源，取消所有事件，设置节点为空
{
   NS_LOG_FUNCTION(this);
   Application::DoDispose();
}

void
MyUdpServer::StartApplication()
{
   NS_LOG_FUNCTION(this);

   if (!m_socket)
   {
       TypeId tid = TypeId::LookupByName("ns3::UdpSocketFactory");
       m_socket = Socket::CreateSocket(GetNode(), tid);
       InetSocketAddress local = InetSocketAddress(Ipv4Address::GetAny(), m_port);
       if (m_socket->Bind(local) == -1)
       {
           NS_FATAL_ERROR("Failed to bind socket");
       }
   }

   m_socket->SetRecvCallback(MakeCallback(&MyUdpServer::HandleRead, this));//设置接收回调函数

   if (!m_socket6)
   {
       TypeId tid = TypeId::LookupByName("ns3::UdpSocketFactory");
       m_socket6 = Socket::CreateSocket(GetNode(), tid);
       Inet6SocketAddress local = Inet6SocketAddress(Ipv6Address::GetAny(), m_port);
       if (m_socket6->Bind(local) == -1)
       {
           NS_FATAL_ERROR("Failed to bind socket");
       }
   }

   m_socket6->SetRecvCallback(MakeCallback(&MyUdpServer::HandleRead, this));
}

void
MyUdpServer::StopApplication()
{
   NS_LOG_FUNCTION(this);

   if (m_socket)
   {
       m_socket->SetRecvCallback(MakeNullCallback<void, Ptr<Socket>>());
   }
}

void
MyUdpServer::HandleRead(Ptr<Socket> socket)
{
   NS_LOG_FUNCTION(this << socket);
   Ptr<Packet> packet;
   Address from;
   Address localAddress;
   while ((packet = socket->RecvFrom(from)))
   {
       socket->GetSockName(localAddress);
       m_rxTrace(packet);
       m_rxTraceWithAddresses(packet, from, localAddress);
       if (packet->GetSize() > 0)
       {
           uint32_t receivedSize = packet->GetSize();
           SeqTsHeader seqTs;
           packet->RemoveHeader(seqTs);//删除SeqTsHeader头，得到当前数据包的序号
           uint32_t currentSequenceNumber = seqTs.GetSeq();//获取当前数据包的序号
           const double delayMs = (Simulator::Now() - seqTs.GetTs()).GetSeconds() * 1000.0;
           ++m_delaySampleCount;
           m_delaySumMs += delayMs;
           m_delayMinMs = std::min(m_delayMinMs, delayMs);
           m_delayMaxMs = std::max(m_delayMaxMs, delayMs);
           m_delaySamplesMs.push_back(delayMs);
           if (m_hasPreviousDelaySample)
           {
               m_jitterSumMs += std::abs(delayMs - m_previousDelayMs);
               ++m_jitterSampleCount;
           }
           m_previousDelayMs = delayMs;
           m_hasPreviousDelaySample = true;
           FlowIdTag flowIdTag;
           uint32_t flowId = 0;
           if (packet->PeekPacketTag(flowIdTag))
           {
               flowId = flowIdTag.GetFlowId();
           }
           auto& flowDelayCount = m_delaySampleCountByFlowId[flowId];
           auto& flowDelaySum = m_delaySumMsByFlowId[flowId];
           auto minIt = m_delayMinMsByFlowId.find(flowId);
           if (minIt == m_delayMinMsByFlowId.end())
           {
               m_delayMinMsByFlowId[flowId] = delayMs;
           }
           else
           {
               minIt->second = std::min(minIt->second, delayMs);
           }
           auto maxIt = m_delayMaxMsByFlowId.find(flowId);
           if (maxIt == m_delayMaxMsByFlowId.end())
           {
               m_delayMaxMsByFlowId[flowId] = delayMs;
           }
           else
           {
               maxIt->second = std::max(maxIt->second, delayMs);
           }
           ++flowDelayCount;
           flowDelaySum += delayMs;
           m_delaySamplesMsByFlowId[flowId].push_back(delayMs);
           auto previousDelayIt = m_previousDelayMsByFlowId.find(flowId);
           if (previousDelayIt != m_previousDelayMsByFlowId.end())
           {
               m_jitterSumMsByFlowId[flowId] += std::abs(delayMs - previousDelayIt->second);
               ++m_jitterSampleCountByFlowId[flowId];
           }
           m_previousDelayMsByFlowId[flowId] = delayMs;
           
           // 按 flowID 统计收包情况
           auto receivedIt = m_receivedByFlowId.find(flowId);
           if (receivedIt == m_receivedByFlowId.end()) // 如果flowId不存在，则初始化
           {
               m_receivedByFlowId.insert(std::make_pair(flowId, 1));
           }
           else // 如果flowId存在，则增加计数
           {
               receivedIt->second++;
           }

           auto receivedBytesIt = m_receivedBytesByFlowId.find(flowId);
           if (receivedBytesIt == m_receivedBytesByFlowId.end())
           {
               m_receivedBytesByFlowId.insert(std::make_pair(flowId, receivedSize));
           }
           else
           {
               receivedBytesIt->second += receivedSize;
           }
           
           // 为新的 flowID 初始化丢包计数器
           auto currentLossCounter = m_lossCounterByFlowId.find(flowId);
           if (currentLossCounter == m_lossCounterByFlowId.end()) // 如果flowId不存在，则初始化
           {
               // 初始化丢包计数器
               m_lossCounterByFlowId.insert(std::make_pair(flowId, std::make_unique<PacketLossCounter>(GetPacketWindowSize())));
               // 重新查找当前flowId的丢包计数器
               currentLossCounter = m_lossCounterByFlowId.find(flowId);
           }
           
           if (InetSocketAddress::IsMatchingType(from))
           {
               NS_LOG_INFO("TraceDelay1: RX " << receivedSize << " bytes from "
                                             << InetSocketAddress::ConvertFrom(from).GetIpv4()
                                             << " Sequence Number: " << currentSequenceNumber
                                             << " Flow ID: " << flowId
                                             << " Uid: " << packet->GetUid() << " TXtime: "
                                             << seqTs.GetTs() << " RXtime: " << Simulator::Now()
                                             << " Delay: " << Simulator::Now() - seqTs.GetTs());
               if (isoutput) {
                   // 每间隔10个数据包写一次文件
                   static int packetCount = 0;
                   static std::ofstream file, outputFile;
                   static bool fileOpened = false;
                   static bool outputFileOpened = false;
                   
                   packetCount++;  // 数据包计数器
                   
                  // 每第10、20、30...个数据包才写入文件
                  if (packetCount % 1 == 0) {
                      // 第一次打开文件
                      if (!fileOpened) {
                          std::string filePath = AppendRankSuffixIfNeeded(outfile);
                          file.open(filePath, std::ios::trunc);  // 每次运行重新写文件
                          fileOpened = true;
                      }
                      
                      // 同时打开output目录的文件
                      if (!outputFileOpened) {
                          std::filesystem::create_directories("Statistics_874/output");
                          std::string algoForOutput = (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
                          std::string outputFilePath = AppendRankSuffixIfNeeded(
                              "Statistics_874/output/数据包接收日志_" + algoForOutput + "_" +
                              std::to_string(numBusinesses) + ".txt");
                          outputFile.open(outputFilePath, std::ios::trunc);
                          outputFileOpened = true;
                      }
                       
                       if (file.is_open()) {
                           file << "TraceDelay: RX " << receivedSize << " bytes from "
                                << InetSocketAddress::ConvertFrom(from).GetIpv4()
                                << " Sequence Number: " << currentSequenceNumber
                                << " Flow ID: " << flowId
                                << " Uid: " << packet->GetUid() << " TXtime: "
                                << seqTs.GetTs() << " RXtime: " << Simulator::Now()
                                << " Delay: " << Simulator::Now() - seqTs.GetTs() << '\n';
                       }
                       
                       // 同时写入到output目录
                       if (outputFile.is_open()) {
                           outputFile << "TraceDelay: RX " << receivedSize << " bytes from "
                                     << InetSocketAddress::ConvertFrom(from).GetIpv4()
                                     << " Sequence Number: " << currentSequenceNumber
                                     << " Flow ID: " << flowId
                                     << " Uid: " << packet->GetUid() << " TXtime: "
                                     << seqTs.GetTs() << " RXtime: " << Simulator::Now()
                                     << " Delay: " << Simulator::Now() - seqTs.GetTs() << '\n';
                       }
                   }
                   // 中间的数据包（第1-9、11-19、21-29...）不写入文件
               }
           }
           else if (Inet6SocketAddress::IsMatchingType(from))
           {
               NS_LOG_INFO("TraceDelay2: RX " << receivedSize << " bytes from "
                                             << Inet6SocketAddress::ConvertFrom(from).GetIpv6()
                                             << " Sequence Number: " << currentSequenceNumber
                                             << " Flow ID: " << flowId
                                             << " Uid: " << packet->GetUid() << " TXtime: "
                                             << seqTs.GetTs() << " RXtime: " << Simulator::Now()
                                             << " Delay: " << Simulator::Now() - seqTs.GetTs());
               if(isoutput){
                   // 每间隔10个数据包写一次文件
                   static int packetCount = 0;
                   static std::ofstream file, outputFile;
                   static bool fileOpened = false;
                   static bool outputFileOpened = false;
                   
                   packetCount++;  // 数据包计数器
                   
                  // 每第10、20、30...个数据包才写入文件
                  if (packetCount % 10 == 0) {
                      // 第一次打开文件
                      if (!fileOpened) {
                          std::string filePath = AppendRankSuffixIfNeeded(outfile);
                          file.open(filePath, std::ios::trunc);  // 每次运行重新写文件
                          fileOpened = true;
                      }
                      
                      // 同时打开output目录的文件
                      if (!outputFileOpened) {
                          std::filesystem::create_directories("Statistics_874/output");
                          std::string algoForOutput = (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
                          std::string outputFilePath = AppendRankSuffixIfNeeded(
                              "Statistics_874/output/数据包接收日志_" + algoForOutput + "_" +
                              std::to_string(numBusinesses) + ".txt");
                          outputFile.open(outputFilePath, std::ios::trunc);
                          outputFileOpened = true;
                      }
                       
                       if (file.is_open()) {
                           file << "TraceDelay: RX " << receivedSize << " bytes from "
                                << Inet6SocketAddress::ConvertFrom(from).GetIpv6()
                                << " Sequence Number: " << currentSequenceNumber
                                << " Flow ID: " << flowId
                                << " Uid: " << packet->GetUid() << " TXtime: "
                                << seqTs.GetTs() << " RXtime: " << Simulator::Now()
                                << " Delay: " << Simulator::Now() - seqTs.GetTs() << '\n';
                       }
                       
                       // 同时写入到output目录
                       if (outputFile.is_open()) {
                           outputFile << "TraceDelay: RX " << receivedSize << " bytes from "
                                     << Inet6SocketAddress::ConvertFrom(from).GetIpv6()
                                     << " Sequence Number: " << currentSequenceNumber
                                     << " Flow ID: " << flowId
                                     << " Uid: " << packet->GetUid() << " TXtime: "
                                     << seqTs.GetTs() << " RXtime: " << Simulator::Now()
                                     << " Delay: " << Simulator::Now() - seqTs.GetTs() << '\n';
                       }
                   }
                   // 中间的数据包（第1-9、11-19、21-29...）不写入文件
               }
           }

           m_lossCounter.NotifyReceived(currentSequenceNumber);
           currentLossCounter->second->NotifyReceived(currentSequenceNumber);
           m_received++;
           m_receivedBytes += receivedSize;
       }
   }
}


} // Namespace ns3
