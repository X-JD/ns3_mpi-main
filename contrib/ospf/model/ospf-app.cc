/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
/*
 * Copyright (c) 2025 Sirapop Theeranantachai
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
 * Author: Sirapop Theeranantachaoi <stheera@g.ucla.edu>
 */

#include "ns3/log.h"
#include "ns3/ipv4-address.h"
#include "ns3/ipv6-address.h"
#include "ns3/point-to-point-net-device.h"
#include "ns3/point-to-point-channel.h"
#include "ns3/address-utils.h"
#include "ns3/nstime.h"
#include "ns3/inet-socket-address.h"
#include "ns3/inet6-socket-address.h"
#include "ns3/socket.h"
#include "ns3/udp-socket.h"
#include "ns3/simulator.h"
#include "ns3/socket-factory.h"
#include "ns3/packet.h"
#include "ns3/uinteger.h"
#include "ns3/header.h"
#include "ns3/random-variable-stream.h"
#include "ns3/core-module.h"
#include "ns3/ospf-packet-helper.h"
#include "ns3/integer.h"

#include <memory>
#include <iomanip>
#include <limits>
#include <sstream>

#include "ospf-app.h"

#include "ospf-app-area-leader-controller.h"
#include "ospf-app-io-component.h"
#include "ospf-app-logging.h"
#include "ospf-app-lsa-processor.h"
#include "ospf-app-neighbor-fsm.h"
#include "ospf-app-rng.h"
#include "ospf-app-routing-engine.h"
#include "ospf-app-sockets.h"
#include "ospf-app-state-serializer.h"

namespace ns3 {

LogComponent g_log ("OspfApp", __FILE__);

NS_OBJECT_ENSURE_REGISTERED (OspfApp);

TypeId
OspfApp::GetTypeId (void)
{
  static TypeId tid =
      TypeId ("ns3::OspfApp")
          .SetParent<Application> ()
          .SetGroupName ("Applications")
          .AddConstructor<OspfApp> ()
          .AddAttribute ("HelloInterval", "OSPF Hello Interval", TimeValue (MilliSeconds (10000)),
                         MakeTimeAccessor (&OspfApp::m_helloInterval), MakeTimeChecker ())
          .AddAttribute ("InitialHelloDelay", "Initial Hello Delay", TimeValue (MilliSeconds (0)),
                         MakeTimeAccessor (&OspfApp::m_initialHelloDelay), MakeTimeChecker ())
          .AddAttribute ("HelloAddress", "Multicast address of Hello",
                         Ipv4AddressValue (Ipv4Address ("224.0.0.5")),
                         MakeIpv4AddressAccessor (&OspfApp::m_helloAddress),
                         MakeIpv4AddressChecker ())
          .AddAttribute ("LSAAddress", "Multicast address of LSAs",
                         Ipv4AddressValue (Ipv4Address ("224.0.0.6")),
                         MakeIpv4AddressAccessor (&OspfApp::m_lsaAddress),
                         MakeIpv4AddressChecker ())
          .AddAttribute ("LogDir", "Log Directory", StringValue ("results/"),
                         MakeStringAccessor (&OspfApp::m_logDir), MakeStringChecker ())
          .AddAttribute ("EnableLsaTimingLog", "Enable LSA timing logs for convergence analysis",
                         BooleanValue (false), MakeBooleanAccessor (&OspfApp::m_enableLsaTimingLog),
                         MakeBooleanChecker ())
          .AddAttribute ("EnablePacketLog", "Enable OSPF packet logging for overhead measurement",
                         BooleanValue (false), MakeBooleanAccessor (&OspfApp::m_enablePacketLog),
                         MakeBooleanChecker ())
          .AddAttribute ("IncludeHelloInPacketLog", "Include Hello packets in packet log",
                         BooleanValue (false), MakeBooleanAccessor (&OspfApp::m_includeHelloInPacketLog),
                         MakeBooleanChecker ())
          .AddAttribute ("EnableNeighborDiag",
                         "Temporary per-neighbor OSPF diagnosis log switch (OSPFDBG).",
                         BooleanValue (false),
                         MakeBooleanAccessor (&OspfApp::m_enableNeighborDiag),
                         MakeBooleanChecker ())
          .AddAttribute ("DiagNodeId",
                         "Optional local node-id filter for OSPFDBG logs (-1 means all).",
                         IntegerValue (-1),
                         MakeIntegerAccessor (&OspfApp::m_diagNodeId),
                         MakeIntegerChecker<int32_t> ())
          .AddAttribute ("DiagNbrRouterId",
                         "Optional neighbor router-id filter for OSPFDBG logs (0.0.0.0 means all).",
                         Ipv4AddressValue (Ipv4Address ("0.0.0.0")),
                         MakeIpv4AddressAccessor (&OspfApp::m_diagNbrRouterId),
                         MakeIpv4AddressChecker ())
          .AddAttribute (
              "RouterDeadInterval",
              "Link is considered down when not receiving Hello until RouterDeadInterval",
              TimeValue (MilliSeconds (30000)), MakeTimeAccessor (&OspfApp::m_routerDeadInterval),
              MakeTimeChecker ())
          .AddAttribute ("LSUInterval", "LSU Retransmission Interval", TimeValue (MilliSeconds (5000)),
                         MakeTimeAccessor (&OspfApp::m_rxmtInterval), MakeTimeChecker ())
          .AddAttribute ("DefaultArea", "Default area ID for router", UintegerValue (0),
                         MakeUintegerAccessor (&OspfApp::m_areaId),
                         MakeUintegerChecker<uint32_t> ())
          .AddAttribute ("AreaMask", "Area mask for the router",
                         Ipv4MaskValue (Ipv4Mask ("255.0.0.0")),
                         MakeIpv4MaskAccessor (&OspfApp::m_areaMask), MakeIpv4MaskChecker ())
          .AddAttribute ("EnableAreaProxy", "Enable area proxy for area routing",
                         BooleanValue (true), MakeBooleanAccessor (&OspfApp::m_enableAreaProxy),
                         MakeBooleanChecker ())
          .AddAttribute ("ShortestPathUpdateDelay", "Delay to re-calculate the shortest path",
                         TimeValue (Seconds (5)),
                         MakeTimeAccessor (&OspfApp::m_shortestPathUpdateDelay), MakeTimeChecker ())
          .AddAttribute ("MinLsInterval",
                         "Minimum interval between originating the same LSA (RFC 2328 MinLSInterval)",
                         TimeValue (Seconds (0)),
                         MakeTimeAccessor (&OspfApp::m_minLsInterval), MakeTimeChecker ())
          .AddAttribute ("LsaMaxAgeSeconds",
                         "Maximum LSA age in seconds (RFC 2328 MaxAge, default 3600).",
                         UintegerValue (3600),
                         MakeUintegerAccessor (&OspfApp::m_lsaMaxAgeSeconds),
                         MakeUintegerChecker<uint16_t> (1))
          .AddAttribute ("LsaRefreshIntervalSeconds",
                         "Self-originated LSA refresh interval in seconds (RFC 2328 LSRefreshTime, default 1800).",
                         UintegerValue (1800),
                         MakeUintegerAccessor (&OspfApp::m_lsaRefreshIntervalSeconds),
                         MakeUintegerChecker<uint16_t> (1))
          .AddAttribute ("LsaMaxAgeDiffSeconds",
                         "Age difference threshold in seconds for LSA instance comparison (RFC 2328 MaxAgeDiff, default 900).",
                         UintegerValue (900),
                         MakeUintegerAccessor (&OspfApp::m_lsaMaxAgeDiffSeconds),
                         MakeUintegerChecker<uint16_t> ())
          .AddAttribute ("InfTransDelaySeconds",
                         "Per-hop InfTransDelay added to LSA age during flooding in seconds (default 1; 0 is allowed for experiments).",
                         UintegerValue (1),
                         MakeUintegerAccessor (&OspfApp::m_infTransDelaySeconds),
                         MakeUintegerChecker<uint16_t> ())
            .AddAttribute (
              "EnableLsaThrottleStats",
              "If true, track statistics about LSA throttling/coalescing (e.g., how many recompute triggers are suppressed while an LSA is pending).",
              BooleanValue (false),
              MakeBooleanAccessor (&OspfApp::m_enableLsaThrottleStats),
              MakeBooleanChecker ())
          .AddAttribute ("AutoSyncInterfaces",
                         "If true, OSPF automatically tracks the node's Ipv4 interfaces (up/down/add/remove) and updates its bound interfaces accordingly.",
                         BooleanValue (false),
                         MakeBooleanAccessor (&OspfApp::m_autoSyncInterfaces),
                         MakeBooleanChecker ())
          .AddAttribute ("InterfaceSyncInterval",
                         "Polling interval for Ipv4 interface synchronization when AutoSyncInterfaces is enabled.",
                         TimeValue (MilliSeconds (200)),
                         MakeTimeAccessor (&OspfApp::m_interfaceSyncInterval),
                         MakeTimeChecker ())
            .AddAttribute ("ResetStateOnDisable",
                   "When Disable() is called, clear neighbor/LSDB state and remove OSPF-installed routes so Enable() behaves like a clean re-join",
                           BooleanValue (false),
                   MakeBooleanAccessor (&OspfApp::m_resetStateOnDisable),
                   MakeBooleanChecker ())
          .AddTraceSource ("Tx", "A new packet is created and is sent",
                           MakeTraceSourceAccessor (&OspfApp::m_txTrace),
                           "ns3::Packet::TracedCallback")
          .AddTraceSource ("Rx", "A packet has been received",
                           MakeTraceSourceAccessor (&OspfApp::m_rxTrace),
                           "ns3::Packet::TracedCallback")
          .AddTraceSource ("TxWithAddresses", "A new packet is created and is sent",
                           MakeTraceSourceAccessor (&OspfApp::m_txTraceWithAddresses),
                           "ns3::Packet::TwoAddressTracedCallback")
          .AddTraceSource ("RxWithAddresses", "A packet has been received",
                           MakeTraceSourceAccessor (&OspfApp::m_rxTraceWithAddresses),
                           "ns3::Packet::TwoAddressTracedCallback");
  return tid;
}

OspfApp::OspfApp ()
  : m_io (std::make_unique<OspfAppIo> (*this)),
    m_neighborFsm (std::make_unique<OspfNeighborFsm> (*this)),
    m_lsa (std::make_unique<OspfLsaProcessor> (*this)),
    m_state (std::make_unique<OspfStateSerializer> (*this)),
    m_socketsMgr (std::make_unique<OspfAppSockets> (*this)),
    m_logging (std::make_unique<OspfAppLogging> (*this)),
    m_rng (std::make_unique<OspfAppRng> (*this)),
    m_areaLeader (std::make_unique<OspfAreaLeaderController> (*this)),
    m_routingEngine (std::make_unique<OspfRoutingEngine> (*this))
{
  NS_LOG_FUNCTION (this);
}

OspfApp::~OspfApp ()
{
  m_sockets.clear ();
  m_lsaSockets.clear ();
  m_helloSockets.clear ();
}

bool
OspfApp::ShouldEmitNeighborDiag (Ipv4Address neighborRouterId) const
{
  if (!m_enableNeighborDiag)
    {
      return false;
    }
  const auto node = GetNode ();
  const uint32_t localNodeId = (node == nullptr) ? std::numeric_limits<uint32_t>::max () : node->GetId ();
  if (m_diagNodeId >= 0 && localNodeId != static_cast<uint32_t> (m_diagNodeId))
    {
      return false;
    }
  if (m_diagNbrRouterId != Ipv4Address ("0.0.0.0") && neighborRouterId != m_diagNbrRouterId)
    {
      return false;
    }
  return true;
}

std::string
OspfApp::NeighborStateToString (OspfNeighbor::NeighborState state) const
{
  switch (state)
    {
    case OspfNeighbor::Down:
      return "Down";
    case OspfNeighbor::Attempt:
      return "Attempt";
    case OspfNeighbor::Init:
      return "Init";
    case OspfNeighbor::TwoWay:
      return "TwoWay";
    case OspfNeighbor::ExStart:
      return "ExStart";
    case OspfNeighbor::Exchange:
      return "Exchange";
    case OspfNeighbor::Loading:
      return "Loading";
    case OspfNeighbor::Full:
      return "Full";
    default:
      return "Unknown";
    }
}

void
OspfApp::EmitNeighborDiag (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor, const std::string &event,
                           const std::string &extra)
{
  if (neighbor == nullptr)
    {
      return;
    }
  EmitNeighborDiagRaw (ifIndex, neighbor->GetRouterId (), neighbor->GetIpAddress (),
                       neighbor->GetState (), event, extra);
}

void
OspfApp::EmitNeighborDiagRaw (uint32_t ifIndex, Ipv4Address nbrRouterId, Ipv4Address nbrIp,
                              OspfNeighbor::NeighborState state, const std::string &event,
                              const std::string &extra)
{
  if (!ShouldEmitNeighborDiag (nbrRouterId))
    {
      return;
    }

  uint32_t area = 0;
  if (ifIndex < m_ospfInterfaces.size () && m_ospfInterfaces[ifIndex] != nullptr)
    {
      area = m_ospfInterfaces[ifIndex]->GetArea ();
    }

  const auto node = GetNode ();
  const uint32_t nodeId = (node == nullptr) ? std::numeric_limits<uint32_t>::max () : node->GetId ();

  std::ostringstream oss;
  oss << std::fixed << std::setprecision (6);
  oss << "[OSPFDBG]"
      << " t=" << Simulator::Now ().GetSeconds ()
      << " node=" << nodeId
      << " rid=" << m_routerId
      << " nbrRid=" << nbrRouterId
      << " nbrIp=" << nbrIp
      << " if=" << ifIndex
      << " area=" << area
      << " state=" << NeighborStateToString (state)
      << " event=" << event;
  if (!extra.empty ())
    {
      oss << " " << extra;
    }
  NS_LOG_UNCOND (oss.str ());
}

} // namespace ns3
