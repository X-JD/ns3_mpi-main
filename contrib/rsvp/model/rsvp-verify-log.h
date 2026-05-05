/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
#ifndef RSVP_VERIFY_LOG_H
#define RSVP_VERIFY_LOG_H

#include <iostream>

namespace ns3
{

/**
 * \brief Global verification logging control for RSVP module.
 *
 * This class provides static flags to control VERIFY-* logging output.
 * By default, all verification logs are disabled to reduce output noise.
 * Enable them via command-line switches in the example application.
 */
class RsvpVerifyLog
{
  public:
    // Master switch - if false, all VERIFY logs are disabled
    static bool enableVerifyLogs;

    // Granular control switches
    static bool verifyRsvpControl;  // PATH/RESV/admission control logs
    static bool verifyMrData;       // MR data plane logs (replica send, routing)
    static bool verifyQdisc;        // QueueDisc classification and enqueue/dequeue logs
    static bool verifyHighFreq;     // High-frequency logs (IPv4-TX, UDP-SEND, etc.)

    /**
     * \brief Check if RSVP control plane verification logs are enabled.
     */
    static bool IsRsvpControlEnabled()
    {
        return enableVerifyLogs && verifyRsvpControl;
    }

    /**
     * \brief Check if MR data plane verification logs are enabled.
     */
    static bool IsMrDataEnabled()
    {
        return enableVerifyLogs && verifyMrData;
    }

    /**
     * \brief Check if QueueDisc verification logs are enabled.
     */
    static bool IsQdiscEnabled()
    {
        return enableVerifyLogs && verifyQdisc;
    }

    /**
     * \brief Check if high-frequency verification logs are enabled.
     */
    static bool IsHighFreqEnabled()
    {
        return enableVerifyLogs && verifyHighFreq;
    }

    /**
     * \brief Enable all verification logs (for backward compatibility).
     */
    static void EnableAll()
    {
        enableVerifyLogs = true;
        verifyRsvpControl = true;
        verifyMrData = true;
        verifyQdisc = true;
        verifyHighFreq = true;
    }

    /**
     * \brief Disable all verification logs (default).
     */
    static void DisableAll()
    {
        enableVerifyLogs = false;
        verifyRsvpControl = false;
        verifyMrData = false;
        verifyQdisc = false;
        verifyHighFreq = false;
    }
};

} // namespace ns3

#endif /* RSVP_VERIFY_LOG_H */
