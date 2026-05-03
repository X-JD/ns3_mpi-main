/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "rsvp-example-utils.h"

#include "ns3/internet-module.h"
#include "ns3/ipv4-address-helper.h"
#include "ns3/ospf-metric-helper.h"

#include <sstream>

namespace ns3
{

static uint32_t
GridIndex(uint32_t row, uint32_t col, uint32_t gridWidth)
{
    return row * gridWidth + col;
}

Ptr<OspfApp>
FindOspfApp(Ptr<Node> node)
{
    for (uint32_t i = 0; i < node->GetNApplications(); ++i)
    {
        Ptr<OspfApp> app = DynamicCast<OspfApp>(node->GetApplication(i));
        if (app)
        {
            return app;
        }
    }
    return nullptr;
}

std::vector<Ipv4Address>
CollectPrimaryAddresses(const NodeContainer& nodes)
{
    std::vector<Ipv4Address> addrs(nodes.GetN(), Ipv4Address::GetAny());
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<Ipv4> ip = nodes.Get(i)->GetObject<Ipv4>();
        for (uint32_t ifIndex = 1; ifIndex < ip->GetNInterfaces(); ++ifIndex)
        {
            if (ip->GetNAddresses(ifIndex) == 0)
            {
                continue;
            }
            const Ipv4Address a = ip->GetAddress(ifIndex, 0).GetLocal();
            if (a != Ipv4Address::GetAny() && a != Ipv4Address::GetLoopback())
            {
                addrs[i] = a;
                break;
            }
        }
    }
    return addrs;
}

std::map<Ipv4Address, uint32_t>
BuildAddressToNodeMap(const NodeContainer& nodes)
{
    std::map<Ipv4Address, uint32_t> addrToNode;
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<Ipv4> ip = nodes.Get(i)->GetObject<Ipv4>();
        for (uint32_t ifIndex = 0; ifIndex < ip->GetNInterfaces(); ++ifIndex)
        {
            for (uint32_t k = 0; k < ip->GetNAddresses(ifIndex); ++k)
            {
                const Ipv4Address a = ip->GetAddress(ifIndex, k).GetLocal();
                if (a != Ipv4Address::GetAny() && a != Ipv4Address::GetLoopback())
                {
                    addrToNode[a] = i;
                }
            }
        }
    }
    return addrToNode;
}

bool
IsValidNextHop(Ipv4Address addr)
{
    static const Ipv4Address zero("0.0.0.0");
    return addr != Ipv4Address::GetAny() && addr != zero;
}

RsvpOspfPathTraceResult
TraceOspfPath(const std::vector<Ptr<OspfRsvpRouteProvider>>& providers,
              uint32_t senderNode,
              uint32_t receiverNode,
              Ipv4Address receiverAddress,
              const std::map<Ipv4Address, uint32_t>& addrToNode,
              uint32_t hopLimit)
{
    RsvpOspfPathTraceResult out;
    if (senderNode >= providers.size() || receiverNode >= providers.size())
    {
        out.stopReason = "invalid sender/receiver index";
        return out;
    }

    std::set<uint32_t> visited;
    uint32_t current = senderNode;

    for (uint32_t hop = 0; hop < hopLimit; ++hop)
    {
        out.pathNodes.push_back(current);
        if (current == receiverNode)
        {
            out.found = true;
            out.stopReason = "reached receiver";
            return out;
        }

        if (visited.count(current))
        {
            out.stopReason = "loop detected";
            return out;
        }
        visited.insert(current);

        Ptr<OspfRsvpRouteProvider> provider = providers[current];
        if (!provider)
        {
            out.stopReason = "missing route provider";
            return out;
        }

        const auto route = provider->Lookup(receiverAddress);
        if (!route.found)
        {
            out.stopReason = "route miss";
            return out;
        }
        if (!IsValidNextHop(route.nextHop))
        {
            out.stopReason = "invalid next hop";
            return out;
        }

        uint32_t nextNode = UINT32_MAX;
        auto it = addrToNode.find(route.nextHop);
        if (it != addrToNode.end())
        {
            nextNode = it->second;
        }
        else if (route.nextHop == receiverAddress)
        {
            nextNode = receiverNode;
        }

        if (nextNode == UINT32_MAX)
        {
            out.stopReason = "next hop unresolved";
            return out;
        }

        current = nextNode;
    }

    out.stopReason = "hop limit exceeded";
    return out;
}

std::string
PathToString(const std::vector<uint32_t>& nodes)
{
    if (nodes.empty())
    {
        return "<empty>";
    }
    std::ostringstream oss;
    for (size_t i = 0; i < nodes.size(); ++i)
    {
        if (i != 0)
        {
            oss << " -> ";
        }
        oss << nodes[i];
    }
    return oss.str();
}

std::set<uint32_t>
BuildPathRouterSet(const std::vector<uint32_t>& path, uint32_t senderNode, uint32_t receiverNode)
{
    std::set<uint32_t> out;
    for (uint32_t node : path)
    {
        if (node != senderNode && node != receiverNode)
        {
            out.insert(node);
        }
    }
    return out;
}

void
AssignPointToPointIpv4(const NetDeviceContainer& devices,
                       const std::string& base,
                       const std::string& mask)
{
    Ipv4AddressHelper ipv4;
    ipv4.SetBase(base.c_str(), mask.c_str());
    for (uint32_t i = 0; i + 1 < devices.GetN(); i += 2)
    {
        NetDeviceContainer link;
        link.Add(devices.Get(i));
        link.Add(devices.Get(i + 1));
        ipv4.Assign(link);
        ipv4.NewNetwork();
    }
}

void
BuildGroundGridTopology(NodeContainer nodes,
                        uint32_t gridWidth,
                        uint32_t gridHeight,
                        PointToPointHelper& p2p,
                        NetDeviceContainer& devices,
                        OspfApp::MetricsAdjList& metrics,
                        uint32_t linkMetric)
{
    for (uint32_t col = 0; col < gridWidth; ++col)
    {
        const uint32_t i = GridIndex(0, col, gridWidth);
        const uint32_t j = GridIndex(0, (col + 1) % gridWidth, gridWidth);
        devices.Add(p2p.Install(nodes.Get(i), nodes.Get(j)));
        SetSymmetricMetric(&metrics, i, j, linkMetric);
    }

    for (uint32_t row = 0; row < gridHeight; ++row)
    {
        for (uint32_t col = 0; col < gridWidth; ++col)
        {
            const uint32_t i = GridIndex(row, col, gridWidth);
            const uint32_t j = GridIndex((row + 1) % gridHeight, col, gridWidth);
            devices.Add(p2p.Install(nodes.Get(i), nodes.Get(j)));
            SetSymmetricMetric(&metrics, i, j, linkMetric);
        }
    }
}

} // namespace ns3
