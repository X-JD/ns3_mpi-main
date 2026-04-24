/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ns3/core-module.h"
#include "ns3/dynamic-module.h"
#include "ns3/internet-module.h"
#include "ns3/ipv4-static-routing-helper.h"
#include "ns3/manager-module.h"
#include "ns3/mobility-module.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-probe-helper.h"
#include "ns3/ospf-readonly-bridge-helper.h"
#include "ns3/parameter-config.h"
#include "ns3/satellite-network-module.h"
#include "ns3/simulator-parameter-module.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace ns3;

namespace
{

struct StaticRoutingProbe
{
    uint32_t totalSatellites{0};
    uint32_t satellitesWithStatic{0};
    std::vector<uint32_t> missingSatIds;
};

struct MappingValidationStats
{
    uint32_t totalGatewayRoutes{0};
    uint32_t satNextHopRoutes{0};
    uint32_t ifaceToNeighborResolved{0};
    uint32_t nextHopToNeighborResolved{0};
    uint32_t neighborResolutionAgreed{0};
    uint32_t neighborPortResolved{0};
    uint32_t plus6RuleMatchedWithIfIndex{0};
    uint32_t neighborPortMissing{0};
};

struct RouterNextHopValidationStats
{
    uint32_t totalNextHops{0};
    uint32_t ifaceToNeighborResolved{0};
    uint32_t nextHopToNeighborResolved{0};
    uint32_t neighborResolutionAgreed{0};
    uint32_t neighborPortResolved{0};
    uint32_t plus6RuleMatchedWithIfIndex{0};
    uint32_t neighborPortMissing{0};
};

struct RouteExportStats
{
    uint32_t totalRoutes{0};
    uint32_t directRoutes{0};
    uint32_t gatewayRoutes{0};
};

uint64_t
HashRouteEntries(const std::vector<OspfApp::ExportedRouteEntry>& routes)
{
    std::vector<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, bool, bool>> normalized;
    normalized.reserve(routes.size());
    for (const auto& route : routes)
    {
        normalized.emplace_back(route.dest.Get(),
                                route.mask.Get(),
                                route.gateway.Get(),
                                route.interfaceIndex,
                                route.metric,
                                route.isHost,
                                route.isGateway);
    }
    std::sort(normalized.begin(), normalized.end());

    uint64_t hash = 1469598103934665603ULL;
    for (const auto& item : normalized)
    {
        const uint64_t values[] = {
            static_cast<uint64_t>(std::get<0>(item)),
            static_cast<uint64_t>(std::get<1>(item)),
            static_cast<uint64_t>(std::get<2>(item)),
            static_cast<uint64_t>(std::get<3>(item)),
            static_cast<uint64_t>(std::get<4>(item)),
            static_cast<uint64_t>(std::get<5>(item)),
            static_cast<uint64_t>(std::get<6>(item))};
        for (uint64_t value : values)
        {
            hash ^= value;
            hash *= 1099511628211ULL;
        }
    }
    return hash;
}

Ptr<OspfApp>
FindOspfApp(Ptr<Node> node)
{
    if (!node)
    {
        return nullptr;
    }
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

StaticRoutingProbe
ProbeStaticRoutingAvailability(const NodeContainer& satellites)
{
    StaticRoutingProbe result;
    result.totalSatellites = satellites.GetN();

    Ipv4StaticRoutingHelper helper;
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        Ptr<Ipv4> ipv4 = sat ? sat->GetObject<Ipv4>() : nullptr;
        Ptr<Ipv4StaticRouting> routing = ipv4 ? helper.GetStaticRouting(ipv4) : nullptr;
        if (routing)
        {
            ++result.satellitesWithStatic;
        }
        else if (sat)
        {
            result.missingSatIds.push_back(sat->GetId());
        }
    }
    return result;
}

std::vector<std::vector<uint32_t>>
BuildParticipatingIslInterfaces(
    const NodeContainer& satellites,
    const Graph& graph,
    const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe)
{
    std::vector<std::vector<uint32_t>> participatingIfs(satellites.GetN());
    std::unordered_set<uint32_t> satelliteNodeIds;
    satelliteNodeIds.reserve(satellites.GetN());
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        if (sat)
        {
            satelliteNodeIds.insert(sat->GetId());
        }
    }

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        if (!sat)
        {
            continue;
        }

        const uint32_t satId = sat->GetId();
        std::unordered_set<uint32_t> effectiveSatNeighbors;
        for (const auto& [neighborId, weight] : graph.getNeighbors(static_cast<int>(satId)))
        {
            (void)weight;
            if (satelliteNodeIds.find(static_cast<uint32_t>(neighborId)) != satelliteNodeIds.end())
            {
                effectiveSatNeighbors.insert(static_cast<uint32_t>(neighborId));
            }
        }

        auto ifMapIt = neighborProbe.satIfaceToNeighborSat.find(satId);
        if (ifMapIt == neighborProbe.satIfaceToNeighborSat.end())
        {
            continue;
        }

        for (const auto& [ifIndex, neighborSatId] : ifMapIt->second)
        {
            if (effectiveSatNeighbors.find(neighborSatId) != effectiveSatNeighbors.end())
            {
                participatingIfs[i].push_back(ifIndex);
            }
        }
        std::sort(participatingIfs[i].begin(), participatingIfs[i].end());
    }

    return participatingIfs;
}

OspfApp::MetricsAdjList
BuildSatelliteMetricsFromRealTopology(const NodeContainer& satellites, uint32_t islMetric, uint32_t nonSatMetric)
{
    OspfApp::MetricsAdjList metrics(satellites.GetN());
    std::unordered_set<uint32_t> satelliteNodeIds;
    satelliteNodeIds.reserve(satellites.GetN());
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        if (sat)
        {
            satelliteNodeIds.insert(sat->GetId());
        }
    }

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        if (!sat)
        {
            continue;
        }
        const uint32_t satId = sat->GetId();
        if (satId >= metrics.size())
        {
            NS_FATAL_ERROR("Satellite nodeId out of metrics range: nodeId="
                           << satId << " metrics.size=" << metrics.size());
        }

        std::unordered_set<uint32_t> insertedNeighbors;
        // Keep self metric non-zero because the current OSPF helper's
        // per-interface metric precheck can observe same-node peers on shared
        // GSL-style channels in the real DGM topology.
        metrics[satId].push_back(std::make_pair(satId, nonSatMetric));
        insertedNeighbors.insert(satId);

        for (uint32_t d = 0; d < sat->GetNDevices(); ++d)
        {
            Ptr<NetDevice> localDev = sat->GetDevice(d);
            if (!localDev || !localDev->IsPointToPoint())
            {
                continue;
            }

            Ptr<Channel> ch = localDev->GetChannel();
            if (!ch)
            {
                continue;
            }
            for (uint32_t c = 0; c < ch->GetNDevices(); ++c)
            {
                Ptr<NetDevice> remoteDev = ch->GetDevice(c);
                if (!remoteDev || remoteDev == localDev)
                {
                    continue;
                }

                Ptr<Node> remoteNode = remoteDev->GetNode();
                if (!remoteNode)
                {
                    continue;
                }

                const uint32_t remoteId = remoteNode->GetId();
                if (insertedNeighbors.find(remoteId) != insertedNeighbors.end())
                {
                    continue;
                }

                const bool isSatelliteNeighbor =
                    satelliteNodeIds.find(remoteId) != satelliteNodeIds.end();
                const uint32_t metric = isSatelliteNeighbor ? islMetric : nonSatMetric;
                metrics[satId].push_back(std::make_pair(remoteId, metric));
                insertedNeighbors.insert(remoteId);
            }
        }
    }

    return metrics;
}

void
CaptureRouteSignatures(const NodeContainer& satellites, std::unordered_map<uint32_t, uint64_t>* out)
{
    if (!out)
    {
        return;
    }
    out->clear();
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        Ptr<OspfApp> app = FindOspfApp(sat);
        if (!app)
        {
            continue;
        }
        (*out)[sat->GetId()] = HashRouteEntries(app->ExportRoutes());
    }
}

bool
FindNeighborByNextHopIp(const std::vector<std::pair<Ipv4Address, uint32_t>>& nextHopMap,
                        Ipv4Address gateway,
                        uint32_t* neighborSatId)
{
    for (const auto& [nextHopIp, neighborSat] : nextHopMap)
    {
        if (nextHopIp == gateway)
        {
            if (neighborSatId)
            {
                *neighborSatId = neighborSat;
            }
            return true;
        }
    }
    return false;
}

MappingValidationStats
ValidateRouteMappingChain(
    const NodeContainer& satellites,
    const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe,
    const std::vector<std::unordered_map<uint32_t, uint32_t>>& neighborPortMaps)
{
    MappingValidationStats stats;

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        Ptr<OspfApp> app = FindOspfApp(sat);
        if (!sat || !app)
        {
            continue;
        }

        const uint32_t satId = sat->GetId();
        const auto routes = app->ExportRoutes();
        for (const auto& route : routes)
        {
            if (!route.isGateway || route.gateway == Ipv4Address("0.0.0.0"))
            {
                continue;
            }
            ++stats.totalGatewayRoutes;

            uint32_t neighborByIf = UINT32_MAX;
            bool hasNeighborByIf = false;
            auto satIfMapIt = neighborProbe.satIfaceToNeighborSat.find(satId);
            if (satIfMapIt != neighborProbe.satIfaceToNeighborSat.end())
            {
                auto ifIt = satIfMapIt->second.find(route.interfaceIndex);
                if (ifIt != satIfMapIt->second.end())
                {
                    hasNeighborByIf = true;
                    neighborByIf = ifIt->second;
                    ++stats.ifaceToNeighborResolved;
                }
            }

            uint32_t neighborByIp = UINT32_MAX;
            bool hasNeighborByIp = false;
            auto satNextHopMapIt = neighborProbe.satNextHopToNeighborSat.find(satId);
            if (satNextHopMapIt != neighborProbe.satNextHopToNeighborSat.end())
            {
                hasNeighborByIp =
                    FindNeighborByNextHopIp(satNextHopMapIt->second, route.gateway, &neighborByIp);
                if (hasNeighborByIp)
                {
                    ++stats.nextHopToNeighborResolved;
                    ++stats.satNextHopRoutes;
                }
            }

            if (hasNeighborByIf && hasNeighborByIp && neighborByIf == neighborByIp)
            {
                ++stats.neighborResolutionAgreed;
            }

            uint32_t neighborSatId = UINT32_MAX;
            if (hasNeighborByIf)
            {
                neighborSatId = neighborByIf;
            }
            else if (hasNeighborByIp)
            {
                neighborSatId = neighborByIp;
            }
            else
            {
                continue;
            }

            if (satId >= neighborPortMaps.size())
            {
                ++stats.neighborPortMissing;
                continue;
            }

            auto portIt = neighborPortMaps[satId].find(neighborSatId);
            if (portIt == neighborPortMaps[satId].end())
            {
                ++stats.neighborPortMissing;
                continue;
            }

            ++stats.neighborPortResolved;
            const uint32_t neighborPortBase = portIt->second;
            const uint32_t flowOutPortUsingPlus6 = neighborPortBase + 6;
            if (route.interfaceIndex == flowOutPortUsingPlus6 + 1)
            {
                ++stats.plus6RuleMatchedWithIfIndex;
            }
        }
    }

    return stats;
}

RouterNextHopValidationStats
ValidateRouterNextHopMappingChain(
    const NodeContainer& satellites,
    const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe,
    const std::vector<std::unordered_map<uint32_t, uint32_t>>& neighborPortMaps)
{
    RouterNextHopValidationStats stats;

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        Ptr<OspfApp> app = FindOspfApp(sat);
        if (!sat || !app)
        {
            continue;
        }

        const uint32_t satId = sat->GetId();
        for (const auto& nextHop : app->ExportRouterNextHops())
        {
            ++stats.totalNextHops;

            uint32_t neighborByIf = UINT32_MAX;
            bool hasNeighborByIf = false;
            auto satIfMapIt = neighborProbe.satIfaceToNeighborSat.find(satId);
            if (satIfMapIt != neighborProbe.satIfaceToNeighborSat.end())
            {
                auto ifIt = satIfMapIt->second.find(nextHop.interfaceIndex);
                if (ifIt != satIfMapIt->second.end())
                {
                    hasNeighborByIf = true;
                    neighborByIf = ifIt->second;
                    ++stats.ifaceToNeighborResolved;
                }
            }

            uint32_t neighborByIp = UINT32_MAX;
            bool hasNeighborByIp = false;
            auto satNextHopMapIt = neighborProbe.satNextHopToNeighborSat.find(satId);
            if (satNextHopMapIt != neighborProbe.satNextHopToNeighborSat.end())
            {
                hasNeighborByIp = FindNeighborByNextHopIp(
                    satNextHopMapIt->second, nextHop.gateway, &neighborByIp);
                if (hasNeighborByIp)
                {
                    ++stats.nextHopToNeighborResolved;
                }
            }

            if (hasNeighborByIf && hasNeighborByIp && neighborByIf == neighborByIp)
            {
                ++stats.neighborResolutionAgreed;
            }

            uint32_t neighborSatId = UINT32_MAX;
            if (hasNeighborByIf)
            {
                neighborSatId = neighborByIf;
            }
            else if (hasNeighborByIp)
            {
                neighborSatId = neighborByIp;
            }
            else
            {
                continue;
            }

            if (satId >= neighborPortMaps.size())
            {
                ++stats.neighborPortMissing;
                continue;
            }

            auto portIt = neighborPortMaps[satId].find(neighborSatId);
            if (portIt == neighborPortMaps[satId].end())
            {
                ++stats.neighborPortMissing;
                continue;
            }

            ++stats.neighborPortResolved;
            const uint32_t flowOutPort = portIt->second + 6;
            if (nextHop.interfaceIndex == flowOutPort + 1)
            {
                ++stats.plus6RuleMatchedWithIfIndex;
            }
        }
    }

    return stats;
}

RouteExportStats
ClassifyExportRoutes(const NodeContainer& satellites)
{
    RouteExportStats stats;
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<OspfApp> app = FindOspfApp(satellites.Get(i));
        if (!app)
        {
            continue;
        }
        for (const auto& route : app->ExportRoutes())
        {
            ++stats.totalRoutes;
            if (route.isGateway && route.gateway != Ipv4Address("0.0.0.0"))
            {
                ++stats.gatewayRoutes;
            }
            else
            {
                ++stats.directRoutes;
            }
        }
    }
    return stats;
}

void
WriteInterfaceScopeReport(
    const NodeContainer& satellites, const std::filesystem::path& outputDir)
{
    std::ofstream out(outputDir / "interface-scope.txt", std::ios::trunc);
    if (!out.is_open())
    {
        return;
    }

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        Ptr<OspfApp> app = FindOspfApp(sat);
        if (!sat || !app)
        {
            continue;
        }

        const auto participating = app->GetParticipatingInterfaces();
        out << "satIndex=" << i << " satNodeId=" << sat->GetId() << " area=" << app->GetArea()
            << " isAbr=" << (app->IsAbr() ? "true" : "false") << " participatingIfs=";
        for (size_t idx = 0; idx < participating.size(); ++idx)
        {
            const uint32_t ifIndex = participating[idx];
            out << ifIndex << "(area=" << app->GetInterfaceArea(ifIndex) << ")";
            if (idx + 1 < participating.size())
            {
                out << ",";
            }
        }
        out << std::endl;
    }
}

void
WriteRouterNextHopSamples(const NodeContainer& satellites, uint32_t orbitSat, const std::filesystem::path& outputDir)
{
    std::ofstream out(outputDir / "router-next-hop-samples.txt", std::ios::trunc);
    if (!out.is_open())
    {
        return;
    }

    std::set<uint32_t> selected;
    if (satellites.GetN() > 0)
    {
        selected.insert(0);
    }
    if (orbitSat > 0 && orbitSat < satellites.GetN())
    {
        selected.insert(orbitSat);
    }
    if (orbitSat > 0 && (2 * orbitSat) < satellites.GetN())
    {
        selected.insert(2 * orbitSat);
    }
    if (satellites.GetN() > 0)
    {
        selected.insert(satellites.GetN() - 1);
    }

    for (uint32_t index : selected)
    {
        Ptr<Node> sat = satellites.Get(index);
        Ptr<OspfApp> app = FindOspfApp(sat);
        if (!sat || !app)
        {
            continue;
        }

        const auto nextHops = app->ExportRouterNextHops();
        out << "satIndex=" << index << " satNodeId=" << sat->GetId()
            << " nextHopCount=" << nextHops.size() << " area=" << app->GetArea()
            << " isAbr=" << (app->IsAbr() ? "true" : "false") << std::endl;
        uint32_t printed = 0;
        for (const auto& nextHop : nextHops)
        {
            if (printed >= 8)
            {
                break;
            }
            out << "  routerId=" << nextHop.routerId << " gateway=" << nextHop.gateway
                << " ifIndex=" << nextHop.interfaceIndex << " metric=" << nextHop.metric
                << std::endl;
            ++printed;
        }
    }
}

void
WriteNeighborDiagnostics(const NodeContainer& satellites, uint32_t orbitSat, const std::filesystem::path& outputDir)
{
    std::ofstream out(outputDir / "neighbor-diagnostics.txt", std::ios::trunc);
    if (!out.is_open())
    {
        return;
    }

    std::set<uint32_t> selected;
    if (satellites.GetN() > 0)
    {
        selected.insert(0);
    }
    if (orbitSat > 0 && orbitSat < satellites.GetN())
    {
        selected.insert(orbitSat);
    }
    if (orbitSat > 0 && (2 * orbitSat) < satellites.GetN())
    {
        selected.insert(2 * orbitSat);
    }
    if (satellites.GetN() > 0)
    {
        selected.insert(satellites.GetN() - 1);
    }

    for (uint32_t index : selected)
    {
        Ptr<Node> sat = satellites.Get(index);
        Ptr<OspfApp> app = FindOspfApp(sat);
        if (!sat || !app)
        {
            continue;
        }

        const auto neighbors = app->ExportNeighborsStructured();
        const auto lsdb = app->GetLsdb();
        const auto l1 = app->GetL1SummaryLsdb();
        const auto l2 = app->GetL2SummaryLsdb();
        out << "satIndex=" << index << " satNodeId=" << sat->GetId()
            << " neighborCount=" << neighbors.size() << " routerLsdbSize=" << lsdb.size()
            << " l1SummarySize=" << l1.size() << " l2SummarySize=" << l2.size()
            << " nextHopCount=" << app->ExportRouterNextHops().size() << std::endl;
        uint32_t printed = 0;
        for (const auto& neighbor : neighbors)
        {
            if (printed >= 8)
            {
                break;
            }
            out << "  ifIndex=" << neighbor.interfaceIndex << " routerId=" << neighbor.routerId
                << " ip=" << neighbor.ipAddress << " area=" << neighbor.area
                << " state=" << neighbor.state << std::endl;
            ++printed;
        }
    }
}

void
WriteRouteSamples(const NodeContainer& satellites,
                  uint32_t orbitSat,
                  const std::filesystem::path& outputDir)
{
    std::ofstream out(outputDir / "route-samples.txt", std::ios::trunc);
    if (!out.is_open())
    {
        return;
    }

    std::vector<uint32_t> abrIndices;
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<OspfApp> app = FindOspfApp(satellites.Get(i));
        if (app && app->IsAbr())
        {
            abrIndices.push_back(i);
        }
    }

    std::set<uint32_t> selected;
    if (satellites.GetN() > 0)
    {
        selected.insert(0);
    }
    if (orbitSat > 0 && orbitSat < satellites.GetN())
    {
        selected.insert(orbitSat);
    }
    if (orbitSat > 0 && (2 * orbitSat) < satellites.GetN())
    {
        selected.insert(2 * orbitSat);
    }
    if (!abrIndices.empty())
    {
        selected.insert(abrIndices.front());
        selected.insert(abrIndices.back());
    }

    out << "Selected satellite route samples (including ABR when available)" << std::endl;
    for (uint32_t index : selected)
    {
        Ptr<Node> sat = satellites.Get(index);
        Ptr<OspfApp> app = FindOspfApp(sat);
        if (!sat || !app)
        {
            continue;
        }

        out << "satIndex=" << index << " satNodeId=" << sat->GetId()
            << " area=" << app->GetArea() << " isAbr=" << (app->IsAbr() ? "true" : "false")
            << std::endl;

        const auto routes = app->ExportRoutes();
        out << "  routeCount=" << routes.size() << std::endl;
        uint32_t printed = 0;
        for (const auto& route : routes)
        {
            if (printed >= 8)
            {
                break;
            }
            out << "    dest=" << route.dest << "/" << route.mask << " gw=" << route.gateway
                << " ifIndex=" << route.interfaceIndex << " metric=" << route.metric
                << " isHost=" << route.isHost << " isGateway=" << route.isGateway << std::endl;
            ++printed;
        }
    }
}

} // namespace

int
main(int argc, char* argv[])
{
    std::string configFile = "scratch/config_DGM300.json";
    std::string businessFile = "scratch/routing_output.txt";
    double runSeconds = 30.0;
    uint32_t islMetric = 10;
    uint32_t nonSatMetric = 1000;
    bool installMyRoutingBeforeRun = false;

    CommandLine cmd(__FILE__);
    cmd.AddValue("configFile", "DGM config json file", configFile);
    cmd.AddValue("businessFile", "Routing output file used only for readonly business metadata probing", businessFile);
    cmd.AddValue("runSeconds", "Simulation duration for OSPF probe", runSeconds);
    cmd.AddValue("islMetric", "Uniform metric applied to ISL links", islMetric);
    cmd.AddValue("nonSatMetric",
                 "Metric for satellite->(user/gateway/nocc) p2p links in OSPF install precheck",
                 nonSatMetric);
    cmd.AddValue("installMyRoutingBeforeRun",
                 "If true, call SetRoutingProtocol(MyRouting) before OSPF convergence. "
                 "If false, defer it until after the probe run.",
                 installMyRoutingBeforeRun);
    cmd.Parse(argc, argv);

    std::filesystem::path outputDir = "results/ospf-dgm-real-probe";
    std::filesystem::create_directories(outputDir);

    ConstellationConfig DGM;
    UserConfig user;
    GatewayConfig gateway;
    std::vector<Coordinate3D> gatewayCoords;
    Vector noccLocation;
    BusinessConfig business;
    uint32_t numBusinesses = 0;
    uint32_t slotDuration = 0;
    uint32_t slotTime = 0;
    double simulateEnd = 0.0;
    std::string algoType;
    int orbitNum = 0;
    int orbitSat = 0;
    LoadConfigFromFile(configFile,
                       DGM,
                       user,
                       gateway,
                       gatewayCoords,
                       noccLocation,
                       business,
                       numBusinesses,
                       slotDuration,
                       slotTime,
                       simulateEnd,
                       algoType,
                       orbitNum,
                       orbitSat);

    PosList gatewayPosList;
    gatewayPosList.reserve(gatewayCoords.size());
    for (const auto& coord : gatewayCoords)
    {
        gatewayPosList.emplace_back(coord.lon, coord.lat, coord.height);
    }

    if (orbitNum <= 0 || orbitSat <= 0)
    {
        std::cerr << "Invalid orbit configuration from " << configFile << std::endl;
        return 1;
    }

    SatelliteManagerHelper satMgr;
    NodeContainer satellitesDgm = satMgr.GenerateSat(DGM.tle);
    satMgr.AssignSystemId(satellitesDgm, DGM.orbitNum, DGM.orbitSat, 1);
    NodeContainer satellites;
    satellites.Add(satellitesDgm);
    NodeContainer satellitesHaveGsl;
    satellitesHaveGsl.Add(satellitesDgm);

    UserManagerHelper userMgr;
    userMgr.SetUserDistribution(user.totalUser, uniform);
    userMgr.SetUserPosList(user.userPositions);
    userMgr.SetGate(static_cast<double>(gatewayPosList.size()), gatewayPosList);
    userMgr.SetGatewayBps(DataRate(gateway.uplink), DataRate(gateway.downlink));
    userMgr.SetUserLinkRate(DataRate("500Mbps"));
    NodeContainer users = userMgr.GenerateUser();
    NodeContainer gateways = userMgr.GenerateGateway();
    NodeContainer nocc = userMgr.GenerateNOCC(noccLocation.x, noccLocation.y, noccLocation.z);

    NodeContainer allNodes;
    allNodes.Add(satellites);
    allNodes.Add(users);
    allNodes.Add(gateways);
    allNodes.Add(nocc);

    NetDeviceContainer gsl = userMgr.GenerateGSLLink(satellitesHaveGsl, users, gateways);
    NetDeviceContainer gnl = userMgr.GenerateGNLink(gateways, nocc);
    NetDeviceContainer islDgm = satMgr.GenerateLink(satellitesDgm, DGM);
    std::vector<std::map<Direction, uint32_t>> portMaps = satMgr.GetPortMaps();
    std::vector<std::unordered_map<uint32_t, uint32_t>> neighborPortMaps = satMgr.GetNeighborPortMaps();

    Ipv4AddressHelper address;
    address.SetBase("10.1.0.0", "255.255.0.0");
    userMgr.AssignGSLIp(gsl, address);
    address.SetBase("100.1.0.0", "255.255.0.0");
    userMgr.AssignGNLIp(gnl, address);
    address.SetBase("192.2.0.0", "255.255.0.0");
    satMgr.AssignISLIP(islDgm, address);

    Graph graph = GenerateGraphDGM(satellites, users, gateways, nocc, orbitNum, orbitSat, DGM.phaseFactor, DGM.interOrbitLinkCount);
    const auto physicalNeighborProbe = OspfProbeHelper::ProbeSatelliteNeighborMappings(satellites);
    const auto participatingIfs =
        BuildParticipatingIslInterfaces(satellites, graph, physicalNeighborProbe);

    const auto userMap = graph.GetUserToSatelliteMap();
    const auto gatewayMap = graph.GetGatewayToSatelliteMap();
    uint32_t usersMissingMapping = 0;
    uint32_t gatewaysMissingMapping = 0;
    for (uint32_t i = 0; i < users.GetN(); ++i)
    {
        if (userMap.find(users.Get(i)->GetId()) == userMap.end())
        {
            ++usersMissingMapping;
        }
    }
    for (uint32_t i = 0; i < gateways.GetN(); ++i)
    {
        if (gatewayMap.find(gateways.Get(i)->GetId()) == gatewayMap.end())
        {
            ++gatewaysMissingMapping;
        }
    }

    StaticRoutingProbe staticBefore = ProbeStaticRoutingAvailability(satellites);

    OspfAppHelper ospfHelper;
    ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(1.0)));
    ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(4.0)));
    ospfHelper.SetAttribute("LSUInterval", TimeValue(Seconds(1.0)));
    OspfApp::MetricsAdjList metrics = BuildSatelliteMetricsFromRealTopology(satellites, islMetric, nonSatMetric);
    ApplicationContainer ospfApps;
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        ospfApps.Add(ospfHelper.Install(satellites.Get(i), participatingIfs[i]));
    }
    OspfApp::UpdateAllNodesMetrices(ospfApps, satellites, &metrics);

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<OspfApp> app = FindOspfApp(satellites.Get(i));
        if (!app)
        {
            continue;
        }
        const uint32_t areaId = static_cast<uint32_t>(i / static_cast<uint32_t>(orbitSat)) + 1;
        app->SetArea(areaId);
    }
    ospfHelper.ConfigureInterfaceAreasFromPartitions(satellites);
    ospfApps.Start(Seconds(1.0));
    ospfApps.Stop(Seconds(runSeconds + 1.0));

    NoccManagerHelper noccMgr;
    StaticRoutingProbe staticAfterMyRouting;
    if (installMyRoutingBeforeRun)
    {
        noccMgr.SetRoutingProtocol(satellites, users, gateways, nocc);
        staticAfterMyRouting = ProbeStaticRoutingAvailability(satellites);
    }

    std::unordered_map<uint32_t, uint64_t> routeSigSnapshot1;
    std::unordered_map<uint32_t, uint64_t> routeSigSnapshot2;
    const double snap1 = std::max(2.0, runSeconds - 6.0);
    const double snap2 = std::max(3.0, runSeconds - 1.0);
    Simulator::Schedule(Seconds(snap1), &CaptureRouteSignatures, satellites, &routeSigSnapshot1);
    Simulator::Schedule(Seconds(snap2), &CaptureRouteSignatures, satellites, &routeSigSnapshot2);

    Simulator::Stop(Seconds(runSeconds));
    Simulator::Run();

    if (!installMyRoutingBeforeRun)
    {
        noccMgr.SetRoutingProtocol(satellites, users, gateways, nocc);
        staticAfterMyRouting = ProbeStaticRoutingAvailability(satellites);
    }

    const auto neighborProbe = OspfProbeHelper::ProbeSatelliteNeighborMappings(satellites);
    const auto mappingStats = ValidateRouteMappingChain(satellites, neighborProbe, neighborPortMaps);
    const auto routerNextHopStats =
        ValidateRouterNextHopMappingChain(satellites, neighborProbe, neighborPortMaps);
    const auto routeExportStats = ClassifyExportRoutes(satellites);
    const auto bridgeTable =
        OspfReadonlyBridgeHelper::BuildBridgeTable(satellites, neighborProbe, neighborPortMaps);
    const auto routingMetadata = OspfReadonlyBridgeHelper::LoadRoutingMetadataFromFile(
        businessFile,
        satellites.GetN(),
        users.GetN(),
        gateways.GetN(),
        allNodes.GetN());
    const auto candidateSummary = OspfReadonlyBridgeHelper::BuildCandidateBusinessPaths(
        routingMetadata.businesses,
        routingMetadata.staticPaths,
        bridgeTable,
        userMap,
        gatewayMap,
        satellites.GetN(),
        users.GetN(),
        gateways.GetN(),
        nullptr,
        200);

    std::ofstream routeCountOut(outputDir / "per-satellite-route-counts.txt", std::ios::trunc);
    uint32_t abrCount = 0;
    uint64_t totalRouteCount = 0;
    uint32_t areaLsdbAppCount = 0;
    uint64_t totalAreaLsdbEntries = 0;
    uint64_t totalAreaLsdbLinks = 0;
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        Ptr<OspfApp> app = FindOspfApp(sat);
        if (!sat || !app)
        {
            continue;
        }
        auto routes = app->ExportRoutes();
        const bool isAbr = app->IsAbr();
        if (isAbr)
        {
            ++abrCount;
        }
        totalRouteCount += routes.size();
        const auto areaLsdb = app->GetAreaLsdb();
        if (!areaLsdb.empty())
        {
            ++areaLsdbAppCount;
        }
        totalAreaLsdbEntries += areaLsdb.size();
        for (const auto& [areaId, lsa] : areaLsdb)
        {
            (void)areaId;
            totalAreaLsdbLinks += lsa.second->GetNLink();
        }
        routeCountOut << "satIndex=" << i << " satNodeId=" << sat->GetId() << " area="
                      << app->GetArea() << " isAbr=" << (isAbr ? "true" : "false")
                      << " routeCount=" << routes.size() << std::endl;

        if (i < 3)
        {
            app->PrintRouting(outputDir, "sat-" + std::to_string(sat->GetId()) + ".print-routing.txt");
        }
    }
    routeCountOut.close();

    WriteRouteSamples(satellites, static_cast<uint32_t>(orbitSat), outputDir);
    WriteInterfaceScopeReport(satellites, outputDir);
    WriteRouterNextHopSamples(satellites, static_cast<uint32_t>(orbitSat), outputDir);
    WriteNeighborDiagnostics(satellites, static_cast<uint32_t>(orbitSat), outputDir);
    {
        std::ofstream bridgeOut(outputDir / "readonly-bridge-table.txt", std::ios::trunc);
        OspfReadonlyBridgeHelper::WriteBridgeTableSummary(bridgeTable, bridgeOut, 30);
    }
    OspfReadonlyBridgeHelper::WriteCandidatePathsFile(candidateSummary,
                                                      outputDir / "readonly-candidate-business-paths.txt",
                                                      200);

    bool signaturesStable = true;
    if (routeSigSnapshot1.size() != routeSigSnapshot2.size() || routeSigSnapshot1.empty())
    {
        signaturesStable = false;
    }
    else
    {
        for (const auto& [satId, sig1] : routeSigSnapshot1)
        {
            auto it = routeSigSnapshot2.find(satId);
            if (it == routeSigSnapshot2.end() || it->second != sig1)
            {
                signaturesStable = false;
                break;
            }
        }
    }

    std::ofstream summary(outputDir / "summary.txt", std::ios::trunc);
    summary << "=== OSPF DGM Real Probe Summary ===" << std::endl;
    summary << "configFile=" << configFile << std::endl;
    summary << "businessFile=" << businessFile << std::endl;
    summary << "satellites=" << satellites.GetN() << " users=" << users.GetN()
            << " gateways=" << gateways.GetN() << " nocc=" << nocc.GetN() << std::endl;
    summary << "runSeconds=" << runSeconds << " orbitNum=" << orbitNum << " orbitSat=" << orbitSat
            << " interOrbitLinkCount=" << DGM.interOrbitLinkCount << std::endl;
    summary << "ospfAppsInstalled=" << ospfApps.GetN() << std::endl;
    summary << "abrCount=" << abrCount << std::endl;
    summary << "totalExportedRoutes=" << totalRouteCount << std::endl;
    summary << "areaLsdbAppCount=" << areaLsdbAppCount << std::endl;
    summary << "totalAreaLsdbEntries=" << totalAreaLsdbEntries << std::endl;
    summary << "totalAreaLsdbLinks=" << totalAreaLsdbLinks << std::endl;
    summary << "classifiedDirectRoutes=" << routeExportStats.directRoutes << std::endl;
    summary << "classifiedGatewayRoutes=" << routeExportStats.gatewayRoutes << std::endl;
    summary << "routeSignaturesStableBetweenSnapshots=" << (signaturesStable ? "true" : "false")
            << " snapshot1Size=" << routeSigSnapshot1.size()
            << " snapshot2Size=" << routeSigSnapshot2.size() << std::endl;
    summary << std::endl;

    summary << "[InstallOrderProbe]" << std::endl;
    summary << "installMyRoutingBeforeRun=" << (installMyRoutingBeforeRun ? "true" : "false")
            << std::endl;
    summary << "staticRoutingBeforeMyRouting="
            << staticBefore.satellitesWithStatic << "/" << staticBefore.totalSatellites << std::endl;
    summary << "staticRoutingAfterMyRouting="
            << staticAfterMyRouting.satellitesWithStatic << "/"
            << staticAfterMyRouting.totalSatellites << std::endl;
    summary << "canInstallOspfAfterMyRouting="
            << ((staticAfterMyRouting.satellitesWithStatic == staticAfterMyRouting.totalSatellites)
                    ? "true"
                    : "false")
            << std::endl;
    summary << std::endl;

    summary << "[NeighborMappingProbe]" << std::endl;
    OspfProbeHelper::PrintNeighborMappingSummary(neighborProbe, summary, 8);
    summary << std::endl;

    summary << "[RouteMappingChainProbe]" << std::endl;
    summary << "totalGatewayRoutes=" << mappingStats.totalGatewayRoutes << std::endl;
    summary << "satNextHopRoutes=" << mappingStats.satNextHopRoutes << std::endl;
    summary << "ifaceToNeighborResolved=" << mappingStats.ifaceToNeighborResolved << std::endl;
    summary << "nextHopToNeighborResolved=" << mappingStats.nextHopToNeighborResolved << std::endl;
    summary << "neighborResolutionAgreed=" << mappingStats.neighborResolutionAgreed << std::endl;
    summary << "neighborPortResolved=" << mappingStats.neighborPortResolved << std::endl;
    summary << "plus6RuleMatchedWithIfIndex=" << mappingStats.plus6RuleMatchedWithIfIndex
            << std::endl;
    summary << "neighborPortMissing=" << mappingStats.neighborPortMissing << std::endl;
    summary << std::endl;

    summary << "[RouterNextHopProbe]" << std::endl;
    summary << "totalRouterNextHops=" << routerNextHopStats.totalNextHops << std::endl;
    summary << "ifaceToNeighborResolved=" << routerNextHopStats.ifaceToNeighborResolved << std::endl;
    summary << "nextHopToNeighborResolved=" << routerNextHopStats.nextHopToNeighborResolved
            << std::endl;
    summary << "neighborResolutionAgreed=" << routerNextHopStats.neighborResolutionAgreed
            << std::endl;
    summary << "neighborPortResolved=" << routerNextHopStats.neighborPortResolved << std::endl;
    summary << "plus6RuleMatchedWithIfIndex=" << routerNextHopStats.plus6RuleMatchedWithIfIndex
            << std::endl;
    summary << "neighborPortMissing=" << routerNextHopStats.neighborPortMissing << std::endl;
    summary << std::endl;

    summary << "[ReadonlyBridgeInput]" << std::endl;
    summary << "routingMetadataParsedLines=" << routingMetadata.parsedLines << std::endl;
    summary << "routingMetadataSkippedLines=" << routingMetadata.skippedLines << std::endl;
    summary << "routingMetadataBusinesses=" << routingMetadata.businesses.size() << std::endl;
    OspfReadonlyBridgeHelper::WriteBridgeTableSummary(bridgeTable, summary, 8);
    summary << std::endl;

    OspfReadonlyBridgeHelper::WriteCandidateSummary(candidateSummary, summary, 12);
    summary << std::endl;

    summary << "[GraphAccessMappingProbe]" << std::endl;
    summary << "graphUserToSatelliteMapSize=" << userMap.size() << std::endl;
    summary << "graphGatewayToSatelliteMapSize=" << gatewayMap.size() << std::endl;
    summary << "usersMissingMapping=" << usersMissingMapping << std::endl;
    summary << "gatewaysMissingMapping=" << gatewaysMissingMapping << std::endl;
    summary << "mappingDataStructure=single_map_not_candidate_set" << std::endl;
    summary << std::endl;

    summary << "[PortMapProbe]" << std::endl;
    summary << "portMapsSize=" << portMaps.size() << std::endl;
    summary << "neighborPortMapsSize=" << neighborPortMaps.size() << std::endl;
    summary.close();

    std::cout << "OSPF DGM real probe completed. Summary: "
              << (outputDir / "summary.txt") << std::endl;
    std::cout << "Per-satellite route counts: "
              << (outputDir / "per-satellite-route-counts.txt") << std::endl;
    std::cout << "Route samples: " << (outputDir / "route-samples.txt") << std::endl;
    std::cout << "Interface scope: " << (outputDir / "interface-scope.txt") << std::endl;
    std::cout << "Router next-hop samples: " << (outputDir / "router-next-hop-samples.txt")
              << std::endl;
    std::cout << "Neighbor diagnostics: " << (outputDir / "neighbor-diagnostics.txt")
              << std::endl;
    std::cout << "Readonly bridge table: " << (outputDir / "readonly-bridge-table.txt")
              << std::endl;
    std::cout << "Readonly candidate business paths: "
              << (outputDir / "readonly-candidate-business-paths.txt") << std::endl;

    Simulator::Destroy();
    return 0;
}
