/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#ifndef RSVP_MR_UDP_RECEIVER_H
#define RSVP_MR_UDP_RECEIVER_H

#include "ns3/address.h"
#include "ns3/application.h"
#include "ns3/event-id.h"
#include "ns3/traced-callback.h"

#include <cstdint>
#include <deque>
#include <map>
#include <unordered_set>
#include <limits>
#include <vector>

namespace ns3
{

class Packet;
class Socket;

/**
 * \ingroup applications
 * \brief MR-RSVP duplicate suppression receiver.
 */
class RsvpMrUdpReceiver : public Application
{
  public:
    static TypeId GetTypeId();

    RsvpMrUdpReceiver();
    ~RsvpMrUdpReceiver() override;

    typedef TracedCallback<Ptr<const Packet>, Address, uint32_t, uint32_t, uint64_t>
        UniquePacketReceivedCallback;

    uint64_t GetUniqueRx() const;
    uint64_t GetDuplicateRx() const;
    uint64_t GetTotalRx() const;
    uint64_t GetUniqueRxBytes() const;
    uint64_t GetPathRxCount(uint32_t pathId) const;
    uint64_t GetDelaySampleCount() const;
    double GetDelaySumMs() const;
    double GetAverageDelayMs() const;
    double GetMinDelayMs() const;
    double GetMaxDelayMs() const;
    double GetP95DelayMs() const;
    uint64_t GetJitterSampleCount() const;
    double GetJitterSumMs() const;
    double GetJitterMs() const;
    const std::vector<double>& GetDelaySamplesMs() const;

  protected:
    void StartApplication() override;
    void StopApplication() override;
    void DoDispose() override;

  private:
    void HandleRead(Ptr<Socket> socket);
    void RecordUniqueDelaySample(double delayMs);

    Ptr<Socket> m_socket;
    uint16_t m_listenPort;
    uint32_t m_windowSize;
    uint64_t m_totalRx;
    uint64_t m_uniqueRx;
    uint64_t m_duplicateRx;
    uint64_t m_uniqueRxBytes;
    uint64_t m_delaySampleCount;
    double m_delaySumMs;
    double m_delayMinMs;
    double m_delayMaxMs;
    uint64_t m_jitterSampleCount;
    double m_jitterSumMs;
    bool m_hasPreviousDelaySample;
    double m_previousDelayMs;
    std::vector<double> m_delaySamplesMs;
    std::map<uint32_t, uint64_t> m_pathRxCount;
    std::deque<uint64_t> m_recentKeys;
    std::unordered_set<uint64_t> m_recentKeySet;
    TracedCallback<Ptr<const Packet>, Address, uint32_t, uint32_t, uint64_t>
        m_uniquePacketReceived;
};

} // namespace ns3

#endif /* RSVP_MR_UDP_RECEIVER_H */
