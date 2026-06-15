/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "rsvp-mr-udp-receiver.h"

#include "rsvp-flow-tag.h"
#include "ns3/flow-id-tag.h"
#include "ns3/seq-ts-header.h"
#include "ns3/simulator.h"

#include "ns3/inet-socket-address.h"
#include "ns3/log.h"
#include "ns3/packet.h"
#include "ns3/socket.h"
#include "ns3/uinteger.h"
#include "ns3/udp-socket-factory.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <sstream>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("RsvpMrUdpReceiver");

NS_OBJECT_ENSURE_REGISTERED(RsvpMrUdpReceiver);

namespace
{

bool
IsMgtDiagFlow(uint32_t flowId)
{
    return flowId == 300u || flowId == 30001u || flowId == 30002u || flowId == 30003u;
}

std::string
FormatAddressForMgtDiag(const Address& address)
{
    std::ostringstream oss;
    if (InetSocketAddress::IsMatchingType(address))
    {
        const auto inet = InetSocketAddress::ConvertFrom(address);
        oss << inet.GetIpv4() << ":" << inet.GetPort();
    }
    else
    {
        oss << address;
    }
    return oss.str();
}

} // namespace

TypeId
RsvpMrUdpReceiver::GetTypeId()
{
    static TypeId tid = TypeId("ns3::RsvpMrUdpReceiver")
                            .SetParent<Application>()
                            .SetGroupName("Rsvp")
                            .AddConstructor<RsvpMrUdpReceiver>()
                            .AddAttribute("ListenPort",
                                          "UDP listen port.",
                                          UintegerValue(11001),
                                          MakeUintegerAccessor(&RsvpMrUdpReceiver::m_listenPort),
                                          MakeUintegerChecker<uint16_t>())
                            .AddAttribute("WindowSize",
                                          "Duplicate suppression window size (sequence keys).",
                                          UintegerValue(4096),
                                          MakeUintegerAccessor(&RsvpMrUdpReceiver::m_windowSize),
                                          MakeUintegerChecker<uint32_t>(1))
                            .AddTraceSource("UniquePacketReceived",
                                            "Trace fired when a de-duplicated unique MR-RSVP payload is received.",
                                            MakeTraceSourceAccessor(
                                                &RsvpMrUdpReceiver::m_uniquePacketReceived),
                                            "ns3::RsvpMrUdpReceiver::UniquePacketReceivedCallback");
    return tid;
}

RsvpMrUdpReceiver::RsvpMrUdpReceiver()
    : m_socket(nullptr),
      m_listenPort(11001),
      m_windowSize(4096),
      m_totalRx(0),
      m_uniqueRx(0),
      m_duplicateRx(0),
      m_uniqueRxBytes(0),
      m_delaySampleCount(0),
      m_delaySumMs(0.0),
      m_delayMinMs(std::numeric_limits<double>::max()),
      m_delayMaxMs(0.0),
      m_jitterSampleCount(0),
      m_jitterSumMs(0.0),
      m_hasPreviousDelaySample(false),
      m_previousDelayMs(0.0)
{
}

RsvpMrUdpReceiver::~RsvpMrUdpReceiver() = default;

void
RsvpMrUdpReceiver::StartApplication()
{
    if (!m_socket)
    {
        m_socket = Socket::CreateSocket(GetNode(), UdpSocketFactory::GetTypeId());
    }

    NS_ABORT_MSG_IF(m_socket->Bind(InetSocketAddress(Ipv4Address::GetAny(), m_listenPort)) < 0,
                    "RsvpMrUdpReceiver bind failed");
    m_socket->SetRecvCallback(MakeCallback(&RsvpMrUdpReceiver::HandleRead, this));
}

void
RsvpMrUdpReceiver::StopApplication()
{
    if (m_socket)
    {
        m_socket->SetRecvCallback(MakeNullCallback<void, Ptr<Socket>>());
        m_socket->Close();
        m_socket = nullptr;
    }
}

void
RsvpMrUdpReceiver::DoDispose()
{
    StopApplication();
    m_pathRxCount.clear();
    m_recentKeys.clear();
    m_recentKeySet.clear();
    m_delaySamplesMs.clear();
    Application::DoDispose();
}

void
RsvpMrUdpReceiver::RecordUniqueDelaySample(double delayMs)
{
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
}

void
RsvpMrUdpReceiver::HandleRead(Ptr<Socket> socket)
{
    Address from;
    Ptr<Packet> packet;
    while ((packet = socket->RecvFrom(from)))
    {
        if (packet->GetSize() == 0)
        {
            continue;
        }

        ++m_totalRx;
        const uint64_t receivedSize = packet->GetSize();
        uint32_t sessionId = 0;
        uint32_t flowId = 9999999;
        uint64_t mrSequence = 0;

        FlowIdTag flowIdTag;
        const bool hasFlowIdTag = packet->PeekPacketTag(flowIdTag);
        if (hasFlowIdTag)
        {
            flowId = flowIdTag.GetFlowId();
        }
        else if (packet->FlowID != 0)
        {
            flowId = packet->FlowID;
        }

        RsvpFlowTag flowTag;
        const bool hasRsvpFlowTag = packet->PeekPacketTag(flowTag);
        if (hasRsvpFlowTag)
        {
            sessionId = flowTag.GetSessionId();
            mrSequence = flowTag.GetMrSequence();
        }
        const uint32_t mrGroupId = hasRsvpFlowTag ? flowTag.GetMrGroupId() : 0u;
        const uint32_t pathId = hasRsvpFlowTag ? flowTag.GetMrPathId() : 0u;

        static uint32_t mgtDiagRawCount = 0;
        const bool printRawDiag =
            mgtDiagRawCount < 20 &&
            (IsMgtDiagFlow(flowId) || sessionId == 100300u || m_listenPort == 11000u ||
             m_totalRx <= 20);
        if (printRawDiag)
        {
            ++mgtDiagRawCount;
            std::cout << "[MGT-DIAG][MR-RX-RAW] time=" << Simulator::Now().GetSeconds()
                      << " node=" << (GetNode() ? GetNode()->GetId() : UINT32_MAX)
                      << " listenPort=" << m_listenPort
                      << " from=" << FormatAddressForMgtDiag(from)
                      << " size=" << receivedSize
                      << " hasFlowIdTag=" << (hasFlowIdTag ? "true" : "false")
                      << " flowId=" << flowId
                      << " packetFlowId=" << packet->FlowID
                      << " hasRsvpFlowTag=" << (hasRsvpFlowTag ? "true" : "false")
                      << " sessionId=" << sessionId
                      << " mrGroupId=" << mrGroupId
                      << " pathId=" << pathId
                      << " mrSeq=" << mrSequence
                      << std::endl;
        }

        SeqTsHeader seqTs;
        bool hasSeqTsHeader = false;
        Time txTime = Seconds(0);
        Ptr<Packet> packetForDelay = packet->Copy();
        if (packetForDelay->GetSize() >= seqTs.GetSerializedSize())
        {
            packetForDelay->RemoveHeader(seqTs);
            txTime = seqTs.GetTs();
            hasSeqTsHeader = true;
        }

        if (!hasRsvpFlowTag || !flowTag.IsMrEnabled())
        {
            ++m_uniqueRx;
            m_uniqueRxBytes += receivedSize;
            if (hasSeqTsHeader)
            {
                const double delayMs = (Simulator::Now() - txTime).GetSeconds() * 1000.0;
                RecordUniqueDelaySample(delayMs);
            }
            m_uniquePacketReceived(packet->Copy(), from, sessionId, flowId, mrSequence);
            static uint32_t mgtDiagUniqueCount = 0;
            if (mgtDiagUniqueCount < 20 &&
                (IsMgtDiagFlow(flowId) || sessionId == 100300u || m_listenPort == 11000u))
            {
                ++mgtDiagUniqueCount;
                std::cout << "[MGT-DIAG][MR-RX-UNIQUE] time=" << Simulator::Now().GetSeconds()
                          << " node=" << (GetNode() ? GetNode()->GetId() : UINT32_MAX)
                          << " listenPort=" << m_listenPort
                          << " from=" << FormatAddressForMgtDiag(from)
                          << " size=" << receivedSize
                          << " flowId=" << flowId
                          << " sessionId=" << sessionId
                          << " mrGroupId=" << mrGroupId
                          << " pathId=" << pathId
                          << " mrSeq=" << mrSequence
                          << std::endl;
            }
            continue;
        }

        ++m_pathRxCount[pathId];

        const uint64_t key = (static_cast<uint64_t>(flowTag.GetMrGroupId()) << 32) |
                             static_cast<uint64_t>(flowTag.GetMrSequence());
        if (m_recentKeySet.find(key) == m_recentKeySet.end())
        {
            ++m_uniqueRx;
            m_uniqueRxBytes += receivedSize;
            if (hasSeqTsHeader)
            {
                const double delayMs = (Simulator::Now() - txTime).GetSeconds() * 1000.0;
                RecordUniqueDelaySample(delayMs);
            }
            m_uniquePacketReceived(packet->Copy(), from, sessionId, flowId, mrSequence);
            m_recentKeys.push_back(key);
            m_recentKeySet.insert(key);
            static uint32_t mgtDiagMrUniqueCount = 0;
            if (mgtDiagMrUniqueCount < 20 &&
                (IsMgtDiagFlow(flowId) || sessionId == 100300u || m_listenPort == 11000u))
            {
                ++mgtDiagMrUniqueCount;
                std::cout << "[MGT-DIAG][MR-RX-UNIQUE] time=" << Simulator::Now().GetSeconds()
                          << " node=" << (GetNode() ? GetNode()->GetId() : UINT32_MAX)
                          << " listenPort=" << m_listenPort
                          << " from=" << FormatAddressForMgtDiag(from)
                          << " size=" << receivedSize
                          << " flowId=" << flowId
                          << " sessionId=" << sessionId
                          << " mrGroupId=" << mrGroupId
                          << " pathId=" << pathId
                          << " mrSeq=" << mrSequence
                          << std::endl;
            }

            while (m_recentKeys.size() > m_windowSize)
            {
                const uint64_t oldKey = m_recentKeys.front();
                m_recentKeys.pop_front();
                m_recentKeySet.erase(oldKey);
            }
        }
        else
        {
            ++m_duplicateRx;
            static uint32_t mgtDiagDupCount = 0;
            if (mgtDiagDupCount < 20 &&
                (IsMgtDiagFlow(flowId) || sessionId == 100300u || m_listenPort == 11000u))
            {
                ++mgtDiagDupCount;
                std::cout << "[MGT-DIAG][MR-RX-DUP] time=" << Simulator::Now().GetSeconds()
                          << " node=" << (GetNode() ? GetNode()->GetId() : UINT32_MAX)
                          << " listenPort=" << m_listenPort
                          << " from=" << FormatAddressForMgtDiag(from)
                          << " size=" << receivedSize
                          << " flowId=" << flowId
                          << " sessionId=" << sessionId
                          << " mrGroupId=" << mrGroupId
                          << " pathId=" << pathId
                          << " mrSeq=" << mrSequence
                          << std::endl;
            }
        }
    }
}

uint64_t
RsvpMrUdpReceiver::GetUniqueRx() const
{
    return m_uniqueRx;
}

uint64_t
RsvpMrUdpReceiver::GetDuplicateRx() const
{
    return m_duplicateRx;
}

uint64_t
RsvpMrUdpReceiver::GetTotalRx() const
{
    return m_totalRx;
}

uint64_t
RsvpMrUdpReceiver::GetUniqueRxBytes() const
{
    return m_uniqueRxBytes;
}

uint64_t
RsvpMrUdpReceiver::GetPathRxCount(uint32_t pathId) const
{
    auto it = m_pathRxCount.find(pathId);
    if (it == m_pathRxCount.end())
    {
        return 0;
    }
    return it->second;
}

// MR-RSVP unique-packet delay statistics in milliseconds.
uint64_t
RsvpMrUdpReceiver::GetDelaySampleCount() const
{
    return m_delaySampleCount;
}

double
RsvpMrUdpReceiver::GetDelaySumMs() const
{
    return m_delaySumMs;
}

double
RsvpMrUdpReceiver::GetAverageDelayMs() const
{
    return m_delaySampleCount == 0 ? 0.0 : m_delaySumMs / static_cast<double>(m_delaySampleCount);
}

double
RsvpMrUdpReceiver::GetMinDelayMs() const
{
    return m_delaySampleCount == 0 ? 0.0 : m_delayMinMs;
}

double
RsvpMrUdpReceiver::GetMaxDelayMs() const
{
    return m_delaySampleCount == 0 ? 0.0 : m_delayMaxMs;
}

double
RsvpMrUdpReceiver::GetP95DelayMs() const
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
RsvpMrUdpReceiver::GetJitterSampleCount() const
{
    return m_jitterSampleCount;
}

double
RsvpMrUdpReceiver::GetJitterSumMs() const
{
    return m_jitterSumMs;
}

double
RsvpMrUdpReceiver::GetJitterMs() const
{
    return m_jitterSampleCount == 0 ? 0.0 : m_jitterSumMs / static_cast<double>(m_jitterSampleCount);
}

const std::vector<double>&
RsvpMrUdpReceiver::GetDelaySamplesMs() const
{
    return m_delaySamplesMs;
}

} // namespace ns3
