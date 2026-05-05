/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
#include "rsvp-verify-log.h"

namespace ns3
{

// Initialize all verification logging flags to false (disabled by default)
bool RsvpVerifyLog::enableVerifyLogs = false;
bool RsvpVerifyLog::verifyRsvpControl = false;
bool RsvpVerifyLog::verifyMrData = false;
bool RsvpVerifyLog::verifyQdisc = false;
bool RsvpVerifyLog::verifyHighFreq = false;

} // namespace ns3
