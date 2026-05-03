/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ospf-app-private.h"

namespace ns3 {

void
OspfApp::UpdateRouting ()
{
  ++m_debugUpdateRoutingCallCount;

  while (m_routing->GetNRoutes () > m_boundDevices.GetN ())
    {
      m_routing->RemoveRoute (m_boundDevices.GetN ());
    }

  std::map<std::pair<uint32_t, uint32_t>, std::vector<std::tuple<Ipv4Address, uint32_t, uint32_t>>> bestDests;
  std::set<std::pair<uint32_t, uint32_t>> localInterfacePrefixes;
  const auto attachedAreas = GetAttachedAreas ();
  auto isAttachedArea = [&attachedAreas] (uint32_t areaId) {
    return attachedAreas.find (areaId) != attachedAreas.end ();
  };

  // Protect local interface subnets from being re-learned via remote summaries.
  // This avoids forwarding loops to own disconnected point-to-point subnets.
  for (uint32_t i = 1; i < m_ospfInterfaces.size (); ++i)
    {
      if (!IsInterfaceParticipating (i))
        {
          continue;
        }
      auto interface = m_ospfInterfaces[i];
      if (interface == nullptr)
        {
          continue;
        }
      const auto mask = interface->GetMask ();
      const auto addr = interface->GetAddress ();
      const auto key = std::make_pair (addr.CombineMask (mask).Get (), mask.Get ());
      localInterfacePrefixes.insert (key);
    }
  // Fill in local routes
  for (auto &[ifIndex, dest, mask, addr, metric] : m_externalRoutes)
    {
      (void)addr;
      (void)metric;
      bestDests[std::make_pair (dest, mask)].push_back(
          std::make_tuple (Ipv4Address::GetZero (), ifIndex, 0));
    }

  // Fill L1 routes
  for (auto &[remoteRouterId, nextHop] : m_l1NextHop)
    {
      if (m_l1SummaryLsdb.find (remoteRouterId) == m_l1SummaryLsdb.end ())
        {
          continue;
        }
      auto ingressIt = m_l1SummaryIngressArea.find (remoteRouterId);
      for (auto route : m_l1SummaryLsdb[remoteRouterId].second->GetRoutes ())
        {
          uint32_t sourceArea = route.m_sourceArea;
          if (sourceArea == 0 && ingressIt != m_l1SummaryIngressArea.end ())
            {
              sourceArea = ingressIt->second;
            }
          // Keep detailed prefixes only for areas directly attached to this router.
          // ABRs must retain detailed routes from every attached area, not only DefaultArea.
          if (!isAttachedArea (sourceArea))
            {
              continue;
            }
          auto mask = Ipv4Mask (route.m_mask);
          auto dest = Ipv4Address (route.m_address);
          auto key = std::make_pair (dest.CombineMask (mask).Get (), mask.Get ());
          if (localInterfacePrefixes.find (key) != localInterfacePrefixes.end ())
            {
              continue;
            }
          const uint32_t totalMetric = nextHop.metric + route.m_metric;
          
          // Check if we have a route for this destination
          auto it = bestDests.find(key);
          if (it == bestDests.end())
            {
              // No route exists, add this one
              bestDests[key].push_back(std::make_tuple (nextHop.ipAddress, nextHop.ifIndex, totalMetric));
            }
          else
            {
              // Check if this is a better route (lower metric)
              uint32_t currentBestMetric = std::get<2>(it->second[0]); // All entries in vector have same metric
              if (totalMetric < currentBestMetric)
                {
                  // Better route found, replace all previous routes
                  it->second.clear();
                  it->second.push_back(std::make_tuple (nextHop.ipAddress, nextHop.ifIndex, totalMetric));
                }
              else if (totalMetric == currentBestMetric)
                {
                  // Equal cost route found, add to the list
                  it->second.push_back(std::make_tuple (nextHop.ipAddress, nextHop.ifIndex, totalMetric));
                }
            }
        }
    }

  // Fill inter-area (Type-3 style) routes. Summary LSAs are keyed by advertising ABR router-id.
  struct InterAreaRouteCandidate
  {
    Ipv4Address nextHopAddress;
    uint32_t nextHopIfIndex;
    uint32_t totalMetric;
    uint32_t sourceArea;
    uint32_t dest;
    uint32_t mask;
  };
  std::vector<InterAreaRouteCandidate> interAreaCandidates;
  for (auto &[abrRouterId, summaryEntry] : m_l2SummaryLsdb)
    {
      if (abrRouterId == m_routerId.Get ())
        continue;
      if (m_l1NextHop.find (abrRouterId) == m_l1NextHop.end ())
        {
          continue;
        }
      auto nextHop = m_l1NextHop[abrRouterId];
      auto ingressIt = m_l2SummaryIngressArea.find (abrRouterId);
      bool hasIngressArea = false;
      uint32_t ingressArea = 0;
      if (nextHop.ifIndex < m_ospfInterfaces.size () && m_ospfInterfaces[nextHop.ifIndex] != nullptr)
        {
          ingressArea = m_ospfInterfaces[nextHop.ifIndex]->GetArea ();
          hasIngressArea = true;
        }
      else if (ingressIt != m_l2SummaryIngressArea.end ())
        {
          ingressArea = ingressIt->second;
          hasIngressArea = true;
        }
      if (hasIngressArea)
        {
          m_l2SummaryIngressArea[abrRouterId] = ingressArea;
        }
      
      for (auto route : summaryEntry.second->GetRoutes ())
        {
          uint32_t sourceArea = route.m_sourceArea;
          if (sourceArea == 0 && hasIngressArea)
            {
              sourceArea = ingressArea;
            }
          // Never learn summarized routes for directly attached areas.
          // This prevents reflected inter-area learning across ABRs and preserves
          // detailed intra-area forwarding for attached areas.
          if (isAttachedArea (sourceArea))
            {
              continue;
            }
          auto mask = Ipv4Mask (route.m_mask);
          auto dest = Ipv4Address (route.m_address);
          auto key = std::make_pair (dest.CombineMask (mask).Get (), mask.Get ());
          if (localInterfacePrefixes.find (key) != localInterfacePrefixes.end ())
            {
              continue;
            }
          // Split-horizon for re-originated Type-3 summaries:
          // if a route was learned by the advertising ABR from the same side where
          // we received that ABR summary, ignore it to avoid reflected recursion.
          if (hasIngressArea && sourceArea == ingressArea)
            {
              continue;
            }
          const uint32_t totalMetric = nextHop.metric + route.m_metric;

          interAreaCandidates.push_back (
              InterAreaRouteCandidate{nextHop.ipAddress, nextHop.ifIndex, totalMetric, sourceArea,
                                      key.first, key.second});
        }
    }

  // Keep only summarized external prefixes per source area:
  // if a less-specific covering prefix exists in the same source area, drop the specific one.
  {
    std::unordered_map<uint32_t, std::vector<std::pair<uint32_t, uint32_t>>> areaPrefixes;
    for (const auto &candidate : interAreaCandidates)
      {
        areaPrefixes[candidate.sourceArea].emplace_back (candidate.dest, candidate.mask);
      }

    auto prefixLength = [] (uint32_t rawMask) -> uint32_t {
      return static_cast<uint32_t> (__builtin_popcount (rawMask));
    };

    std::vector<InterAreaRouteCandidate> filteredInterAreaCandidates;
    filteredInterAreaCandidates.reserve (interAreaCandidates.size ());
    for (const auto &candidate : interAreaCandidates)
      {
        bool coveredBySummary = false;
        const uint32_t candidatePrefixLen = prefixLength (candidate.mask);
        for (const auto &[summaryDest, summaryMask] : areaPrefixes[candidate.sourceArea])
          {
            if (summaryDest == candidate.dest && summaryMask == candidate.mask)
              {
                continue;
              }
            const uint32_t summaryPrefixLen = prefixLength (summaryMask);
            if (summaryPrefixLen >= candidatePrefixLen)
              {
                continue;
              }
            if ((candidate.dest & summaryMask) == summaryDest)
              {
                coveredBySummary = true;
                break;
              }
          }
        if (!coveredBySummary)
          {
            filteredInterAreaCandidates.push_back (candidate);
          }
      }
    interAreaCandidates = std::move (filteredInterAreaCandidates);
  }

  for (const auto &candidate : interAreaCandidates)
    {
      auto key = std::make_pair (candidate.dest, candidate.mask);
      auto it = bestDests.find (key);
      if (it == bestDests.end ())
        {
          bestDests[key].push_back (
              std::make_tuple (candidate.nextHopAddress, candidate.nextHopIfIndex, candidate.totalMetric));
        }
      else
        {
          uint32_t currentBestMetric = std::get<2> (it->second[0]);
          if (candidate.totalMetric < currentBestMetric)
            {
              it->second.clear ();
              it->second.push_back (
                  std::make_tuple (candidate.nextHopAddress, candidate.nextHopIfIndex, candidate.totalMetric));
            }
          else if (candidate.totalMetric == currentBestMetric)
            {
              it->second.push_back (
                  std::make_tuple (candidate.nextHopAddress, candidate.nextHopIfIndex, candidate.totalMetric));
            }
        }
    }

  // Install all routes with the best metric among local/L1/L2 candidates - including all equal-cost paths.
  for (auto &[key, values] : bestDests)
    {
      auto &[dest, mask] = key;
      for (auto &value : values)
        {
          auto &[addr, ifIndex, metric] = value;
          m_routing->AddNetworkRouteTo (Ipv4Address (dest), Ipv4Mask (mask), addr, ifIndex, metric);
        }
    }
}

void
OspfApp::ScheduleUpdateL1ShortestPath ()
{
  if (m_updateL1ShortestPathTimeout.IsRunning ())
    {
      return;
    }
  m_updateL1ShortestPathTimeout =
      Simulator::Schedule (m_shortestPathUpdateDelay, &OspfApp::UpdateL1ShortestPath, this);
}

void
OspfApp::ScheduleUpdateL2ShortestPath ()
{
  if (m_updateL2ShortestPathTimeout.IsRunning ())
    {
      return;
    }
  m_updateL2ShortestPathTimeout =
      Simulator::Schedule (m_shortestPathUpdateDelay, &OspfApp::UpdateL2ShortestPath, this);
}

} // namespace ns3
