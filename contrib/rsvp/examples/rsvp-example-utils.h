/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#ifndef RSVP_EXAMPLE_UTILS_H
#define RSVP_EXAMPLE_UTILS_H

#include "ns3/ipv4-address.h"
#include "ns3/net-device-container.h"
#include "ns3/node-container.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-rsvp-route-provider.h"
#include "ns3/point-to-point-helper.h"
#include "ns3/ptr.h"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace ns3
{

struct RsvpOspfPathTraceResult
{
    bool found = false;
    std::vector<uint32_t> pathNodes;
    std::string stopReason;
};

Ptr<OspfApp> FindOspfApp(Ptr<Node> node);

std::vector<Ipv4Address> CollectPrimaryAddresses(const NodeContainer& nodes);

std::map<Ipv4Address, uint32_t> BuildAddressToNodeMap(const NodeContainer& nodes);

bool IsValidNextHop(Ipv4Address addr);

RsvpOspfPathTraceResult TraceOspfPath(const std::vector<Ptr<OspfRsvpRouteProvider>>& providers,
                                      uint32_t senderNode,
                                      uint32_t receiverNode,
                                      Ipv4Address receiverAddress,
                                      const std::map<Ipv4Address, uint32_t>& addrToNode,
                                      uint32_t hopLimit);

std::string PathToString(const std::vector<uint32_t>& nodes);

std::set<uint32_t> BuildPathRouterSet(const std::vector<uint32_t>& path,
                                      uint32_t senderNode,
                                      uint32_t receiverNode);

void AssignPointToPointIpv4(const NetDeviceContainer& devices,
                            const std::string& base = "10.60.0.0",
                            const std::string& mask = "255.255.255.252");

void BuildGroundGridTopology(NodeContainer nodes,
                             uint32_t gridWidth,
                             uint32_t gridHeight,
                             PointToPointHelper& p2p,
                             NetDeviceContainer& devices,
                             OspfApp::MetricsAdjList& metrics,
                             uint32_t linkMetric);

} // namespace ns3

#endif // RSVP_EXAMPLE_UTILS_H
