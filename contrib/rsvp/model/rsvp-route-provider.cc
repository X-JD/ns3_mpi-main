/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
#include "rsvp-route-provider.h"

#include "ns3/log.h"

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("RsvpRouteProvider");

NS_OBJECT_ENSURE_REGISTERED(RsvpRouteProvider);
NS_OBJECT_ENSURE_REGISTERED(StaticRsvpRouteProvider);

TypeId
RsvpRouteProvider::GetTypeId()
{
    static TypeId tid = TypeId("ns3::RsvpRouteProvider")
                            .SetParent<Object>()
                            .SetGroupName("Applications");
    return tid;
}

RsvpRouteProvider::~RsvpRouteProvider() = default;

std::vector<RsvpRouteProvider::RsvpNextHop>
RsvpRouteProvider::GetEqualCostNextHops(Ipv4Address destination, uint32_t maxPaths) const
{
    std::vector<RsvpNextHop> nextHops;
    const auto route = Lookup(destination);
    if (!route.found)
    {
        return nextHops;
    }

    const Ipv4Address zero("0.0.0.0");
    if (route.nextHop == Ipv4Address::GetAny() || route.nextHop == zero)
    {
        return nextHops;
    }

    RsvpNextHop hop;
    hop.nextHop = route.nextHop;
    hop.interfaceIndex = route.interfaceIndex;
    hop.metric = route.metric;
    nextHops.push_back(hop);

    if (maxPaths == 0 || maxPaths >= nextHops.size())
    {
        return nextHops;
    }
    nextHops.resize(maxPaths);
    return nextHops;
}

TypeId
StaticRsvpRouteProvider::GetTypeId()
{
    static TypeId tid = TypeId("ns3::StaticRsvpRouteProvider")
                            .SetParent<RsvpRouteProvider>()
                            .SetGroupName("Applications")
                            .AddConstructor<StaticRsvpRouteProvider>();
    return tid;
}

StaticRsvpRouteProvider::StaticRsvpRouteProvider()
{
    NS_LOG_FUNCTION(this);
}

StaticRsvpRouteProvider::~StaticRsvpRouteProvider() = default;

void
StaticRsvpRouteProvider::AddRoute(Ipv4Address destination,
                                  Ipv4Address nextHop,
                                  Ipv4Address localAddress,
                                  uint32_t interfaceIndex,
                                  uint32_t metric)
{
    RouteResult result;
    result.found = true;
    result.destination = destination;
    result.nextHop = nextHop;
    result.localAddress = localAddress;
    result.interfaceIndex = interfaceIndex;
    result.metric = metric;

    m_routes[destination.Get()] = result;
}

RsvpRouteProvider::RouteResult
StaticRsvpRouteProvider::Lookup(Ipv4Address destination) const
{
    RouteResult result;
    result.destination = destination;

    auto it = m_routes.find(destination.Get());
    if (it == m_routes.end())
    {
        return result;
    }

    return it->second;
}

} // namespace ns3
