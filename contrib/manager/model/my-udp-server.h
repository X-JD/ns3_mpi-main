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
*
*/

#ifndef MY_UDP_SERVER_H
#define MY_UDP_SERVER_H

#include "ns3/packet-loss-counter.h"

#include "ns3/address.h"
#include "ns3/application.h"
#include "ns3/event-id.h"
#include "ns3/ptr.h"
#include "ns3/traced-callback.h"
#include <map>
#include <memory>
#include <fstream>
#include <vector>
#include <limits>
extern std::string algo_type;
extern uint32_t numBusinesses;
extern int orbitNum;
extern int orbitSat;

namespace ns3
{
/**
* \ingroup applications
* \defgroup udpclientserver UdpClientServer
*/

/**
* \ingroup udpclientserver
*
* \brief A UDP server, receives UDP packets from a remote host.
*
* UDP packets carry a 32bits sequence number followed by a 64bits time
* stamp in their payloads. The application uses the sequence number
* to determine if a packet is lost, and the time stamp to compute the delay.
*/
class MyUdpServer : public Application
{
 public:
   /**
    * \brief Get the type ID.
    * \return the object TypeId
    */
   static TypeId GetTypeId();
   MyUdpServer();
   ~MyUdpServer() override;
   /**
    * \brief Returns the number of lost packets
    * \return the number of lost packets
    */
   uint32_t GetLost() const;

   /**
    * \brief Returns the number of received packets
    * \return the number of received packets
    */
   uint64_t GetReceived() const;

   /**
    * \brief Returns the total received bytes
    * \return the total received bytes
    */
   uint64_t GetReceivedBytes() const;

   /**
    * \brief Returns the number of delay samples.
    */
   uint64_t GetDelaySampleCount() const;

   /**
    * \brief Returns the sum of packet delays in milliseconds.
    */
   double GetDelaySumMs() const;

   /**
    * \brief Returns the average packet delay in milliseconds.
    */
   double GetAverageDelayMs() const;

   /**
    * \brief Returns the minimum packet delay in milliseconds.
    */
   double GetMinDelayMs() const;

   /**
    * \brief Returns the maximum packet delay in milliseconds.
    */
   double GetMaxDelayMs() const;

   /**
    * \brief Returns the P95 packet delay in milliseconds.
    */
   double GetP95DelayMs() const;

   /**
    * \brief Returns the number of jitter samples.
    */
   uint64_t GetJitterSampleCount() const;

   /**
    * \brief Returns the sum of absolute inter-packet delay variation in milliseconds.
    */
   double GetJitterSumMs() const;

   /**
    * \brief Returns average absolute inter-packet delay variation in milliseconds.
    */
   double GetJitterMs() const;

   /**
    * \brief Returns all packet delay samples in milliseconds.
    */
   std::vector<double> GetDelaySamplesMs() const;

   /**
    * \brief Returns the number of delay samples for a specific flow ID.
    */
   uint64_t GetDelaySampleCountByFlowId(uint32_t flowId) const;

   /**
    * \brief Returns average delay for a specific flow ID in milliseconds.
    */
   double GetAverageDelayMsByFlowId(uint32_t flowId) const;

   /**
    * \brief Returns minimum delay for a specific flow ID in milliseconds.
    */
   double GetMinDelayMsByFlowId(uint32_t flowId) const;

   /**
    * \brief Returns maximum delay for a specific flow ID in milliseconds.
    */
   double GetMaxDelayMsByFlowId(uint32_t flowId) const;

   /**
    * \brief Returns P95 delay for a specific flow ID in milliseconds.
    */
   double GetP95DelayMsByFlowId(uint32_t flowId) const;

   /**
    * \brief Returns the number of jitter samples for a specific flow ID.
    */
   uint64_t GetJitterSampleCountByFlowId(uint32_t flowId) const;

   /**
    * \brief Returns jitter sum for a specific flow ID in milliseconds.
    */
   double GetJitterSumMsByFlowId(uint32_t flowId) const;

   /**
    * \brief Returns average jitter for a specific flow ID in milliseconds.
    */
   double GetJitterMsByFlowId(uint32_t flowId) const;

   /**
    * \brief Returns delay samples for a specific flow ID in milliseconds.
    */
   std::vector<double> GetDelaySamplesMsByFlowId(uint32_t flowId) const;

   /**
    * \brief Returns the number of received packets for a specific flow ID
    * \param flowId the flow ID to query
    * \return the number of received packets for the specified flow ID
    */
   uint64_t GetReceivedByFlowId(uint32_t flowId) const;

   /**
    * \brief Returns the number of received bytes for a specific flow ID
    * \param flowId the flow ID to query
    * \return the number of received bytes for the specified flow ID
    */
   uint64_t GetReceivedBytesByFlowId(uint32_t flowId) const;

   /**
    * \brief Returns the number of lost packets for a specific flow ID
    * \param flowId the flow ID to query
    * \return the number of lost packets for the specified flow ID
    */
   uint32_t GetLostByFlowId(uint32_t flowId) const;

   /**
    * \brief Returns all flow IDs that have received packets
    * \return a vector of flow IDs
    */
   std::vector<uint32_t> GetFlowIds() const;

   /**
    * \brief Returns the size of the window used for checking loss.
    * \return the size of the window used for checking loss.
    */
   uint16_t GetPacketWindowSize() const;

   /**
    * \brief Returns the port on which the server is listening
    * \return the port number
    */
   uint16_t GetPort() const { return m_port; }

   /**
    * \brief Set the size of the window used for checking loss. This value should
    *  be a multiple of 8
    * \param size the size of the window used for checking loss. This value should
    *  be a multiple of 8
    */
   void SetPacketWindowSize(uint16_t size);
   void SetOutput(bool output){ isoutput = output;}
   void SetOutputFile(std::string file){ outfile = file;}



 protected:
   void DoDispose() override;

 private:
   void StartApplication() override;
   void StopApplication() override;

   /**
    * \brief Handle a packet reception.
    *
    * This function is called by lower layers.
    *
    * \param socket the socket the packet was received to.
    */
   void HandleRead(Ptr<Socket> socket);

   uint16_t m_port;                 //!< Port on which we listen for incoming packets.
   Ptr<Socket> m_socket;            //!< IPv4 Socket
   Ptr<Socket> m_socket6;           //!< IPv6 Socket
   uint64_t m_received;             //!< Number of received packets
   uint64_t m_receivedBytes;        //!< Number of received bytes
   uint64_t m_delaySampleCount;     //!< Number of packet delay samples
   double m_delaySumMs;             //!< Sum of packet delays in milliseconds
   double m_delayMinMs;             //!< Minimum packet delay in milliseconds
   double m_delayMaxMs;             //!< Maximum packet delay in milliseconds
   std::vector<double> m_delaySamplesMs; //!< Packet delay samples in milliseconds
   uint64_t m_jitterSampleCount;    //!< Number of jitter samples
   double m_jitterSumMs;            //!< Sum of absolute inter-packet delay variation in milliseconds
   bool m_hasPreviousDelaySample;   //!< Whether a previous delay sample exists
   double m_previousDelayMs;        //!< Previous delay sample for jitter calculation
   PacketLossCounter m_lossCounter; //!< Lost packet counter
   // 将文件名中的LBBD替换为FlowTrace，并改存到 data-业务数 目录
   std::string outfile = "Statistics_874/data-" + std::to_string(numBusinesses) + "/Server_Trace_" + std::to_string(orbitNum) + "_" + std::to_string(orbitSat) + "_" + (algo_type == "LBBD" ? std::string("FlowTrace") : algo_type) + "_" + std::to_string(numBusinesses) + ".txt";
   bool isoutput = true;

   // 按 flowID 统计收包情况
   std::map<uint32_t, uint64_t> m_receivedByFlowId;  //!< Number of received packets by flow ID
   std::map<uint32_t, uint64_t> m_receivedBytesByFlowId; //!< Number of received bytes by flow ID
   std::map<uint32_t, uint64_t> m_delaySampleCountByFlowId; //!< Delay samples by flow ID
   std::map<uint32_t, double> m_delaySumMsByFlowId; //!< Delay sum by flow ID in milliseconds
   std::map<uint32_t, double> m_delayMinMsByFlowId; //!< Minimum delay by flow ID in milliseconds
   std::map<uint32_t, double> m_delayMaxMsByFlowId; //!< Maximum delay by flow ID in milliseconds
   std::map<uint32_t, std::vector<double>> m_delaySamplesMsByFlowId; //!< Delay samples by flow ID
   std::map<uint32_t, uint64_t> m_jitterSampleCountByFlowId; //!< Jitter samples by flow ID
   std::map<uint32_t, double> m_jitterSumMsByFlowId; //!< Jitter sum by flow ID in milliseconds
   std::map<uint32_t, double> m_previousDelayMsByFlowId; //!< Previous delay by flow ID for jitter
   std::map<uint32_t, std::unique_ptr<PacketLossCounter>> m_lossCounterByFlowId;  //!< Lost packet counter by flow ID

   // 文件写入相关成员变量
   int m_packetCount;           //!< 数据包计数器
   std::ofstream m_outputFile;  //!< 输出文件流
   bool m_fileOpened;           //!< 文件打开状态

   /// Callbacks for tracing the packet Rx events
   TracedCallback<Ptr<const Packet>> m_rxTrace;

   /// Callbacks for tracing the packet Rx events, includes source and destination addresses
   TracedCallback<Ptr<const Packet>, const Address&, const Address&> m_rxTraceWithAddresses;
};

} // namespace ns3

#endif /* MY_UDP_SERVER_H */
