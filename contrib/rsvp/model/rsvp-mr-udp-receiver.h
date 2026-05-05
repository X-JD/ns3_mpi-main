/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#ifndef RSVP_MR_UDP_RECEIVER_H
#define RSVP_MR_UDP_RECEIVER_H

#include "ns3/application.h"
#include "ns3/event-id.h"

#include <cstdint>
#include <deque>
#include <map>
#include <unordered_set>
#include <limits>

namespace ns3
{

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

    uint64_t GetUniqueRx() const;
    uint64_t GetDuplicateRx() const;
    uint64_t GetTotalRx() const;
    uint64_t GetPathRxCount(uint32_t pathId) const;
    uint64_t GetDelaySampleCount() const;
    double GetDelaySumMs() const;
    double GetAverageDelayMs() const;
    double GetMinDelayMs() const;
    double GetMaxDelayMs() const;

  protected:
    void StartApplication() override;
    void StopApplication() override;
    void DoDispose() override;

  private:
    void HandleRead(Ptr<Socket> socket);

    Ptr<Socket> m_socket;
    uint16_t m_listenPort;
    uint32_t m_windowSize;
    uint64_t m_totalRx;
    uint64_t m_uniqueRx;
    uint64_t m_duplicateRx;
    uint64_t m_delaySampleCount;
    double m_delaySumMs;
    double m_delayMinMs;
    double m_delayMaxMs;
    std::map<uint32_t, uint64_t> m_pathRxCount;
    std::deque<uint64_t> m_recentKeys;
    std::unordered_set<uint64_t> m_recentKeySet;
};

} // namespace ns3

#endif /* RSVP_MR_UDP_RECEIVER_H */
