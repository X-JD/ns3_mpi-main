/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
#ifndef OSPF_RSVP_ROUTE_PROVIDER_H
#define OSPF_RSVP_ROUTE_PROVIDER_H

#include "rsvp-route-provider.h"

#include "ns3/ipv4-address.h"
#include "ns3/ospf-app.h"
#include "ns3/ptr.h"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace ns3
{

class Node;

enum class OspfRsvpPathSource
{
    OSPF_PRIMARY_ROUTE,
    OSPF_ALTERNATE_ROUTE,
    TOPOLOGY_FALLBACK,
    UNKNOWN
};

std::string ToString(OspfRsvpPathSource source);

/**
 * \ingroup applications
 * \brief OSPF 到 RSVP 路由查询结果的适配器。
 *
 * RSVP 在当前实现中只需要“下一跳 + 出接口 + 度量”这类转发线索。
 * 该类将 OspfApp 的查路结果转换为 RsvpRouteProvider::RouteResult，
 * 使 RSVP 控制面无需直接依赖 OSPF 细节。
 *
 * \note 当前模型只覆盖简化 unicast 场景。
 */
class OspfRsvpRouteProvider : public RsvpRouteProvider
{
  public:
    struct OspfAlternateGraphEdge
    {
        uint32_t fromNodeId = 0;
        uint32_t toNodeId = 0;
        uint32_t metric = 0;
    };

    struct MrPathEntry
    {
        uint32_t srcNodeId = 0;
        uint32_t dstNodeId = 0;
        uint32_t pathId = 1;
        uint32_t currentNodeId = 0;
        uint32_t nextHopNodeId = 0;
        Ipv4Address nextHopAddress = Ipv4Address::GetAny();
        // Placeholder metric for first implementation: currently uses total hop count of the path.
        uint32_t cost = 0;
        std::vector<uint32_t> pathNodes;
    };

    static TypeId GetTypeId();

    OspfRsvpRouteProvider();
    ~OspfRsvpRouteProvider() override;

    /**
     * \brief 绑定 OspfApp 以执行 LookupRoute 查询。
     */
    void SetOspfApp(Ptr<OspfApp> ospf);
    Ptr<OspfApp> GetOspfApp() const;

    /**
     * \brief 绑定所属节点，用于解析出接口对应的本地地址。
     */
    void SetNode(Ptr<Node> node);
    Ptr<Node> GetNode() const;

    /**
     * \brief 查询 destination 的下一跳。
     *
     * 若 OSPF 返回 gateway=0.0.0.0（直连），实现会将 nextHop 解析为
     * destination，以满足 RSVP 发送控制消息时对“具体下一跳地址”的需要。
     */
    RouteResult Lookup(Ipv4Address destination) const override;
    std::vector<RsvpNextHop> GetEqualCostNextHops(Ipv4Address destination,
                                                   uint32_t maxPaths) const override;

    /**
     * \brief Set the aggregated OSPF control-plane graph used for MR alternate paths.
     *
     * The caller must build these edges from OspfApp::ExportOspfControlPlaneGraph()
     * across the OSPF-speaking satellite nodes.  The provider treats this as a
     * strict OSPF-derived graph and uses it before falling back to simulation
     * topology connectivity.
     */
    void SetAggregatedOspfControlPlaneGraph(const std::vector<OspfAlternateGraphEdge>& edges);

    /**
     * \brief Provide the OSPF candidate primary path used by the scenario.
     *
     * If present and resolvable, BuildPrimaryMrPath() installs this path as
     * pathId=1.  Without a hint the provider keeps its original hop-by-hop OSPF
     * route tracing behavior.
     */
    void SetPrimaryMrPathHint(uint32_t srcNodeId,
                              uint32_t dstNodeId,
                              const std::vector<uint32_t>& pathNodes);

    /**
     * \brief Enable/disable simulation physical-topology fallback for alternate MR paths.
     *
     * When disabled, pathId=2/pathId=3 use only the aggregated OSPF control-plane graph.
     * The default is true to preserve previous provider behavior.
     */
    void SetEnableTopologyFallback(bool enable);
    bool GetEnableTopologyFallback() const;

    /**
     * \brief Export OSPF primary path (fixed pathId=1) into MR path table.
     *
     * The method traces hop-by-hop from srcNodeId to dstNodeId using existing
     * OSPF route lookup results on each node and stores the exported path table.
     * On failure the previous record for (src,dst,pathId=1) is cleared.
     */
    bool BuildPrimaryMrPath(uint32_t srcNodeId, uint32_t dstNodeId);

    /**
     * \brief Build MR path entries up to maxPaths (1..3).
     *
     * pathId=1 uses current OSPF route lookup trace.
     * pathId=2/pathId=3 first use the caller-supplied aggregated OSPF
     * control-plane graph.  The local logical topology graph is only a
     * fallback and is reported as TOPOLOGY_FALLBACK.
     */
    bool BuildMrPaths(uint32_t srcNodeId, uint32_t dstNodeId, uint32_t maxPaths);

    /**
     * \brief Build one MR pathId.
     *
     * - pathId=1: same behavior as BuildPrimaryMrPath().
     * - pathId=2/3: edge-blocking SPF on aggregated OSPF graph, then topology fallback.
     *   Shared nodes are allowed; link overlap is minimized first.
     */
    bool BuildMrPath(uint32_t srcNodeId, uint32_t dstNodeId, uint32_t pathId);

    /**
     * \brief Build alternate MR paths (pathId=2/pathId=3) up to maxPaths.
     */
    bool BuildAlternateMrPaths(uint32_t srcNodeId, uint32_t dstNodeId, uint32_t maxPaths);

    bool HasMrPath(uint32_t srcNodeId, uint32_t dstNodeId, uint32_t pathId) const;

    std::vector<MrPathEntry> GetMrPathEntries(uint32_t srcNodeId,
                                              uint32_t dstNodeId,
                                              uint32_t pathId) const;

    std::vector<uint32_t> GetMrPathNodes(uint32_t srcNodeId,
                                         uint32_t dstNodeId,
                                         uint32_t pathId) const;

    OspfRsvpPathSource GetMrPathSource(uint32_t srcNodeId,
                                       uint32_t dstNodeId,
                                       uint32_t pathId) const;

    std::string GetMrPathBuildReason(uint32_t srcNodeId,
                                     uint32_t dstNodeId,
                                     uint32_t pathId) const;

    std::vector<OspfApp::OspfControlPlaneEdge> ExportProviderOspfGraphForDebug() const;

    std::string BuildOspfControlPlaneGraphDebugReport(
        uint32_t srcNodeId,
        uint32_t dstNodeId,
        const std::vector<uint32_t>& primaryPath) const;

    /**
     * \brief Lookup MR-aware next hop for a specific pathId at currentNodeId.
     *
     * This method queries the MR path table to find the next hop address
     * for forwarding an MR PATH message along a specific pathId route.
     *
     * \param srcNodeId Source node ID
     * \param dstNodeId Destination node ID
     * \param pathId MR path identifier (1, 2, or 3)
     * \param currentNodeId Current node ID where lookup is performed
     * \param nextHop Output parameter for next hop address
     * \return true if next hop found, false otherwise
     */
    bool LookupMrNextHop(uint32_t srcNodeId,
                         uint32_t dstNodeId,
                         uint32_t pathId,
                         uint32_t currentNodeId,
                         Ipv4Address& nextHop) const;

  private:
    struct MrPathKey
    {
        uint32_t srcNodeId = 0;
        uint32_t dstNodeId = 0;
        uint32_t pathId = 0;

        bool operator<(const MrPathKey& other) const;
    };

    static constexpr uint32_t MR_PRIMARY_PATH_ID = 1;
    static constexpr uint32_t MR_ALTERNATE_PATH2_ID = 2;
    static constexpr uint32_t MR_ALTERNATE_PATH3_ID = 3;
    static constexpr uint32_t MR_MAX_PATH_ID = 3;

    struct EdgeKey
    {
        uint32_t a = 0;
        uint32_t b = 0;

        bool operator<(const EdgeKey& other) const;
        bool operator==(const EdgeKey& other) const;
    };

    using LogicalAdjacency = std::map<uint32_t, std::set<uint32_t>>;
    using OspfAlternateAdjacency = std::map<uint32_t, std::vector<std::pair<uint32_t, uint32_t>>>;
    using EdgeSequence = std::vector<EdgeKey>;

    Ptr<OspfApp> FindOspfAppOnNode(Ptr<Node> node) const;
    Ptr<Node> FindNodeById(uint32_t nodeId) const;
    Ipv4Address ResolvePrimaryAddress(Ptr<Node> node) const;
    bool ResolveNodeIdByAddress(Ipv4Address address, uint32_t& nodeId) const;
    bool ResolveNextHopAddressOnLink(uint32_t currentNodeId,
                                     uint32_t nextHopNodeId,
                                     Ipv4Address& nextHopAddress) const;
    LogicalAdjacency BuildLogicalTopologyGraph() const;
    OspfAlternateAdjacency BuildOspfAlternateGraphAdjacency() const;
    bool ComputeShortestPathOnLogicalGraph(const LogicalAdjacency& graph,
                                           uint32_t srcNodeId,
                                           uint32_t dstNodeId,
                                           const std::set<EdgeKey>& blockedEdges,
                                           std::vector<uint32_t>& pathNodes) const;
    bool ComputeShortestPathOnOspfAlternateGraph(const OspfAlternateAdjacency& graph,
                                                 uint32_t srcNodeId,
                                                 uint32_t dstNodeId,
                                                 const std::set<EdgeKey>& blockedEdges,
                                                 std::vector<uint32_t>& pathNodes,
                                                 uint32_t& pathCost) const;
    bool BuildMrPathEntriesFromNodes(uint32_t srcNodeId,
                                     uint32_t dstNodeId,
                                     uint32_t pathId,
                                     const std::vector<uint32_t>& pathNodes,
                                     std::vector<MrPathEntry>& entries) const;
    EdgeKey MakeEdgeKey(uint32_t u, uint32_t v) const;
    std::set<EdgeKey> CollectPathEdges(const std::vector<uint32_t>& pathNodes) const;
    EdgeSequence BuildPathEdgeSequence(const std::vector<uint32_t>& pathNodes) const;
    // Deterministic blocked-edge recovery order for stable tests:
    // restore larger physical link key (minNodeId,maxNodeId) first.
    std::vector<EdgeKey> BuildDeterministicRestoreOrder(const std::set<EdgeKey>& blockedEdges) const;
    bool IsDuplicateAgainst(const EdgeSequence& candidateEdges,
                            const std::vector<EdgeSequence>& existingEdgeSequences) const;
    bool FindAlternatePathWithRelaxation(const LogicalAdjacency& graph,
                                         uint32_t srcNodeId,
                                         uint32_t dstNodeId,
                                         const std::set<EdgeKey>& initialBlockedEdges,
                                         const std::vector<EdgeSequence>& existingEdgeSequences,
                                         std::vector<uint32_t>& outPathNodes) const;
    bool BuildOspfAlternateMrPath(uint32_t srcNodeId,
                                  uint32_t dstNodeId,
                                  uint32_t pathId,
                                  const std::vector<uint32_t>& primaryPath,
                                  const std::vector<EdgeSequence>& existingEdgeSequences,
                                  const std::set<EdgeKey>& blockedEdges);
    std::string PathNodesToString(const std::vector<uint32_t>& pathNodes) const;
    MrPathKey MakeMrPathKey(uint32_t srcNodeId, uint32_t dstNodeId, uint32_t pathId) const;

    Ipv4Address ResolveLocalAddress(uint32_t interfaceIndex) const;

    Ptr<OspfApp> m_ospf;
    Ptr<Node> m_node;
    std::map<MrPathKey, std::vector<MrPathEntry>> m_mrPathTable;
    std::map<MrPathKey, OspfRsvpPathSource> m_mrPathSourceTable;
    std::map<MrPathKey, std::string> m_mrPathBuildReasonTable;
    std::vector<OspfAlternateGraphEdge> m_aggregatedOspfGraphEdges;
    std::map<std::pair<uint32_t, uint32_t>, std::vector<uint32_t>> m_primaryPathHints;
    bool m_enableTopologyFallback = true;
};

} // namespace ns3

#endif /* OSPF_RSVP_ROUTE_PROVIDER_H */
