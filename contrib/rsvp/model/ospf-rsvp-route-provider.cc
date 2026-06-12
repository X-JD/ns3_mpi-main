/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
#include "ospf-rsvp-route-provider.h"

#include "ns3/channel.h"
#include "ns3/ipv4.h"
#include "ns3/ipv4-routing-table-entry.h"
#include "ns3/log.h"
#include "ns3/net-device.h"
#include "ns3/node.h"
#include "ns3/node-list.h"
#include "ns3/ospf-app.h"

#include <algorithm>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <sstream>
#include <tuple>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("OspfRsvpRouteProvider");

NS_OBJECT_ENSURE_REGISTERED(OspfRsvpRouteProvider);

std::string
ToString(OspfRsvpPathSource source)
{
    switch (source)
    {
    case OspfRsvpPathSource::OSPF_PRIMARY_ROUTE:
        return "OSPF_PRIMARY_ROUTE";
    case OspfRsvpPathSource::OSPF_ALTERNATE_ROUTE:
        return "OSPF_ALTERNATE_ROUTE";
    case OspfRsvpPathSource::TOPOLOGY_FALLBACK:
        return "TOPOLOGY_FALLBACK";
    case OspfRsvpPathSource::UNKNOWN:
        return "UNKNOWN";
    }
    return "UNKNOWN";
}

TypeId
OspfRsvpRouteProvider::GetTypeId()
{
    static TypeId tid = TypeId("ns3::OspfRsvpRouteProvider")
                            .SetParent<RsvpRouteProvider>()
                            .SetGroupName("Applications")
                            .AddConstructor<OspfRsvpRouteProvider>();
    return tid;
}

bool
OspfRsvpRouteProvider::MrPathKey::operator<(const MrPathKey& other) const
{
    return std::tie(srcNodeId, dstNodeId, pathId) <
           std::tie(other.srcNodeId, other.dstNodeId, other.pathId);
}

bool
OspfRsvpRouteProvider::EdgeKey::operator<(const EdgeKey& other) const
{
    return std::tie(a, b) < std::tie(other.a, other.b);
}

bool
OspfRsvpRouteProvider::EdgeKey::operator==(const EdgeKey& other) const
{
    return a == other.a && b == other.b;
}

OspfRsvpRouteProvider::OspfRsvpRouteProvider()
    : m_ospf(nullptr),
      m_node(nullptr)
{
    NS_LOG_FUNCTION(this);
}

OspfRsvpRouteProvider::~OspfRsvpRouteProvider() = default;

void
OspfRsvpRouteProvider::SetEnableTopologyFallback(bool enable)
{
    m_enableTopologyFallback = enable;
}

bool
OspfRsvpRouteProvider::GetEnableTopologyFallback() const
{
    return m_enableTopologyFallback;
}

void
OspfRsvpRouteProvider::SetAggregatedOspfControlPlaneGraph(
    const std::vector<OspfAlternateGraphEdge>& edges)
{
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> dedupedEdges;
    for (const auto& edge : edges)
    {
        if (edge.metric == 0 || edge.fromNodeId == edge.toNodeId)
        {
            continue;
        }
        const auto key = std::make_pair(edge.fromNodeId, edge.toNodeId);
        auto it = dedupedEdges.find(key);
        if (it == dedupedEdges.end())
        {
            dedupedEdges[key] = edge.metric;
        }
        else
        {
            it->second = std::min(it->second, edge.metric);
        }
    }

    m_aggregatedOspfGraphEdges.clear();
    m_aggregatedOspfGraphEdges.reserve(dedupedEdges.size());
    for (const auto& [key, metric] : dedupedEdges)
    {
        OspfAlternateGraphEdge edge;
        edge.fromNodeId = key.first;
        edge.toNodeId = key.second;
        edge.metric = metric;
        m_aggregatedOspfGraphEdges.push_back(edge);
    }
}

void
OspfRsvpRouteProvider::SetPrimaryMrPathHint(uint32_t srcNodeId,
                                            uint32_t dstNodeId,
                                            const std::vector<uint32_t>& pathNodes)
{
    const auto key = std::make_pair(srcNodeId, dstNodeId);
    if (pathNodes.size() < 2 || pathNodes.front() != srcNodeId || pathNodes.back() != dstNodeId)
    {
        m_primaryPathHints.erase(key);
        return;
    }
    m_primaryPathHints[key] = pathNodes;
}

void
OspfRsvpRouteProvider::SetOspfApp(Ptr<OspfApp> ospf)
{
    m_ospf = ospf;
    if (!m_node && m_ospf)
    {
        m_node = m_ospf->GetNode();
    }
}

Ptr<OspfApp>
OspfRsvpRouteProvider::GetOspfApp() const
{
    return m_ospf;
}

void
OspfRsvpRouteProvider::SetNode(Ptr<Node> node)
{
    m_node = node;
}

Ptr<Node>
OspfRsvpRouteProvider::GetNode() const
{
    return m_node;
}

RsvpRouteProvider::RouteResult
OspfRsvpRouteProvider::Lookup(Ipv4Address destination) const
{
    // 该适配器只负责把 OSPF 查路结果转成 RSVP 所需字段，
    // 不在此处做路径优化或策略决策。
    RouteResult result;
    result.destination = destination;

    if (!m_ospf)
    {
        NS_LOG_WARN("Lookup skipped: OspfApp is not set");
        return result;
    }

    Ipv4RoutingTableEntry route;
    uint32_t metric = 0;
    if (!m_ospf->LookupRoute(destination, route, metric))
    {
        NS_LOG_INFO("OSPF route lookup miss for destination " << destination);
        return result;
    }

    result.found = true;
    result.nextHop = route.GetGateway();
    if (result.nextHop == Ipv4Address::GetAny())
    {
        // 直连路由常返回 gateway=0.0.0.0；但 RSVP 发送控制消息需要明确下一跳地址。
        // 因此在简化模型中把 nextHop 解析为 destination。
        result.nextHop = destination;
    }
    result.interfaceIndex = route.GetInterface();
    result.metric = metric;
    result.localAddress = ResolveLocalAddress(result.interfaceIndex);

    NS_LOG_INFO("OSPF route lookup hit for destination "
                << destination << " nextHop=" << result.nextHop
                << " interfaceIndex=" << result.interfaceIndex
                << " localAddress=" << result.localAddress
                << " metric=" << result.metric);

    return result;
}

std::vector<RsvpRouteProvider::RsvpNextHop>
OspfRsvpRouteProvider::GetEqualCostNextHops(Ipv4Address destination, uint32_t maxPaths) const
{
    std::vector<RsvpNextHop> result;
    if (!m_ospf)
    {
        NS_LOG_WARN("GetEqualCostNextHops skipped: OspfApp is not set");
        return result;
    }

    std::vector<Ipv4RoutingTableEntry> routes;
    uint32_t metric = 0;
    if (!m_ospf->LookupEqualCostRoutes(destination, routes, metric))
    {
        NS_LOG_INFO("OSPF ECMP route lookup miss for destination " << destination);
        return result;
    }

    const Ipv4Address zero("0.0.0.0");
    for (const auto& route : routes)
    {
        Ipv4Address nextHop = route.GetGateway();
        if (nextHop == Ipv4Address::GetAny())
        {
            nextHop = destination;
        }
        if (nextHop == Ipv4Address::GetAny() || nextHop == zero)
        {
            continue;
        }

        RsvpNextHop hop;
        hop.nextHop = nextHop;
        hop.interfaceIndex = route.GetInterface();
        hop.metric = metric;
        result.push_back(hop);
    }

    std::stable_sort(result.begin(),
                     result.end(),
                     [](const RsvpNextHop& a, const RsvpNextHop& b) {
                         if (a.metric != b.metric)
                         {
                             return a.metric < b.metric;
                         }
                         if (a.nextHop.Get() != b.nextHop.Get())
                         {
                             return a.nextHop.Get() < b.nextHop.Get();
                         }
                         return a.interfaceIndex < b.interfaceIndex;
                     });
    result.erase(std::unique(result.begin(),
                             result.end(),
                             [](const RsvpNextHop& a, const RsvpNextHop& b) {
                                 return a.nextHop == b.nextHop &&
                                        a.interfaceIndex == b.interfaceIndex &&
                                        a.metric == b.metric;
                             }),
                 result.end());

    if (maxPaths > 0 && result.size() > maxPaths)
    {
        result.resize(maxPaths);
    }

    NS_LOG_INFO("OSPF ECMP route lookup hit for destination "
                << destination << " count=" << result.size());
    return result;
}

bool
OspfRsvpRouteProvider::BuildPrimaryMrPath(uint32_t srcNodeId, uint32_t dstNodeId)
{
    const MrPathKey key = MakeMrPathKey(srcNodeId, dstNodeId, MR_PRIMARY_PATH_ID);
    m_mrPathTable.erase(key);
    m_mrPathSourceTable.erase(key);
    m_mrPathBuildReasonTable.erase(key);

    auto hintIt = m_primaryPathHints.find(std::make_pair(srcNodeId, dstNodeId));
    if (hintIt != m_primaryPathHints.end())
    {
        std::vector<MrPathEntry> hintedEntries;
        if (BuildMrPathEntriesFromNodes(srcNodeId,
                                        dstNodeId,
                                        MR_PRIMARY_PATH_ID,
                                        hintIt->second,
                                        hintedEntries))
        {
            m_mrPathTable[key] = hintedEntries;
            m_mrPathSourceTable[key] = OspfRsvpPathSource::OSPF_PRIMARY_ROUTE;
            m_mrPathBuildReasonTable[key] =
                "primary path supplied from OSPF candidate business path";
            NS_LOG_INFO("BuildPrimaryMrPath success from hint: src="
                        << srcNodeId << " dst=" << dstNodeId
                        << " path=" << PathNodesToString(hintIt->second));
            return true;
        }
        NS_LOG_WARN("BuildPrimaryMrPath hint ignored: cannot resolve next-hop addresses for src="
                    << srcNodeId << " dst=" << dstNodeId
                    << " path=" << PathNodesToString(hintIt->second));
    }

    const uint32_t nodeCount = NodeList::GetNNodes();
    Ptr<Node> srcNode = FindNodeById(srcNodeId);
    Ptr<Node> dstNode = FindNodeById(dstNodeId);
    if (!srcNode || !dstNode)
    {
        NS_LOG_WARN("BuildPrimaryMrPath failed: invalid node id src="
                    << srcNodeId << " dst=" << dstNodeId);
        return false;
    }

    if (srcNodeId == dstNodeId)
    {
        NS_LOG_WARN("BuildPrimaryMrPath failed: src and dst are identical (" << srcNodeId << ")");
        return false;
    }

    const Ipv4Address destinationAddress = ResolvePrimaryAddress(dstNode);
    if (destinationAddress == Ipv4Address::GetAny())
    {
        NS_LOG_WARN("BuildPrimaryMrPath failed: destination node "
                    << dstNodeId << " has no usable IPv4 address");
        return false;
    }

    std::vector<uint32_t> pathNodes;
    std::vector<Ipv4Address> nextHopAddresses;
    std::set<uint32_t> visited;
    uint32_t currentNodeId = srcNodeId;
    bool reachedDestination = false;

    for (uint32_t hop = 0; hop < nodeCount; ++hop)
    {
        pathNodes.push_back(currentNodeId);
        if (currentNodeId == dstNodeId)
        {
            reachedDestination = true;
            break;
        }

        if (visited.count(currentNodeId) != 0)
        {
            NS_LOG_WARN("BuildPrimaryMrPath failed: loop detected at node "
                        << currentNodeId << " path=" << PathNodesToString(pathNodes));
            return false;
        }
        visited.insert(currentNodeId);

        Ptr<Node> currentNode = FindNodeById(currentNodeId);
        if (!currentNode)
        {
            NS_LOG_WARN("BuildPrimaryMrPath failed: current node "
                        << currentNodeId << " not found");
            return false;
        }

        Ptr<OspfApp> ospf = FindOspfAppOnNode(currentNode);
        if (!ospf && m_ospf && m_ospf->GetNode() == currentNode)
        {
            ospf = m_ospf;
        }
        if (!ospf)
        {
            NS_LOG_WARN("BuildPrimaryMrPath failed: missing OspfApp on node " << currentNodeId);
            return false;
        }

        Ipv4RoutingTableEntry route;
        uint32_t metric = 0;
        if (!ospf->LookupRoute(destinationAddress, route, metric))
        {
            NS_LOG_WARN("BuildPrimaryMrPath failed: route miss on node "
                        << currentNodeId << " for destination " << destinationAddress);
            return false;
        }

        Ipv4Address routeNextHop = route.GetGateway();
        uint32_t nextHopNodeId = std::numeric_limits<uint32_t>::max();
        if (routeNextHop != Ipv4Address::GetAny())
        {
            if (!ResolveNodeIdByAddress(routeNextHop, nextHopNodeId))
            {
                NS_LOG_WARN("BuildPrimaryMrPath failed: next hop address "
                            << routeNextHop << " cannot be resolved to node id");
                return false;
            }
        }
        else
        {
            nextHopNodeId = dstNodeId;
        }

        if (nextHopNodeId == currentNodeId)
        {
            NS_LOG_WARN("BuildPrimaryMrPath failed: next hop resolves to current node "
                        << currentNodeId << ", route gateway=" << routeNextHop);
            return false;
        }

        Ipv4Address linkNextHopAddress = Ipv4Address::GetAny();
        if (!ResolveNextHopAddressOnLink(currentNodeId, nextHopNodeId, linkNextHopAddress))
        {
            NS_LOG_WARN("BuildPrimaryMrPath failed: cannot resolve link next-hop address for "
                        << currentNodeId << " -> " << nextHopNodeId);
            return false;
        }

        nextHopAddresses.push_back(linkNextHopAddress);
        currentNodeId = nextHopNodeId;
    }

    if (!reachedDestination)
    {
        NS_LOG_WARN("BuildPrimaryMrPath failed: hop limit exceeded while tracing src="
                    << srcNodeId << " dst=" << dstNodeId << ", partial path="
                    << PathNodesToString(pathNodes));
        return false;
    }

    const uint32_t hopCount =
        (pathNodes.size() > 1) ? static_cast<uint32_t>(pathNodes.size() - 1) : 0;
    std::vector<MrPathEntry> entries;
    entries.reserve(hopCount);

    for (uint32_t i = 0; i + 1 < pathNodes.size(); ++i)
    {
        MrPathEntry entry;
        entry.srcNodeId = srcNodeId;
        entry.dstNodeId = dstNodeId;
        entry.pathId = MR_PRIMARY_PATH_ID;
        entry.currentNodeId = pathNodes[i];
        entry.nextHopNodeId = pathNodes[i + 1];
        entry.nextHopAddress = nextHopAddresses[i];
        entry.cost = hopCount;
        entry.pathNodes = pathNodes;
        entries.push_back(entry);
    }

    m_mrPathTable[key] = entries;
    m_mrPathSourceTable[key] = OspfRsvpPathSource::OSPF_PRIMARY_ROUTE;
    m_mrPathBuildReasonTable[key] = "primary path traced from OSPF routing result";
    NS_LOG_INFO("BuildPrimaryMrPath success: src="
                << srcNodeId << " dst=" << dstNodeId << " pathId=" << MR_PRIMARY_PATH_ID
                << " hops=" << hopCount << " path=" << PathNodesToString(pathNodes));
    return true;
}

bool
OspfRsvpRouteProvider::BuildMrPaths(uint32_t srcNodeId, uint32_t dstNodeId, uint32_t maxPaths)
{
    if (maxPaths == 0)
    {
        NS_LOG_WARN("BuildMrPaths failed: maxPaths must be >= 1");
        return false;
    }

    const uint32_t requestedPaths = std::min(maxPaths, MR_MAX_PATH_ID);
    if (!BuildPrimaryMrPath(srcNodeId, dstNodeId))
    {
        return false;
    }
    if (requestedPaths == 1)
    {
        return true;
    }
    return BuildAlternateMrPaths(srcNodeId, dstNodeId, requestedPaths);
}

bool
OspfRsvpRouteProvider::BuildAlternateMrPaths(uint32_t srcNodeId,
                                             uint32_t dstNodeId,
                                             uint32_t maxPaths)
{
    if (maxPaths <= MR_PRIMARY_PATH_ID)
    {
        return true;
    }

    const uint32_t requestedPaths = std::min(maxPaths, MR_MAX_PATH_ID);
    if (!HasMrPath(srcNodeId, dstNodeId, MR_PRIMARY_PATH_ID) &&
        !BuildPrimaryMrPath(srcNodeId, dstNodeId))
    {
        return false;
    }

    if (requestedPaths >= MR_ALTERNATE_PATH2_ID &&
        !BuildMrPath(srcNodeId, dstNodeId, MR_ALTERNATE_PATH2_ID))
    {
        return false;
    }

    if (requestedPaths >= MR_ALTERNATE_PATH3_ID &&
        !BuildMrPath(srcNodeId, dstNodeId, MR_ALTERNATE_PATH3_ID))
    {
        return false;
    }
    return true;
}

bool
OspfRsvpRouteProvider::BuildMrPath(uint32_t srcNodeId, uint32_t dstNodeId, uint32_t pathId)
{
    if (pathId == MR_PRIMARY_PATH_ID)
    {
        return BuildPrimaryMrPath(srcNodeId, dstNodeId);
    }

    if (pathId < MR_PRIMARY_PATH_ID || pathId > MR_MAX_PATH_ID)
    {
        NS_LOG_WARN("BuildMrPath failed: unsupported pathId=" << pathId);
        return false;
    }

    const MrPathKey key = MakeMrPathKey(srcNodeId, dstNodeId, pathId);
    m_mrPathTable.erase(key);
    m_mrPathSourceTable.erase(key);
    m_mrPathBuildReasonTable.erase(key);

    if (!HasMrPath(srcNodeId, dstNodeId, MR_PRIMARY_PATH_ID) &&
        !BuildPrimaryMrPath(srcNodeId, dstNodeId))
    {
        NS_LOG_WARN("BuildMrPath failed: primary path is unavailable for src="
                    << srcNodeId << " dst=" << dstNodeId);
        return false;
    }

    const auto path1 = GetMrPathNodes(srcNodeId, dstNodeId, MR_PRIMARY_PATH_ID);
    if (path1.size() < 2)
    {
        NS_LOG_WARN("BuildMrPath failed: invalid primary path for src="
                    << srcNodeId << " dst=" << dstNodeId);
        return false;
    }

    std::vector<EdgeSequence> existingEdgeSequences;
    existingEdgeSequences.push_back(BuildPathEdgeSequence(path1));

    std::set<EdgeKey> blockedEdges = CollectPathEdges(path1);
    if (pathId == MR_ALTERNATE_PATH3_ID)
    {
        if (!HasMrPath(srcNodeId, dstNodeId, MR_ALTERNATE_PATH2_ID) &&
            !BuildMrPath(srcNodeId, dstNodeId, MR_ALTERNATE_PATH2_ID))
        {
            NS_LOG_WARN("BuildMrPath failed: pathId=3 requires pathId=2 but pathId=2 is unavailable");
            return false;
        }

        const auto path2 = GetMrPathNodes(srcNodeId, dstNodeId, MR_ALTERNATE_PATH2_ID);
        if (path2.size() < 2)
        {
            NS_LOG_WARN("BuildMrPath failed: invalid pathId=2 while building pathId=3");
            return false;
        }
        existingEdgeSequences.push_back(BuildPathEdgeSequence(path2));

        const auto path2Edges = CollectPathEdges(path2);
        blockedEdges.insert(path2Edges.begin(), path2Edges.end());
    }

    if (BuildOspfAlternateMrPath(srcNodeId,
                                 dstNodeId,
                                 pathId,
                                 path1,
                                 existingEdgeSequences,
                                 blockedEdges))
    {
        return true;
    }

    if (!m_enableTopologyFallback)
    {
        NS_LOG_WARN("BuildMrPath failed: OSPF alternate path unavailable and topology fallback disabled for src="
                    << srcNodeId << " dst=" << dstNodeId << " pathId=" << pathId);
        m_mrPathSourceTable[key] = OspfRsvpPathSource::UNKNOWN;
        m_mrPathBuildReasonTable[key] =
            "OSPF alternate path unavailable and topology fallback disabled";
        return false;
    }

    const LogicalAdjacency graph = BuildLogicalTopologyGraph();
    if (graph.empty())
    {
        NS_LOG_WARN("BuildMrPath failed: logical topology graph is empty");
        return false;
    }

    std::vector<uint32_t> alternatePathNodes;
    if (!FindAlternatePathWithRelaxation(graph,
                                         srcNodeId,
                                         dstNodeId,
                                         blockedEdges,
                                         existingEdgeSequences,
                                         alternatePathNodes))
    {
        NS_LOG_WARN("BuildMrPath failed: no distinct alternate path found for src="
                    << srcNodeId << " dst=" << dstNodeId << " pathId=" << pathId);
        return false;
    }

    std::vector<MrPathEntry> entries;
    if (!BuildMrPathEntriesFromNodes(srcNodeId, dstNodeId, pathId, alternatePathNodes, entries))
    {
        NS_LOG_WARN("BuildMrPath failed: cannot resolve next-hop addresses for src="
                    << srcNodeId << " dst=" << dstNodeId << " pathId=" << pathId);
        return false;
    }

    m_mrPathTable[key] = entries;
    m_mrPathSourceTable[key] = OspfRsvpPathSource::TOPOLOGY_FALLBACK;
    m_mrPathBuildReasonTable[key] =
        "alternate path computed from physical topology fallback, not strict OSPF";

    NS_LOG_INFO("BuildMrPath success: src="
                << srcNodeId << " dst=" << dstNodeId << " pathId=" << pathId
                << " path=" << PathNodesToString(alternatePathNodes));
    return true;
}

bool
OspfRsvpRouteProvider::HasMrPath(uint32_t srcNodeId, uint32_t dstNodeId, uint32_t pathId) const
{
    const MrPathKey key = MakeMrPathKey(srcNodeId, dstNodeId, pathId);
    auto it = m_mrPathTable.find(key);
    return it != m_mrPathTable.end() && !it->second.empty();
}

std::vector<OspfRsvpRouteProvider::MrPathEntry>
OspfRsvpRouteProvider::GetMrPathEntries(uint32_t srcNodeId,
                                        uint32_t dstNodeId,
                                        uint32_t pathId) const
{
    const MrPathKey key = MakeMrPathKey(srcNodeId, dstNodeId, pathId);
    auto it = m_mrPathTable.find(key);
    if (it == m_mrPathTable.end())
    {
        return {};
    }
    return it->second;
}

std::vector<uint32_t>
OspfRsvpRouteProvider::GetMrPathNodes(uint32_t srcNodeId, uint32_t dstNodeId, uint32_t pathId) const
{
    const auto entries = GetMrPathEntries(srcNodeId, dstNodeId, pathId);
    if (entries.empty())
    {
        return {};
    }
    return entries.front().pathNodes;
}

OspfRsvpPathSource
OspfRsvpRouteProvider::GetMrPathSource(uint32_t srcNodeId,
                                       uint32_t dstNodeId,
                                       uint32_t pathId) const
{
    const MrPathKey key = MakeMrPathKey(srcNodeId, dstNodeId, pathId);
    auto it = m_mrPathSourceTable.find(key);
    if (it == m_mrPathSourceTable.end())
    {
        return OspfRsvpPathSource::UNKNOWN;
    }
    return it->second;
}

std::string
OspfRsvpRouteProvider::GetMrPathBuildReason(uint32_t srcNodeId,
                                            uint32_t dstNodeId,
                                            uint32_t pathId) const
{
    const MrPathKey key = MakeMrPathKey(srcNodeId, dstNodeId, pathId);
    auto it = m_mrPathBuildReasonTable.find(key);
    if (it == m_mrPathBuildReasonTable.end())
    {
        return "path source unknown";
    }
    return it->second;
}

std::vector<OspfApp::OspfControlPlaneEdge>
OspfRsvpRouteProvider::ExportProviderOspfGraphForDebug() const
{
    if (!m_ospf)
    {
        return {};
    }

    auto edges = m_ospf->ExportOspfControlPlaneGraph();
    for (auto& edge : edges)
    {
        uint32_t nodeId = std::numeric_limits<uint32_t>::max();
        if (ResolveNodeIdByAddress(Ipv4Address(edge.fromRouterId), nodeId))
        {
            edge.fromNodeId = nodeId;
        }
        nodeId = std::numeric_limits<uint32_t>::max();
        if (ResolveNodeIdByAddress(Ipv4Address(edge.toRouterId), nodeId))
        {
            edge.toNodeId = nodeId;
        }
    }
    return edges;
}

std::string
OspfRsvpRouteProvider::BuildOspfControlPlaneGraphDebugReport(
    uint32_t srcNodeId,
    uint32_t dstNodeId,
    const std::vector<uint32_t>& primaryPath) const
{
    std::ostringstream out;
    out << "[OspfControlPlaneGraphDebug]\n";
    out << "srcNodeId=" << srcNodeId << "\n";
    out << "dstNodeId=" << dstNodeId << "\n";

    if (!m_ospf)
    {
        out << "providerMissing=false\n";
        out << "ospfAppMissing=true\n";
        out << "reason=provider has no OspfApp\n";
        return out.str();
    }

    const auto edges = ExportProviderOspfGraphForDebug();
    std::set<uint32_t> routerIds;
    std::map<uint32_t, std::vector<std::pair<uint32_t, uint32_t>>> adjacency;
    for (const auto& edge : edges)
    {
        routerIds.insert(edge.fromRouterId);
        routerIds.insert(edge.toRouterId);
        adjacency[edge.fromRouterId].push_back({edge.toRouterId, edge.metric});
    }

    auto nodeToRouterId = [this](uint32_t nodeId, uint32_t& routerId) {
        Ptr<Node> node = FindNodeById(nodeId);
        if (!node)
        {
            return false;
        }
        Ipv4Address address = ResolvePrimaryAddress(node);
        if (address == Ipv4Address::GetAny())
        {
            return false;
        }
        routerId = address.Get();
        return true;
    };

    auto formatNodePath = [this](const std::vector<uint32_t>& routerPath) {
        if (routerPath.empty())
        {
            return std::string("none");
        }
        std::ostringstream oss;
        for (size_t i = 0; i < routerPath.size(); ++i)
        {
            if (i != 0)
            {
                oss << "->";
            }
            uint32_t nodeId = std::numeric_limits<uint32_t>::max();
            if (ResolveNodeIdByAddress(Ipv4Address(routerPath[i]), nodeId))
            {
                oss << nodeId;
            }
            else
            {
                oss << "rid(" << Ipv4Address(routerPath[i]) << ")";
            }
        }
        return oss.str();
    };

    auto hasEdge = [&adjacency](uint32_t from, uint32_t to) {
        auto it = adjacency.find(from);
        if (it == adjacency.end())
        {
            return false;
        }
        for (const auto& [next, metric] : it->second)
        {
            (void)metric;
            if (next == to)
            {
                return true;
            }
        }
        return false;
    };

    auto edgeKey = [](uint32_t from, uint32_t to) {
        return std::make_pair(from, to);
    };

    auto shortestPath =
        [&adjacency](uint32_t src,
                     uint32_t dst,
                     const std::set<std::pair<uint32_t, uint32_t>>& blockedEdges,
                     std::vector<uint32_t>& path,
                     uint32_t& cost) {
            path.clear();
            cost = 0;
            const uint32_t inf = std::numeric_limits<uint32_t>::max() / 4;
            std::map<uint32_t, uint32_t> dist;
            std::map<uint32_t, uint32_t> prev;
            for (const auto& [node, neighbors] : adjacency)
            {
                dist[node] = inf;
                for (const auto& [neighbor, metric] : neighbors)
                {
                    (void)metric;
                    dist[neighbor] = inf;
                }
            }
            if (dist.find(src) == dist.end() || dist.find(dst) == dist.end())
            {
                return false;
            }
            dist[src] = 0;
            std::priority_queue<std::pair<uint32_t, uint32_t>,
                                std::vector<std::pair<uint32_t, uint32_t>>,
                                std::greater<std::pair<uint32_t, uint32_t>>>
                pq;
            pq.push({0, src});
            while (!pq.empty())
            {
                auto [currentCost, node] = pq.top();
                pq.pop();
                if (currentCost != dist[node])
                {
                    continue;
                }
                if (node == dst)
                {
                    break;
                }
                auto it = adjacency.find(node);
                if (it == adjacency.end())
                {
                    continue;
                }
                for (const auto& [neighbor, metric] : it->second)
                {
                    if (blockedEdges.count({node, neighbor}) != 0)
                    {
                        continue;
                    }
                    const uint32_t nextCost = currentCost + metric;
                    if (nextCost < dist[neighbor])
                    {
                        dist[neighbor] = nextCost;
                        prev[neighbor] = node;
                        pq.push({nextCost, neighbor});
                    }
                }
            }
            if (dist[dst] == inf)
            {
                return false;
            }
            std::vector<uint32_t> reversePath;
            for (uint32_t current = dst;; current = prev[current])
            {
                reversePath.push_back(current);
                if (current == src)
                {
                    break;
                }
                if (prev.find(current) == prev.end())
                {
                    return false;
                }
            }
            std::reverse(reversePath.begin(), reversePath.end());
            path = reversePath;
            cost = dist[dst];
            return true;
        };

    uint32_t srcRouterId = 0;
    const bool srcMapped = nodeToRouterId(srcNodeId, srcRouterId);
    uint32_t dstRouterId = 0;
    const bool dstMapped = nodeToRouterId(dstNodeId, dstRouterId);

    std::vector<uint32_t> primaryRouterPath;
    for (uint32_t nodeId : primaryPath)
    {
        uint32_t routerId = 0;
        if (nodeToRouterId(nodeId, routerId))
        {
            primaryRouterPath.push_back(routerId);
        }
    }

    uint32_t primaryEgressNodeId = std::numeric_limits<uint32_t>::max();
    uint32_t primaryEgressRouterId = 0;
    bool primaryEgressMapped = false;
    if (primaryPath.size() >= 2)
    {
        primaryEgressNodeId = primaryPath[primaryPath.size() - 2];
        primaryEgressMapped = nodeToRouterId(primaryEgressNodeId, primaryEgressRouterId);
    }

    std::set<std::pair<uint32_t, uint32_t>> primaryBlockedEdges;
    std::vector<std::string> missingPrimaryEdges;
    bool primaryPathEdgesPresent = !primaryRouterPath.empty();
    for (size_t i = 0; i + 1 < primaryRouterPath.size(); ++i)
    {
        const uint32_t from = primaryRouterPath[i];
        const uint32_t to = primaryRouterPath[i + 1];
        primaryBlockedEdges.insert(edgeKey(from, to));
        if (!hasEdge(from, to))
        {
            primaryPathEdgesPresent = false;
            std::ostringstream missing;
            missing << Ipv4Address(from) << "->" << Ipv4Address(to);
            missingPrimaryEdges.push_back(missing.str());
        }
    }

    auto joinStrings = [](const std::vector<std::string>& values) {
        if (values.empty())
        {
            return std::string("none");
        }
        std::ostringstream oss;
        for (size_t i = 0; i < values.size(); ++i)
        {
            if (i != 0)
            {
                oss << ",";
            }
            oss << values[i];
        }
        return oss.str();
    };

    std::vector<uint32_t> shortestToEgress;
    uint32_t shortestCost = 0;
    const bool canReachEgress =
        srcMapped && primaryEgressMapped &&
        shortestPath(srcRouterId, primaryEgressRouterId, {}, shortestToEgress, shortestCost);

    std::vector<uint32_t> alternatePath;
    uint32_t alternateCost = 0;
    const bool foundAlternate =
        srcMapped && primaryEgressMapped &&
        shortestPath(srcRouterId, primaryEgressRouterId, primaryBlockedEdges, alternatePath, alternateCost);

    bool relaxationTried = false;
    std::vector<std::string> relaxedEdges;
    std::vector<uint32_t> relaxedPath;
    uint32_t relaxedCost = 0;
    if (!foundAlternate && srcMapped && primaryEgressMapped)
    {
        relaxationTried = true;
        auto restoreOrder = primaryBlockedEdges;
        std::set<std::pair<uint32_t, uint32_t>> currentBlocked = primaryBlockedEdges;
        for (const auto& restored : restoreOrder)
        {
            currentBlocked.erase(restored);
            std::ostringstream restoredText;
            restoredText << Ipv4Address(restored.first) << "->" << Ipv4Address(restored.second);
            relaxedEdges.push_back(restoredText.str());
            if (shortestPath(srcRouterId,
                             primaryEgressRouterId,
                             currentBlocked,
                             relaxedPath,
                             relaxedCost))
            {
                break;
            }
        }
    }

    out << "ospfGraphNodeCount=" << routerIds.size() << "\n";
    out << "ospfGraphDirectedEdgeCount=" << edges.size() << "\n";
    out << "containsSrcNode=" << (srcMapped && routerIds.count(srcRouterId) ? "true" : "false")
        << "\n";
    out << "containsDstNode=" << (dstMapped && routerIds.count(dstRouterId) ? "true" : "false")
        << "\n";
    out << "srcRouterId=" << (srcMapped ? std::to_string(srcRouterId) : "unmapped") << "\n";
    out << "dstRouterId=" << (dstMapped ? std::to_string(dstRouterId) : "unmapped") << "\n";
    out << "primaryPath=" << PathNodesToString(primaryPath) << "\n";
    out << "primaryPathEdgesPresent=" << (primaryPathEdgesPresent ? "true" : "false") << "\n";
    out << "missingPrimaryPathEdges=" << joinStrings(missingPrimaryEdges) << "\n";
    out << "primaryEgressNodeId="
        << (primaryEgressNodeId == std::numeric_limits<uint32_t>::max()
                ? std::string("none")
                : std::to_string(primaryEgressNodeId))
        << "\n";
    out << "primaryEgressRouterId="
        << (primaryEgressMapped ? std::to_string(primaryEgressRouterId) : "unmapped") << "\n";
    out << "canReachPrimaryEgressOnOspfGraph=" << (canReachEgress ? "true" : "false") << "\n";
    out << "shortestPathToPrimaryEgress=" << formatNodePath(shortestToEgress) << "\n";
    out << "shortestPathCost=" << (canReachEgress ? std::to_string(shortestCost) : "unreachable") << "\n";
    out << "afterRemovingPrimaryPathEdgesFoundAlternate=" << (foundAlternate ? "true" : "false")
        << "\n";
    out << "alternatePathAfterRemovingPrimaryEdges=" << formatNodePath(alternatePath) << "\n";
    out << "alternateCost=" << (foundAlternate ? std::to_string(alternateCost) : "unreachable")
        << "\n";
    out << "relaxationTried=" << (relaxationTried ? "true" : "false") << "\n";
    out << "relaxedEdges=" << joinStrings(relaxedEdges) << "\n";
    out << "alternatePathAfterRelaxation=" << formatNodePath(relaxedPath) << "\n";
    out << "reason="
        << (foundAlternate ? "strict OSPF graph alternate exists after removing primary edges"
                           : (relaxedPath.empty()
                                  ? "no strict OSPF graph alternate found by diagnostic"
                                  : "alternate found only after relaxing primary-edge constraints"))
        << "\n";
    return out.str();
}

Ptr<OspfApp>
OspfRsvpRouteProvider::FindOspfAppOnNode(Ptr<Node> node) const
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

Ptr<Node>
OspfRsvpRouteProvider::FindNodeById(uint32_t nodeId) const
{
    const uint32_t nodeCount = NodeList::GetNNodes();
    for (uint32_t i = 0; i < nodeCount; ++i)
    {
        Ptr<Node> node = NodeList::GetNode(i);
        if (node && node->GetId() == nodeId)
        {
            return node;
        }
    }
    return nullptr;
}

Ipv4Address
OspfRsvpRouteProvider::ResolvePrimaryAddress(Ptr<Node> node) const
{
    if (!node)
    {
        return Ipv4Address::GetAny();
    }

    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    if (!ipv4)
    {
        return Ipv4Address::GetAny();
    }

    for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
    {
        for (uint32_t addrIndex = 0; addrIndex < ipv4->GetNAddresses(ifIndex); ++addrIndex)
        {
            const Ipv4Address addr = ipv4->GetAddress(ifIndex, addrIndex).GetLocal();
            if (addr != Ipv4Address::GetAny() && addr != Ipv4Address::GetLoopback())
            {
                return addr;
            }
        }
    }
    return Ipv4Address::GetAny();
}

bool
OspfRsvpRouteProvider::ResolveNodeIdByAddress(Ipv4Address address, uint32_t& nodeId) const
{
    if (address == Ipv4Address::GetAny() || address == Ipv4Address::GetLoopback())
    {
        return false;
    }

    const uint32_t nodeCount = NodeList::GetNNodes();
    for (uint32_t i = 0; i < nodeCount; ++i)
    {
        Ptr<Node> node = NodeList::GetNode(i);
        if (!node)
        {
            continue;
        }
        Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
        if (!ipv4)
        {
            continue;
        }

        for (uint32_t ifIndex = 0; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
        {
            for (uint32_t addrIndex = 0; addrIndex < ipv4->GetNAddresses(ifIndex); ++addrIndex)
            {
                if (ipv4->GetAddress(ifIndex, addrIndex).GetLocal() == address)
                {
                    nodeId = node->GetId();
                    return true;
                }
            }
        }
    }

    return false;
}

bool
OspfRsvpRouteProvider::ResolveNextHopAddressOnLink(uint32_t currentNodeId,
                                                    uint32_t nextHopNodeId,
                                                    Ipv4Address& nextHopAddress) const
{
    nextHopAddress = Ipv4Address::GetAny();

    Ptr<Node> currentNode = FindNodeById(currentNodeId);
    Ptr<Node> nextNode = FindNodeById(nextHopNodeId);
    if (!currentNode || !nextNode)
    {
        return false;
    }

    Ptr<Ipv4> nextIpv4 = nextNode->GetObject<Ipv4>();
    if (!nextIpv4)
    {
        return false;
    }

    for (uint32_t devIdx = 0; devIdx < currentNode->GetNDevices(); ++devIdx)
    {
        Ptr<NetDevice> currentDev = currentNode->GetDevice(devIdx);
        if (!currentDev)
        {
            continue;
        }

        Ptr<Channel> channel = currentDev->GetChannel();
        if (!channel)
        {
            continue;
        }

        for (uint32_t j = 0; j < channel->GetNDevices(); ++j)
        {
            Ptr<NetDevice> remoteDev = channel->GetDevice(j);
            if (!remoteDev || remoteDev == currentDev || remoteDev->GetNode() != nextNode)
            {
                continue;
            }

            const int32_t remoteIfIndexSigned = nextIpv4->GetInterfaceForDevice(remoteDev);
            if (remoteIfIndexSigned < 0)
            {
                continue;
            }

            const uint32_t remoteIfIndex = static_cast<uint32_t>(remoteIfIndexSigned);
            if (remoteIfIndex >= nextIpv4->GetNInterfaces())
            {
                continue;
            }

            for (uint32_t addrIndex = 0; addrIndex < nextIpv4->GetNAddresses(remoteIfIndex);
                 ++addrIndex)
            {
                const Ipv4Address candidate = nextIpv4->GetAddress(remoteIfIndex, addrIndex).GetLocal();
                if (candidate != Ipv4Address::GetAny() && candidate != Ipv4Address::GetLoopback())
                {
                    nextHopAddress = candidate;
                    return true;
                }
            }
        }
    }

    return false;
}

OspfRsvpRouteProvider::LogicalAdjacency
OspfRsvpRouteProvider::BuildLogicalTopologyGraph() const
{
    LogicalAdjacency graph;
    // Build a simulation-side logical graph from Node/NetDevice/Channel connectivity.
    // This is only used for MR alternate path calculation and does not modify
    // real topology objects, OSPF LSDB, or normal OSPF routing tables.

    const uint32_t nodeCount = NodeList::GetNNodes();
    for (uint32_t i = 0; i < nodeCount; ++i)
    {
        Ptr<Node> node = NodeList::GetNode(i);
        if (!node)
        {
            continue;
        }

        const uint32_t nodeId = node->GetId();
        graph[nodeId];

        for (uint32_t devIdx = 0; devIdx < node->GetNDevices(); ++devIdx)
        {
            Ptr<NetDevice> dev = node->GetDevice(devIdx);
            if (!dev)
            {
                continue;
            }

            Ptr<Channel> channel = dev->GetChannel();
            if (!channel)
            {
                continue;
            }

            for (uint32_t j = 0; j < channel->GetNDevices(); ++j)
            {
                Ptr<NetDevice> remoteDev = channel->GetDevice(j);
                if (!remoteDev || remoteDev == dev || !remoteDev->GetNode())
                {
                    continue;
                }

                const uint32_t remoteNodeId = remoteDev->GetNode()->GetId();
                if (remoteNodeId == nodeId)
                {
                    continue;
                }

                graph[nodeId].insert(remoteNodeId);
                graph[remoteNodeId].insert(nodeId);
            }
        }
    }

    return graph;
}

OspfRsvpRouteProvider::OspfAlternateAdjacency
OspfRsvpRouteProvider::BuildOspfAlternateGraphAdjacency() const
{
    OspfAlternateAdjacency graph;
    for (const auto& edge : m_aggregatedOspfGraphEdges)
    {
        if (edge.metric == 0 || edge.fromNodeId == edge.toNodeId)
        {
            continue;
        }
        graph[edge.fromNodeId].push_back({edge.toNodeId, edge.metric});
        graph[edge.toNodeId];
    }

    for (auto& [_, neighbors] : graph)
    {
        std::sort(neighbors.begin(), neighbors.end(), [](const auto& lhs, const auto& rhs) {
            if (lhs.first != rhs.first)
            {
                return lhs.first < rhs.first;
            }
            return lhs.second < rhs.second;
        });
        neighbors.erase(std::unique(neighbors.begin(), neighbors.end()), neighbors.end());
    }
    return graph;
}

bool
OspfRsvpRouteProvider::ComputeShortestPathOnLogicalGraph(const LogicalAdjacency& graph,
                                                          uint32_t srcNodeId,
                                                          uint32_t dstNodeId,
                                                          const std::set<EdgeKey>& blockedEdges,
                                                          std::vector<uint32_t>& pathNodes) const
{
    pathNodes.clear();

    if (srcNodeId == dstNodeId)
    {
        pathNodes.push_back(srcNodeId);
        return true;
    }

    std::set<uint32_t> allNodeIds;
    for (const auto& [nodeId, _] : graph)
    {
        allNodeIds.insert(nodeId);
    }
    allNodeIds.insert(srcNodeId);
    allNodeIds.insert(dstNodeId);

    const uint32_t inf = std::numeric_limits<uint32_t>::max() / 4;
    std::map<uint32_t, uint32_t> dist;
    std::map<uint32_t, uint32_t> prev;
    for (uint32_t nodeId : allNodeIds)
    {
        dist[nodeId] = inf;
    }

    dist[srcNodeId] = 0;
    std::priority_queue<std::pair<uint32_t, uint32_t>,
                        std::vector<std::pair<uint32_t, uint32_t>>,
                        std::greater<std::pair<uint32_t, uint32_t>>>
        pq;
    pq.push(std::make_pair(0u, srcNodeId));

    while (!pq.empty())
    {
        const auto [cost, nodeId] = pq.top();
        pq.pop();

        auto dit = dist.find(nodeId);
        if (dit == dist.end() || cost != dit->second)
        {
            continue;
        }
        if (nodeId == dstNodeId)
        {
            break;
        }
        auto git = graph.find(nodeId);
        if (git == graph.end())
        {
            continue;
        }

        for (uint32_t neighborId : git->second)
        {
            if (blockedEdges.find(MakeEdgeKey(nodeId, neighborId)) != blockedEdges.end())
            {
                continue;
            }

            const uint32_t nextCost = cost + 1;
            auto ndit = dist.find(neighborId);
            if (ndit == dist.end())
            {
                continue;
            }

            if (nextCost < ndit->second)
            {
                ndit->second = nextCost;
                prev[neighborId] = nodeId;
                pq.push(std::make_pair(nextCost, neighborId));
                continue;
            }

            // Deterministic tie-breaker for equal-cost paths: prefer smaller predecessor nodeId.
            if (nextCost == ndit->second)
            {
                auto pit = prev.find(neighborId);
                if (pit == prev.end() || nodeId < pit->second)
                {
                    prev[neighborId] = nodeId;
                    pq.push(std::make_pair(nextCost, neighborId));
                }
            }
        }
    }

    auto dstIt = dist.find(dstNodeId);
    if (dstIt == dist.end() || dstIt->second == inf)
    {
        return false;
    }

    std::vector<uint32_t> reversePath;
    std::set<uint32_t> guard;
    uint32_t current = dstNodeId;
    while (true)
    {
        reversePath.push_back(current);
        if (current == srcNodeId)
        {
            break;
        }
        if (guard.find(current) != guard.end())
        {
            return false;
        }
        guard.insert(current);

        auto pit = prev.find(current);
        if (pit == prev.end())
        {
            return false;
        }
        current = pit->second;
    }

    std::reverse(reversePath.begin(), reversePath.end());
    pathNodes = reversePath;
    return true;
}

bool
OspfRsvpRouteProvider::ComputeShortestPathOnOspfAlternateGraph(
    const OspfAlternateAdjacency& graph,
    uint32_t srcNodeId,
    uint32_t dstNodeId,
    const std::set<EdgeKey>& blockedEdges,
    std::vector<uint32_t>& pathNodes,
    uint32_t& pathCost) const
{
    pathNodes.clear();
    pathCost = 0;

    if (srcNodeId == dstNodeId)
    {
        pathNodes.push_back(srcNodeId);
        return true;
    }

    if (graph.find(srcNodeId) == graph.end() || graph.find(dstNodeId) == graph.end())
    {
        return false;
    }

    const uint32_t inf = std::numeric_limits<uint32_t>::max() / 4;
    std::map<uint32_t, uint32_t> dist;
    std::map<uint32_t, uint32_t> prev;
    for (const auto& [nodeId, _] : graph)
    {
        dist[nodeId] = inf;
    }

    dist[srcNodeId] = 0;
    std::priority_queue<std::pair<uint32_t, uint32_t>,
                        std::vector<std::pair<uint32_t, uint32_t>>,
                        std::greater<std::pair<uint32_t, uint32_t>>>
        pq;
    pq.push({0u, srcNodeId});

    while (!pq.empty())
    {
        const auto [cost, nodeId] = pq.top();
        pq.pop();

        auto dit = dist.find(nodeId);
        if (dit == dist.end() || cost != dit->second)
        {
            continue;
        }
        if (nodeId == dstNodeId)
        {
            break;
        }

        auto git = graph.find(nodeId);
        if (git == graph.end())
        {
            continue;
        }

        for (const auto& [neighborId, metric] : git->second)
        {
            if (metric == 0 || blockedEdges.find(MakeEdgeKey(nodeId, neighborId)) != blockedEdges.end())
            {
                continue;
            }
            auto ndit = dist.find(neighborId);
            if (ndit == dist.end())
            {
                continue;
            }
            const uint32_t nextCost = cost + metric;
            if (nextCost < ndit->second)
            {
                ndit->second = nextCost;
                prev[neighborId] = nodeId;
                pq.push({nextCost, neighborId});
                continue;
            }
            if (nextCost == ndit->second)
            {
                auto pit = prev.find(neighborId);
                if (pit == prev.end() || nodeId < pit->second)
                {
                    prev[neighborId] = nodeId;
                    pq.push({nextCost, neighborId});
                }
            }
        }
    }

    auto dstIt = dist.find(dstNodeId);
    if (dstIt == dist.end() || dstIt->second == inf)
    {
        return false;
    }

    std::vector<uint32_t> reversePath;
    std::set<uint32_t> guard;
    uint32_t current = dstNodeId;
    while (true)
    {
        reversePath.push_back(current);
        if (current == srcNodeId)
        {
            break;
        }
        if (guard.find(current) != guard.end())
        {
            return false;
        }
        guard.insert(current);

        auto pit = prev.find(current);
        if (pit == prev.end())
        {
            return false;
        }
        current = pit->second;
    }

    std::reverse(reversePath.begin(), reversePath.end());
    pathNodes = reversePath;
    pathCost = dstIt->second;
    return true;
}

bool
OspfRsvpRouteProvider::BuildMrPathEntriesFromNodes(uint32_t srcNodeId,
                                                    uint32_t dstNodeId,
                                                    uint32_t pathId,
                                                    const std::vector<uint32_t>& pathNodes,
                                                    std::vector<MrPathEntry>& entries) const
{
    entries.clear();

    if (pathNodes.size() < 2 || pathNodes.front() != srcNodeId || pathNodes.back() != dstNodeId)
    {
        return false;
    }

    const uint32_t hopCount = static_cast<uint32_t>(pathNodes.size() - 1);
    entries.reserve(hopCount);

    for (uint32_t i = 0; i + 1 < pathNodes.size(); ++i)
    {
        const uint32_t currentNodeId = pathNodes[i];
        const uint32_t nextHopNodeId = pathNodes[i + 1];

        Ipv4Address nextHopAddress = Ipv4Address::GetAny();
        if (!ResolveNextHopAddressOnLink(currentNodeId, nextHopNodeId, nextHopAddress))
        {
            return false;
        }

        MrPathEntry entry;
        entry.srcNodeId = srcNodeId;
        entry.dstNodeId = dstNodeId;
        entry.pathId = pathId;
        entry.currentNodeId = currentNodeId;
        entry.nextHopNodeId = nextHopNodeId;
        entry.nextHopAddress = nextHopAddress;
        // First alternate version keeps cost as hop-count placeholder.
        entry.cost = hopCount;
        entry.pathNodes = pathNodes;
        entries.push_back(entry);
    }

    return true;
}

OspfRsvpRouteProvider::EdgeKey
OspfRsvpRouteProvider::MakeEdgeKey(uint32_t u, uint32_t v) const
{
    EdgeKey edge;
    edge.a = std::min(u, v);
    edge.b = std::max(u, v);
    return edge;
}

std::set<OspfRsvpRouteProvider::EdgeKey>
OspfRsvpRouteProvider::CollectPathEdges(const std::vector<uint32_t>& pathNodes) const
{
    std::set<EdgeKey> edges;
    if (pathNodes.size() < 2)
    {
        return edges;
    }

    for (size_t i = 0; i + 1 < pathNodes.size(); ++i)
    {
        edges.insert(MakeEdgeKey(pathNodes[i], pathNodes[i + 1]));
    }
    return edges;
}

OspfRsvpRouteProvider::EdgeSequence
OspfRsvpRouteProvider::BuildPathEdgeSequence(const std::vector<uint32_t>& pathNodes) const
{
    EdgeSequence seq;
    if (pathNodes.size() < 2)
    {
        return seq;
    }

    seq.reserve(pathNodes.size() - 1);
    for (size_t i = 0; i + 1 < pathNodes.size(); ++i)
    {
        seq.push_back(MakeEdgeKey(pathNodes[i], pathNodes[i + 1]));
    }
    return seq;
}

std::vector<OspfRsvpRouteProvider::EdgeKey>
OspfRsvpRouteProvider::BuildDeterministicRestoreOrder(const std::set<EdgeKey>& blockedEdges) const
{
    std::vector<EdgeKey> order(blockedEdges.begin(), blockedEdges.end());
    // Deterministic recovery order for stable tests:
    // restore larger (minNodeId,maxNodeId) physical link key first.
    std::sort(order.begin(),
              order.end(),
              [](const EdgeKey& lhs, const EdgeKey& rhs) {
                  if (lhs.a != rhs.a)
                  {
                      return lhs.a > rhs.a;
                  }
                  return lhs.b > rhs.b;
              });
    return order;
}

bool
OspfRsvpRouteProvider::IsDuplicateAgainst(
    const EdgeSequence& candidateEdges,
    const std::vector<EdgeSequence>& existingEdgeSequences) const
{
    for (const auto& existingEdges : existingEdgeSequences)
    {
        if (candidateEdges == existingEdges)
        {
            return true;
        }
    }
    return false;
}

bool
OspfRsvpRouteProvider::FindAlternatePathWithRelaxation(
    const LogicalAdjacency& graph,
    uint32_t srcNodeId,
    uint32_t dstNodeId,
    const std::set<EdgeKey>& initialBlockedEdges,
    const std::vector<EdgeSequence>& existingEdgeSequences,
    std::vector<uint32_t>& outPathNodes) const
{
    outPathNodes.clear();

    std::set<EdgeKey> blockedEdges = initialBlockedEdges;

    std::vector<uint32_t> candidate;
    if (ComputeShortestPathOnLogicalGraph(graph, srcNodeId, dstNodeId, blockedEdges, candidate))
    {
        const EdgeSequence candidateEdges = BuildPathEdgeSequence(candidate);
        if (!IsDuplicateAgainst(candidateEdges, existingEdgeSequences))
        {
            outPathNodes = candidate;
            return true;
        }
    }

    const auto restoreOrder = BuildDeterministicRestoreOrder(blockedEdges);
    for (const auto& restoreEdge : restoreOrder)
    {
        blockedEdges.erase(restoreEdge);

        candidate.clear();
        if (!ComputeShortestPathOnLogicalGraph(graph, srcNodeId, dstNodeId, blockedEdges, candidate))
        {
            continue;
        }

        const EdgeSequence candidateEdges = BuildPathEdgeSequence(candidate);
        if (IsDuplicateAgainst(candidateEdges, existingEdgeSequences))
        {
            continue;
        }

        outPathNodes = candidate;
        return true;
    }

    return false;
}

bool
OspfRsvpRouteProvider::BuildOspfAlternateMrPath(
    uint32_t srcNodeId,
    uint32_t dstNodeId,
    uint32_t pathId,
    const std::vector<uint32_t>& primaryPath,
    const std::vector<EdgeSequence>& existingEdgeSequences,
    const std::set<EdgeKey>& blockedEdges)
{
    const OspfAlternateAdjacency graph = BuildOspfAlternateGraphAdjacency();
    if (graph.empty() || primaryPath.size() < 2)
    {
        return false;
    }
    if (pathId == MR_ALTERNATE_PATH3_ID &&
        GetMrPathSource(srcNodeId, dstNodeId, MR_ALTERNATE_PATH2_ID) !=
            OspfRsvpPathSource::OSPF_ALTERNATE_ROUTE)
    {
        return false;
    }

    const uint32_t primaryEgressNodeId = primaryPath[primaryPath.size() - 2];
    if (graph.find(srcNodeId) == graph.end() || graph.find(primaryEgressNodeId) == graph.end())
    {
        return false;
    }

    auto makeFullPath = [dstNodeId](std::vector<uint32_t> satellitePath) {
        if (satellitePath.empty() || satellitePath.back() != dstNodeId)
        {
            satellitePath.push_back(dstNodeId);
        }
        return satellitePath;
    };

    auto isUsableCandidate = [this, &existingEdgeSequences](
                                 const std::vector<uint32_t>& fullPath) {
        if (fullPath.size() < 2)
        {
            return false;
        }
        const EdgeSequence candidateEdges = BuildPathEdgeSequence(fullPath);
        return !IsDuplicateAgainst(candidateEdges, existingEdgeSequences);
    };

    std::set<EdgeKey> currentBlockedEdges = blockedEdges;
    std::vector<uint32_t> satellitePath;
    uint32_t pathCost = 0;
    std::vector<EdgeKey> restoredEdges;
    bool found = false;
    bool foundAfterRelaxation = false;

    if (ComputeShortestPathOnOspfAlternateGraph(graph,
                                                srcNodeId,
                                                primaryEgressNodeId,
                                                currentBlockedEdges,
                                                satellitePath,
                                                pathCost))
    {
        found = isUsableCandidate(makeFullPath(satellitePath));
    }

    if (!found)
    {
        std::vector<EdgeKey> restoreOrder(currentBlockedEdges.begin(), currentBlockedEdges.end());
        std::sort(restoreOrder.begin(), restoreOrder.end(), [](const EdgeKey& lhs, const EdgeKey& rhs) {
            if (lhs.a != rhs.a)
            {
                return lhs.a < rhs.a;
            }
            return lhs.b < rhs.b;
        });

        for (const auto& restoreEdge : restoreOrder)
        {
            currentBlockedEdges.erase(restoreEdge);
            restoredEdges.push_back(restoreEdge);

            satellitePath.clear();
            pathCost = 0;
            if (!ComputeShortestPathOnOspfAlternateGraph(graph,
                                                         srcNodeId,
                                                         primaryEgressNodeId,
                                                         currentBlockedEdges,
                                                         satellitePath,
                                                         pathCost))
            {
                continue;
            }

            if (!isUsableCandidate(makeFullPath(satellitePath)))
            {
                continue;
            }
            found = true;
            foundAfterRelaxation = true;
            break;
        }
    }

    if (!found)
    {
        return false;
    }

    std::vector<uint32_t> alternatePathNodes = makeFullPath(satellitePath);
    std::vector<MrPathEntry> entries;
    if (!BuildMrPathEntriesFromNodes(srcNodeId, dstNodeId, pathId, alternatePathNodes, entries))
    {
        NS_LOG_WARN("BuildOspfAlternateMrPath failed: cannot resolve next-hop addresses for src="
                    << srcNodeId << " dst=" << dstNodeId << " pathId=" << pathId
                    << " path=" << PathNodesToString(alternatePathNodes));
        return false;
    }

    std::ostringstream reason;
    if (pathId == MR_ALTERNATE_PATH2_ID)
    {
        reason << "alternate path computed from aggregated OSPF control-plane graph after removing primary ISL edges";
    }
    else
    {
        reason << "second alternate path computed from aggregated OSPF control-plane graph after removing accepted ISL edges";
    }
    reason << " cost=" << pathCost;
    if (foundAfterRelaxation)
    {
        reason << " relaxedEdges=" << restoredEdges.size() << " restoredEdges=";
        for (size_t i = 0; i < restoredEdges.size(); ++i)
        {
            if (i != 0)
            {
                reason << "|";
            }
            reason << restoredEdges[i].a << "-" << restoredEdges[i].b;
        }
    }

    const MrPathKey key = MakeMrPathKey(srcNodeId, dstNodeId, pathId);
    m_mrPathTable[key] = entries;
    m_mrPathSourceTable[key] = OspfRsvpPathSource::OSPF_ALTERNATE_ROUTE;
    m_mrPathBuildReasonTable[key] = reason.str();

    NS_LOG_INFO("BuildOspfAlternateMrPath success: src="
                << srcNodeId << " dst=" << dstNodeId << " pathId=" << pathId
                << " path=" << PathNodesToString(alternatePathNodes));
    return true;
}

std::string
OspfRsvpRouteProvider::PathNodesToString(const std::vector<uint32_t>& pathNodes) const
{
    if (pathNodes.empty())
    {
        return "<empty>";
    }

    std::ostringstream oss;
    for (size_t i = 0; i < pathNodes.size(); ++i)
    {
        if (i != 0)
        {
            oss << "->";
        }
        oss << pathNodes[i];
    }
    return oss.str();
}

OspfRsvpRouteProvider::MrPathKey
OspfRsvpRouteProvider::MakeMrPathKey(uint32_t srcNodeId, uint32_t dstNodeId, uint32_t pathId) const
{
    MrPathKey key;
    key.srcNodeId = srcNodeId;
    key.dstNodeId = dstNodeId;
    key.pathId = pathId;
    return key;
}

Ipv4Address
OspfRsvpRouteProvider::ResolveLocalAddress(uint32_t interfaceIndex) const
{
    if (!m_node)
    {
        NS_LOG_WARN("ResolveLocalAddress failed: node is not set");
        return Ipv4Address::GetAny();
    }

    Ptr<Ipv4> ipv4 = m_node->GetObject<Ipv4>();
    if (!ipv4)
    {
        NS_LOG_WARN("ResolveLocalAddress failed: node has no Ipv4 object");
        return Ipv4Address::GetAny();
    }

    if (interfaceIndex >= ipv4->GetNInterfaces())
    {
        NS_LOG_WARN("ResolveLocalAddress failed: interface index "
                    << interfaceIndex << " is out of range");
        return Ipv4Address::GetAny();
    }

    if (ipv4->GetNAddresses(interfaceIndex) == 0)
    {
        NS_LOG_WARN("ResolveLocalAddress failed: interface "
                    << interfaceIndex << " has no addresses");
        return Ipv4Address::GetAny();
    }

    const Ipv4Address localAddress = ipv4->GetAddress(interfaceIndex, 0).GetLocal();
    if (localAddress == Ipv4Address::GetAny())
    {
        NS_LOG_WARN("ResolveLocalAddress failed: interface "
                    << interfaceIndex << " resolved to 0.0.0.0");
        return Ipv4Address::GetAny();
    }
    return localAddress;
}

bool
OspfRsvpRouteProvider::LookupMrNextHop(uint32_t srcNodeId,
                                       uint32_t dstNodeId,
                                       uint32_t pathId,
                                       uint32_t currentNodeId,
                                       Ipv4Address& nextHop) const
{
    nextHop = Ipv4Address::GetAny();

    const MrPathKey key = MakeMrPathKey(srcNodeId, dstNodeId, pathId);
    auto it = m_mrPathTable.find(key);
    if (it == m_mrPathTable.end())
    {
        NS_LOG_DEBUG("LookupMrNextHop: no MR path table entry for src="
                     << srcNodeId << " dst=" << dstNodeId << " pathId=" << pathId);
        return false;
    }

    const std::vector<MrPathEntry>& entries = it->second;
    for (const auto& entry : entries)
    {
        if (entry.currentNodeId == currentNodeId)
        {
            nextHop = entry.nextHopAddress;
            NS_LOG_DEBUG("LookupMrNextHop: found next hop for src="
                         << srcNodeId << " dst=" << dstNodeId << " pathId=" << pathId
                         << " currentNode=" << currentNodeId << " nextHop=" << nextHop);
            return true;
        }
    }

    NS_LOG_DEBUG("LookupMrNextHop: currentNodeId=" << currentNodeId
                                                    << " not found in MR path table for src="
                                                    << srcNodeId << " dst=" << dstNodeId
                                                    << " pathId=" << pathId);
    return false;
}

} // namespace ns3
