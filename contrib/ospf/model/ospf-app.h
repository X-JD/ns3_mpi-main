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

#ifndef OSPF_APP_H
#define OSPF_APP_H

#include "ns3/application.h"
#include "ns3/event-id.h"
#include "ns3/ptr.h"
#include "ns3/address.h"
#include "ns3/traced-callback.h"
#include "ns3/ipv4-routing-table-entry.h"
#include "ns3/ipv4-static-routing-helper.h"
#include "ns3/random-variable-stream.h"
#include "ns3/ospf-header.h"
#include "ns3/ospf-dbd.h"
#include "ns3/ospf-hello.h"
#include "ns3/ls-ack.h"
#include "ns3/ls-update.h"
#include "ns3/lsa-header.h"
#include "ns3/router-lsa.h"
#include "ns3/l1-summary-lsa.h"
#include "ns3/area-lsa.h"
#include "ns3/l2-summary-lsa.h"
#include "ns3/ospf-app-helper.h"
#include "next-hop.h"
#include "ospf-interface.h"
#include "unordered_map"
#include "queue"
#include "filesystem"

#include <memory>
#include <map>
#include <set>
#include <cstdint>
#include <limits>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#ifndef NS3_OSPF_ENABLE_INTERNAL_PROBE
#define NS3_OSPF_ENABLE_INTERNAL_PROBE 0
#endif

#if NS3_OSPF_ENABLE_INTERNAL_PROBE
#define NS3_OSPF_DEBUG_HASH_FIELD(name) uint64_t name{0};
#else
#define NS3_OSPF_DEBUG_HASH_FIELD(name) uint64_t name{0};
#endif

namespace ns3 {
class OspfAppIo;
class OspfNeighborFsm;
class OspfLsaProcessor;
class OspfStateSerializer;
class OspfAppSockets;
class OspfAppLogging;
class OspfAppRng;
class OspfAreaLeaderController;
class OspfRoutingEngine;
class Ipv4;
class Ipv4InterfaceAddress;
 
/**
 * \ingroup applications 
 * \defgroup ospf Ospf
 */

/**
 * \ingroup ospf
 *
 * \brief An OSPF app, creates IP sockets and fills up routing table.
 */
class OspfApp : public Application
{
public:
  using NeighborMetric = std::pair<uint32_t, uint32_t>;
  using MetricsAdjList = std::vector<std::vector<NeighborMetric>>;

  /**
   * \brief Get the type ID.
   * \return the object TypeId
   */
  static TypeId GetTypeId (void);
  OspfApp ();
  virtual ~OspfApp ();

  /**
   * \brief Enable/disable the OSPF protocol at runtime.
   *
   * This is separate from the ns-3 Application lifecycle and is intended to
   * model "adding/removing" an OSPF router during a simulation by starting or
   * stopping protocol traffic and state.
   */
  void Enable ();
  void Disable ();
  bool IsEnabled () const;

  /**
   * \brief Set a pointer to a routing table.
   * \param ipv4Routing Ipv4 routing table
   */
  void SetRouting (Ptr<Ipv4StaticRouting> ipv4Routing);

  /**
   * \brief Lookup best matching network route for a destination host address.
   *
   * Selection rule follows OSPF tests:
   * longest prefix first, then lower metric as tie-breaker.
   *
   * \param destination destination host address to lookup
   * \param route output route entry (destination network/mask, next-hop, interface)
   * \param metric output route metric
   * \return true when a matching route is found
   */
  bool LookupRoute (Ipv4Address destination, Ipv4RoutingTableEntry& route, uint32_t& metric) const;

  /**
   * \brief Lookup all equal-cost best routes for a destination host address.
   *
   * Selection rule:
   * 1) longest prefix match;
   * 2) among the best prefix length, keep all routes with minimum metric.
   *
   * \param destination destination host address to lookup
   * \param routes output equal-cost best routes
   * \param metric output minimum metric shared by returned routes
   * \return true when at least one matching route is found
   */
  bool LookupEqualCostRoutes (Ipv4Address destination,
                              std::vector<Ipv4RoutingTableEntry>& routes,
                              uint32_t& metric) const;
  
  /**
   * \brief Register network devices as OSPF interfaces.Abs
   * 
   * 0th index must be loopback TODO: make this more elegant #14
   * 
   * \param devs Net device container to beregisted
   */
  void SetBoundNetDevices (NetDeviceContainer devs);

  /**
   * \brief Restrict OSPF participation to the specified real interface indices.
   *
   * Interface 0 (loopback) is always kept internally, but only the listed
   * non-loopback interfaces will participate in OSPF sockets, adjacency,
   * connected-prefix advertisement, and area attachment logic.
   */
  void SetParticipatingInterfaces (const std::vector<uint32_t>& ifIndices);

  /**
   * \brief Return whether a real interface index participates in OSPF.
   */
  bool IsInterfaceParticipating (uint32_t ifIndex) const;

  /**
   * \brief Export the currently participating non-loopback interfaces.
   */
  std::vector<uint32_t> GetParticipatingInterfaces () const;

  /**
   * \brief Add reachable address and mask
   * \param ifIndex interface to bind
   * \param address address assigned to the ID
   * \param mask the area prefix mask
   */
  void AddReachableAddress (uint32_t ifIndex, Ipv4Address address, Ipv4Mask mask,
                            Ipv4Address gateway, uint32_t metric);
  void AddReachableAddress (uint32_t ifIndex, Ipv4Address address, Ipv4Mask mask);
  // Not a deep copy. TODO: make it a proper class with a proper, faster comparator
  // Return whether the prefixes have changed
  bool SetReachableAddresses (
      std::vector<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint32_t>>);

  /**
   * \brief Add IPs from all interfaces to the ifIndex interface
   * \param ifIndex interface index
   */
  void AddAllReachableAddresses (uint32_t ifIndex);

  /**
   * \brief Remove addresses from the interface until empty or hitting localhost
   * \param ifIndex interface index
   */
  void ClearReachableAddresses (uint32_t ifIndex);

  /**
   * \brief Remove reachable address and mask
   * \param address address assigned to the ID
   * \param mask the area prefix mask
   */
  void RemoveReachableAddress (uint32_t ifIndex, Ipv4Address address, Ipv4Mask mask);

  /**
   * \brief Set inteface areas.
   * \param area the area ID
   */
  void SetArea (uint32_t area);

  /**
   * \brief Set area for a specific interface.
   * \param ifIndex interface index
   * \param area area ID
   */
  void SetInterfaceArea (uint32_t ifIndex, uint32_t area);

  /**
   * \brief Get inteface areas.
   * \return the area ID
   */
  uint32_t GetArea ();

  /**
   * \brief Get area of a specific interface.
   * \param ifIndex interface index
   * \return interface area ID (default area when unknown)
   */
  uint32_t GetInterfaceArea (uint32_t ifIndex) const;

  /**
   * \brief Get all areas attached to local non-loopback interfaces.
   * \return set of attached area IDs
   */
  std::set<uint32_t> GetAttachedAreas () const;

  /**
   * \brief Return true when router is attached to more than one area.
   */
  bool IsAbr () const;

  /**
   * \brief Set the area leader status
   * \param isLeader the status of area leader
   */
  void SetAreaLeader (bool isLeader);

  /**
   * \brief Set if LSAs are already preloaded
   * \param doInitialize the status
   */
  void SetDoInitialize (bool doInitialize);

  /**
   * \brief Get area mask.
   * \return the area mask
   */
  Ipv4Mask GetAreaMask ();

  /**
   * \brief Set inteface metrices.
   * \param metrices Routing metrices to be registed
   */
  void SetMetrices (std::vector<uint32_t> metrices);

  /**
   * \brief Set inteface metrices.
   * \param metrices Routing metrices to be registed
   */
  uint32_t GetMetric (uint32_t ifIndex);

  /**
   * \brief 安装OSPF应用并为所有节点设置接口度量值
   * \param ospfAppHelper OSPF应用助手，用于在节点上安装OSPF应用
   * \param c 节点容器，包含所有需要安装OSPF应用和设置度量值的节点
   * \param metrics 邻接表形式的度量值，metrics[i]为节点i的邻接边集合，
   *                每条边格式为<neighborNodeId, metric>，无向链路应在双向都存在（对称）
   * \return 包含所有节点OSPF应用实例的ApplicationContainer
   * 
   * 该函数首先检查度量值矩阵大小是否与节点数量匹配，然后遍历所有节点，
   * 为每个节点安装OSPF应用，构建接口度量值向量，设置度量值和可达地址，
   * 最后返回包含所有OSPF应用实例的容器。
   */
  static ApplicationContainer SetAllNodesMetrices(
          OspfAppHelper& ospfAppHelper,  
          NodeContainer& c,            
          MetricsAdjList* metrics
  ); // 安装OSPF应用并为所有节点设置接口度量值

  /**
   * \brief 为所有节点设置OSPF接口度量值
   * \param ospfApp OSPF应用容器，包含所有节点的OSPF应用实例
   * \param c 节点容器，包含所有需要设置度量值的节点
   * \param metrics 邻接表形式的度量值，metrics[i]为节点i的邻接边集合，
   *                每条边格式为<neighborNodeId, metric>，无向链路应在双向都存在（对称）
   * \return 无返回值
   * 
   * 该函数遍历所有节点，为每个节点的OSPF接口设置度量值。
   * 首先检查度量值矩阵大小是否与节点数量匹配，然后为每个节点构建接口度量值向量，
   * 其中loopback接口(接口0)的度量值为0，非loopback接口的度量值从邻接矩阵中获取。
   * 最后调用OSPF应用的SetMetrices和AddAllReachableAddresses方法设置度量值和可达地址。
   */
  static void UpdateAllNodesMetrices(
          ApplicationContainer& ospfApp,  
          NodeContainer& c,            
          MetricsAdjList* metrics
  ); // 为所有节点已有的OSPF应用设置接口度量值

  /**
   * \brief 定时更新所有节点的OSPF接口度量值
   * \param ospfApp OSPF应用容器，包含所有节点的OSPF应用实例
   * \param c 节点容器，包含所有需要设置度量值的节点
   * \param metrics 邻接表形式的度量值，metrics[i]为节点i的邻接边集合，
   *                每条边格式为<neighborNodeId, metric>，无向链路应在双向都存在（对称）
   * \return 无返回值
   */
  static void ScheduleUpdateMetrices (
            ApplicationContainer& ospfApp,  
            NodeContainer& c,            
            MetricsAdjList* metrics,
            Time UpdateMetricesTime
  ); // 定时更新所有节点的OSPF接口度量值

  static void ScheduleUpdateMetricesImpl (
            ApplicationContainer ospfApp,  
            NodeContainer c,            
            MetricsAdjList* metrices,
            Time UpdateMetricesTime
  ); // 定时更新所有节点的OSPF接口度量值的具体实现

  /**
   * \brief Set router ID.
   * \param routerId Router ID of this router
   */
  void SetRouterId (Ipv4Address routerId);

  /**
   * \brief Get router ID.
   * \return routerId Router ID of this router
   */
  Ipv4Address GetRouterId ();

  /**
   * \brief Get LSDB; only use for testing/debugging
   */
  std::map<uint32_t, std::pair<LsaHeader, Ptr<RouterLsa>>> GetLsdb ();
  std::map<uint32_t, std::pair<LsaHeader, Ptr<L1SummaryLsa>>> GetL1SummaryLsdb ();
  std::map<uint32_t, std::pair<LsaHeader, Ptr<AreaLsa>>> GetAreaLsdb ();
  std::map<uint32_t, std::pair<LsaHeader, Ptr<L2SummaryLsa>>> GetL2SummaryLsdb ();
  /**
   * \brief Print Router LSDB
   */
  void PrintLsdb ();
  /**
   * \brief Print AS External LSDB
   */
  void PrintL1SummaryLsdb ();
  /**
   * \brief Print AreaLSDB
   */
  void PrintAreaLsdb ();
  /**
   * \brief Print SummaryLSDB
   */
  void PrintL2SummaryLsdb ();

  /**
   * \brief Print LSDB.
   * \param dirName directory name
   * \param dirName file name
   */
  void PrintRouting (std::filesystem::path dirName, std::string filename);

  struct ExportedRouteEntry
  {
    Ipv4Address dest;
    Ipv4Mask mask;
    Ipv4Address gateway;
    uint32_t interfaceIndex{0};
    uint32_t metric{0};
    bool isHost{false};
    bool isGateway{false};
  };

  /**
   * \brief Export structured route entries from the installed routing table.
   * \return vector of route entries consumable by C++ callers.
   */
  std::vector<ExportedRouteEntry> ExportRoutes () const;

  struct ExportedRouterNextHop
  {
    Ipv4Address routerId;
    Ipv4Address gateway;
    uint32_t interfaceIndex{0};
    uint32_t metric{0};
  };

  /**
   * \brief Export per-router shortest-path next hops computed by OSPF.
   *
   * This is a structured view of the internal SPF result and is useful when
   * connected-prefix routes are insufficient to reconstruct hop-by-hop paths.
   */
  std::vector<ExportedRouterNextHop> ExportRouterNextHops () const;

  struct OspfControlPlaneEdge
  {
    uint32_t fromRouterId{0};
    uint32_t toRouterId{0};
    uint32_t fromNodeId{std::numeric_limits<uint32_t>::max ()};
    uint32_t toNodeId{std::numeric_limits<uint32_t>::max ()};
    uint32_t metric{0};
  };

  /**
   * \brief Export directed L1 SPF candidate edges from Router-LSA LSDB.
   *
   * This is a read-only control-plane view. It walks m_routerLsdb and exports
   * valid type-1 Router-LSA links with non-zero metrics, matching the edge
   * source used by UpdateL1ShortestPath(). It does not inspect NodeList,
   * NetDevice, Channel, or any physical topology object.
   */
  std::vector<OspfControlPlaneEdge> ExportOspfControlPlaneGraph () const;

  struct ExportedResolvedFirstHop
  {
    uint32_t currentNodeId{0};
    Ipv4Address currentRouterId;
    Ipv4Address targetRouterId;
    uint32_t targetArea{0};
    Ipv4Address gateway;
    uint32_t interfaceIndex{0};
    uint32_t metric{0};
    Ipv4Address matchedDest;
    Ipv4Mask matchedMask;
    bool exactRouterNextHop{false};
    bool areaResolvedNextHop{false};
  };

  struct ResolvedFirstHopTarget
  {
    Ipv4Address routerId;
    uint32_t area{0};
  };

  /**
   * \brief Export the resolved first hop toward arbitrary target router IDs.
   *
   * The method preserves router-id level identity for callers while reusing
   * already computed OSPF state: exact SPF next hops are preferred, and missing
   * router IDs are resolved through the installed OSPF static routes using
   * longest-prefix match. It does not recompute SPF or parse printed routing
   * output.
   */
  std::vector<ExportedResolvedFirstHop>
  ExportResolvedRouterFirstHops (const std::vector<Ipv4Address>& targetRouterIds) const;

  /**
   * \brief Export resolved first hops for target router IDs with known target areas.
   *
   * This variant can resolve remote non-ABR routers via the already computed
   * shortest-border-router state when no exact L1 router next-hop exists.
   */
  std::vector<ExportedResolvedFirstHop>
  ExportResolvedRouterFirstHops (const std::vector<ResolvedFirstHopTarget>& targets) const;

  struct ExportedNeighborEntry
  {
    uint32_t interfaceIndex{0};
    Ipv4Address routerId;
    Ipv4Address ipAddress;
    uint32_t area{0};
    uint32_t state{0};
  };

  /**
   * \brief Export current neighbor state for participating interfaces.
   */
  std::vector<ExportedNeighborEntry> ExportNeighborsStructured () const;

  /**
   * \brief Print interface areas.
   */
  void PrintAreas ();

  /**
   * \brief Get Router LSDB hash for comparison.
   * \return Router LSDB hash
   */
  uint32_t GetLsdbHash ();

  /**
   * \brief Get AS External LSDB hash for comparison.
   * \return Router LSDB hash
   */
  uint32_t GetL1SummaryLsdbHash ();

  /**
   * \brief Get Area LSDB hash for comparison.
   * \return Area LSDB hash
   */
  uint32_t GetAreaLsdbHash ();

  /**
   * \brief Get Summary LSDB hash for comparison.
   * \return Summary LSDB hash
   */
  uint32_t GetL2SummaryLsdbHash ();

  /**
   * \brief Print LSDB hash.
   */
  void PrintLsdbHash ();

  /**
   * \brief Print Area LSDB hash.
   */
  void PrintAreaLsdbHash ();
  /**
   * \brief AddNeighbor
  */
  void AddNeighbor (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor);

  /**
   * \brief InjectLsa
  */
  void InjectLsa (std::vector<std::pair<LsaHeader, Ptr<Lsa>>> lsaList);

  // Import Export
  /**
   * \brief Export both LSDB and neighbors in one-go.
   * \param dirName directory name
   * \param nodeName node name
  */
  void ExportOspf (std::filesystem::path dirName, std::string nodeName);
  /**
   * \brief Export LSDB.
   * \param dirName directory name
   * \param filename file name
  */
  void ExportLsdb (std::filesystem::path dirName, std::string filename);

  /**
   * \brief Export neighbor information.
   * \param dirName directory name
   * \param filename file name
  */
  void ExportNeighbors (std::filesystem::path dirName, std::string filename);

  /**
   * \brief Export additional information such as area leader.
   * \param dirName directory name
   * \param filename file name
  */
  void ExportMetadata (std::filesystem::path dirName, std::string filename);

  /**
   * \brief Export injected prefix information.
   * \param dirName directory name
   * \param filename file name
  */
  void ExportPrefixes (std::filesystem::path dirName, std::string filename);

  /**
   * \brief Export both LSDB and neighbors in one-go.
   * \param dirName directory name
   * \param lsdbName lsdb file name
   * \param neighborName neighbor file name
  */
  void ImportOspf (std::filesystem::path dirName, std::string nodeName);
  /**
  * \brief Import LSDB.
  * \param dirName directory name
  * \param nodeName node name
 */
  void ImportLsdb (std::filesystem::path dirName, std::string filename);

  /**
  * \brief Import neighbor information.
  * \param dirName directory name
  * \param filename file name
 */
  void ImportNeighbors (std::filesystem::path dirName, std::string filename);

  /**
    * \brief Import additional information such as area leader.
    * \param dirName directory name
    * \param filename file name
  */
  void ImportMetadata (std::filesystem::path dirName, std::string filename);

  /**
    * \brief Import injected prefix informatino.
    * \param dirName directory name
    * \param filename file name
  */
  void ImportPrefixes (std::filesystem::path dirName, std::string filename);

  /**
   * \brief Fetch an LSA by key from the local LSDB.
   * \return <header, payload> or <default header, nullptr> if missing.
   */
  std::pair<LsaHeader, Ptr<Lsa>> FetchLsa (LsaHeader::LsaKey lsaKey);

  struct LsaThrottleStats
  {
    uint64_t recomputeTriggers = 0; //!< Number of calls into ThrottledRecompute*()
    uint64_t immediate = 0; //!< Recompute executed immediately (no throttling delay)
    uint64_t deferredScheduled = 0; //!< A deferred recompute event was scheduled
    uint64_t suppressed = 0; //!< A trigger was suppressed because a deferred recompute was already pending
    uint64_t cancelledPending = 0; //!< A pending deferred recompute was cancelled because we could run immediately
  };

  /**
   * \brief Return current LSA throttling statistics.
   *
   * Stats are only collected when the EnableLsaThrottleStats attribute is true.
   */
  LsaThrottleStats GetLsaThrottleStats () const;

  /**
   * \brief Reset LSA throttling statistics to zero.
   */
  void ResetLsaThrottleStats ();

  struct OspfDebugSnapshot
  {
    uint32_t nodeId{0};
    uint32_t routerId{0};

    uint32_t localLsaLinkCount{0};
    uint32_t routerLsaLinkCount{0};
    uint32_t routerLsaType1LinkCount{0};
    uint32_t routerLsaTypeOtherLinkCount{0};
    uint32_t routerLsaType1ResolvableLinkCount{0};
    uint32_t routerLsaType1UnresolvedLinkCount{0};
    uint32_t routerLsaSkippedByAreaCount{0};
    uint32_t interfaceCount{0};
    uint32_t activeInterfaceCount{0};
    uint32_t neighborCount{0};
    uint32_t fullNeighborCount{0};
    uint32_t nonFullNeighborCount{0};
    uint32_t routerLinksFromLiveNeighborsCount{0};
    uint32_t routerLinksFromSnapshotCount{0};

    // Hash fields always available for live metric probe
    uint64_t localMetricHash{0};
    uint64_t routerLsaType1MetricHash{0};
    uint64_t lsdbHash{0};
    uint64_t l1DistanceMetricHash{0};
    uint64_t routingHash{0};

#if NS3_OSPF_ENABLE_INTERNAL_PROBE
    uint32_t localMetricNeighborCount{0};
    uint32_t lsdbRouterCount{0};
    uint32_t exportedRouteCount{0};
    uint32_t l1SpfNodeCount{0};
    uint32_t l2SpfNodeCount{0};
    uint32_t routingEntryCount{0};
    uint32_t interfacesUsingSnapshotFallbackCount{0};
    uint32_t usedSnapshotRouterLinksCount{0};
    uint32_t usedLiveRouterLinksCount{0};

    uint64_t localLsaHash{0};
    uint64_t exportedRouteHash{0};
    uint64_t l1SpfHash{0};
    uint64_t l1DistanceHash{0};
    uint64_t l1NextHopOnlyHash{0};
    uint64_t l2SpfHash{0};
    uint64_t routerLsaType1LinkHash{0};
    uint64_t spfCandidateEdgeHash{0};
    uint64_t spfCandidateEdgeMetricHash{0};
    uint64_t neighborStateHash{0};
    uint64_t liveRouterLinksHash{0};
    uint64_t snapshotRouterLinksHash{0};

    uint32_t l1DistanceCount{0};
    uint32_t l1DistanceMetricSum{0};
    uint32_t l1DistanceMetricMin{0};
    uint32_t l1DistanceMetricMax{0};
    uint32_t spfCandidateEdgeMetricSum{0};
    uint32_t spfCandidateEdgeMetricMin{0};
    uint32_t spfCandidateEdgeMetricMax{0};

    uint64_t routingMetricSum{0};
    uint32_t routingMetricMin{0};
    uint32_t routingMetricMax{0};

    uint32_t updateRoutingCallCount{0};
    uint32_t updateL1SpfCallCount{0};
    uint32_t updateL2SpfCallCount{0};
    uint32_t lastL1SpfConsideredLinks{0};
    uint32_t lastL1SpfUsedLinks{0};
    uint32_t lastL1SpfSkippedNonType1{0};
    uint32_t lastL1SpfSkippedUnresolvedLinkId{0};
    uint32_t lastL1SpfSkippedAreaMismatch{0};
    uint32_t lastL1SpfSkippedOther{0};
#endif
  };

  /**
   * \brief Export a lightweight internal OSPF state snapshot for diagnostics.
   *
   * This method is read-only and does not recompute LSAs, SPF state, or routes.
   */
  OspfDebugSnapshot GetDebugSnapshot () const;

  /**
   * \brief Append detailed routing/SPF diagnostic state to a file.
   *
   * This method is read-only and intended for small-node probe dumps.
   */
  bool DumpRoutingDebug (const std::filesystem::path& path, const std::string& tag) const;

  /**
   * \brief Append Router-LSA link and L1-SPF candidate-edge diagnostics to a file.
   *
   * This method is read-only and intended for small-node probe dumps.
   */
  bool DumpRouterLsaLinkDebug (const std::string& path,
                               const std::string& tag,
                               uint32_t maxLsdbRouters = 20) const;
  bool DumpNeighborDebug (const std::string& path, const std::string& tag) const;

  /**
   * \brief Explicitly refresh control-plane state after dynamic metric changes.
   *
   * This recomputes local LSAs, reruns SPF, and refreshes the Ipv4StaticRouting
   * table used by ExportRoutes(). It does not touch any external data-plane flow
   * tables.
   */
  bool RefreshRoutesAfterMetricChange (bool allowNeighborSnapshotFallback = false);

  /**
   * \brief Force a synchronous control-plane route rebuild after metric changes.
   *
   * This cancels pending SPF update events, recomputes local LSAs, recomputes SPF
   * results, and rebuilds the routing table used by ExportRoutes(). It does not
   * touch external data-plane flow tables.
   */
  bool ForceRebuildRoutesAfterMetricChange (bool allowNeighborSnapshotFallback = false);

  
  /**
   * \brief Handle Lower Layer Down (LLDown) event - indication from lower protocols
   *        that the neighbor becomes unreachable due to link failure.
   * 
   * This function triggers neighbor state rollback from any active state to Down
   * when the underlying link/device becomes unreachable. This corresponds to the
   * LLDown event in RFC 2328 neighbor state machine.
   * 
   * \param device NetDevice that has become unreachable
   */
  void HandleLLDown (Ptr<NetDevice> device);

protected:
  virtual void DoDispose (void);

private:
  void ValidateLsaAgingConfig () const;
  void ResetStateForRestart ();
  void FlushOspfRoutes ();
  friend class OspfAppIo;
  friend class OspfNeighborFsm;
  friend class OspfLsaProcessor;
  friend class OspfStateSerializer;
  friend class OspfAppSockets;
  friend class OspfAppLogging;
  friend class OspfAppRng;
  friend class OspfAreaLeaderController;
  friend class OspfRoutingEngine;

  std::unique_ptr<OspfAppIo> m_io;
  std::unique_ptr<OspfNeighborFsm> m_neighborFsm;
  std::unique_ptr<OspfLsaProcessor> m_lsa;
  std::unique_ptr<OspfStateSerializer> m_state;
  std::unique_ptr<OspfAppSockets> m_socketsMgr;
  std::unique_ptr<OspfAppLogging> m_logging;
  std::unique_ptr<OspfAppRng> m_rng;
  std::unique_ptr<OspfAreaLeaderController> m_areaLeader;
  std::unique_ptr<OspfRoutingEngine> m_routingEngine;
  virtual void StartApplication (void);
  virtual void StopApplication (void);

  void InitializeLoggingIfEnabled ();
  void InitializeRandomVariables ();
  void InitializeSockets ();
  void CancelHelloTimeouts ();
  void CloseSockets ();

  // Optional: keep m_boundDevices/m_ospfInterfaces in sync with Ipv4 interfaces.
  void StartInterfaceSyncIfEnabled ();
  void StopInterfaceSync ();
  void InterfaceSyncTick ();
  bool SyncInterfacesFromIpv4 ();
  static bool SelectPrimaryInterfaceAddress (Ptr<Ipv4> ipv4, uint32_t ifIndex,
                                             Ipv4InterfaceAddress &out);
  void HandleInterfaceDown (uint32_t ifIndex);
  bool ShouldEmitNeighborDiag (Ipv4Address neighborRouterId) const;
  std::string NeighborStateToString (OspfNeighbor::NeighborState state) const;
  void EmitNeighborDiag (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor, const std::string &event,
                         const std::string &extra = "");
  void EmitNeighborDiagRaw (uint32_t ifIndex, Ipv4Address nbrRouterId, Ipv4Address nbrIp,
                            OspfNeighbor::NeighborState state, const std::string &event,
                            const std::string &extra = "");

  /**
   * \brief Helper to schedule hello transmission.
   * \param dt time to transmit
   */
  void ScheduleTransmitHello (Time dt);

  // Packet Helpers
  /**
   * \brief Send Hello message containing router IDs of where it has received Hello
   */
  void SendHello ();

  /**
   * \brief Send ACK.
   * \param ifIndex interface index
   * \param ackPacket Acknowledgement packet
   * \param remoteIp Destination IP address
   */
  void SendAck (uint32_t ifIndex, Ptr<Packet> ackPacket, Ipv4Address remoteIp);

  /**
   * \brief Send packet to neighbor via interface ifIndex.
   * \param ifIndex Interface index
   * \param packet Packet to sent
   * \param neighbor Neighbor to sent
   */
  void SendToNeighbor (uint32_t ifIndex, Ptr<Packet> packet, Ptr<OspfNeighbor> neighbor);

  /**
   * \brief Send packet to neighbor via interface ifIndex, retx enabled.
   * 
   * Only allow one timeout per neighbor
   * 
   * \param interval Retransmission interval
   * \param ifIndex Interface index
   * \param packet Packet to sent
   * \param neighbor Neighbor to sent
   */
  void SendToNeighborInterval (Time interval, uint32_t ifIndex, Ptr<Packet> packet,
                               Ptr<OspfNeighbor> neighbor);

  /**
   * \brief Send packet to neighbor via interface ifIndex, retx enabled.
   * 
   * Only allow one timeout per LSA key
   * 
   * \param interval Retransmission interval
   * \param ifIndex Interface index
   * \param packet Packet to sent
   * \param neighbor Neighbor to sent
   * \param lsaKey LSA unique identifier
   */
  void SendToNeighborKeyedInterval (Time interval, uint32_t ifIndex, Ptr<Packet> packet,
                                    Ptr<OspfNeighbor> neighbor, LsaHeader::LsaKey lsaKey);

  /**
   * \brief Flood LSUs to every interface except the incoming interface.
   * \param inputIfIndex Input interface ID
   * \param lsu LS Update packet
   */
  void FloodLsu (uint32_t inputIfIndex, Ptr<LsUpdate> lsu);

  // Packet Handler
  /**
   * \brief Handle a packet reception.
   *
   * This function is called by lower layers.
   *
   * \param socket the socket the packet was received to.
   */
  void HandleRead (Ptr<Socket> socket);
  /**
   * \brief Handle a Hello packet.
   * \param ifIndex Interface index
   * \param ipHeader IPv4 Header
   * \param ospfHeader OSPF Header
   * \param hello Hello payload
   */
  void HandleHello (uint32_t ifIndex, Ipv4Header ipHeader, OspfHeader ospfHeader,
                    Ptr<OspfHello> hello);
  /**
   * \brief Handle Database Description.
   * \param ifIndex Interface index
   * \param ipHeader IPv4 Header
   * \param ospfHeader OSPF Header
   * \param dbd Database Description Payload
   */
  void HandleDbd (uint32_t ifIndex, Ipv4Header ipHeader, OspfHeader ospfHeader, Ptr<OspfDbd> dbd);
  /**
   * \brief Handle Negotiate DBD during ExStart.
   * \param ifIndex Interface index
   * \param neighbor OSPF Neighbor
   * \param dbd Database Description Payload
   */
  void HandleNegotiateDbd (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor, Ptr<OspfDbd> dbd);
  /**
   * \brief Handle DBD from Master during Exchange.
   * \param ifIndex Interface index
   * \param neighbor OSPF Neighbor
   * \param dbd Database Description Payload
   */
  void HandleMasterDbd (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor, Ptr<OspfDbd> dbd);
  /**
   * \brief Handle DBD from Slave during Exchange.
   * \param ifIndex Interface index
   * \param neighbor OSPF Neighbor
   * \param dbd Database Description Payload
   */
  void HandleSlaveDbd (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor, Ptr<OspfDbd> dbd);
  /**
   * \brief Handle LS Request during Loading.
   * \param ifIndex Interface index
   * \param ipHeader IPv4 Header
   * \param ospfHeader OSPF Header
   * \param lsr LS Request Payload
   */
  void HandleLsr (uint32_t ifIndex, Ipv4Header ipHeader, OspfHeader ospfHeader, Ptr<LsRequest> lsr);
  /**
   * \brief Handle LS Update during Loading and Full.
   * \param ifIndex Interface index
   * \param ipHeader IPv4 Header
   * \param ospfHeader OSPF Header
   * \param lsu LS Update Payload
   */
  void HandleLsu (uint32_t ifIndex, Ipv4Header ipHeader, OspfHeader ospfHeader, Ptr<LsUpdate> lsu);

  /**
   * \brief Handle LSA.
   * \param ifIndex Interface index
   * \param ipHeader IPv4 Header
   * \param ospfHeader OSPF Header
   * \param lsu LS Update Payload
   */
  void HandleLsa (uint32_t ifIndex, Ipv4Header ipHeader, OspfHeader ospfHeader, LsaHeader lsaHeader,
                  Ptr<Lsa> lsa);
  /**
   * \brief Print LSA
   * \param seqNum Sequence Number
   * \param lsaKey LSA Key
   * \param time Time
   */
  void PrintLsaTiming (uint32_t seqNum, LsaHeader::LsaKey lsaKey, Time time);
  /**
   * \brief Process LSA.
   * \param ipHeader IPv4 Header
   * \param ospfHeader OSPF Header
   * \param lsa LS Advertisement
   */
  // TODO: seperate processor as objects
  void ProcessLsa (LsaHeader lsaHeader, Ptr<Lsa> lsa);
  void ProcessLsa (std::pair<LsaHeader, Ptr<Lsa>> lsa);
  /**
   * \brief Process Router-LSA during Full.
   * \param lsaHeader LSA Header
   * \param asExternalLsa AS External LSA Payload
   */
  void ProcessL1SummaryLsa (LsaHeader lsaHeader, Ptr<L1SummaryLsa> asExternalLsa);
  /**
   * \brief Process Router-LSA during Full.
   * \param lsaHeader LSA Header
   * \param routerLsa Router LSA Payload
   */
  void ProcessRouterLsa (LsaHeader lsaHeader, Ptr<RouterLsa> routerLsa);
  /**
   * \brief Process Area-LSA.
   * \param lsaHeader LSA Header
   * \param areaLsa Area LSA Payload
   */
  void ProcessAreaLsa (LsaHeader lsaHeader, Ptr<AreaLsa> areaLsa);
  /**
   * \brief Process Summary-LSA (Area).
   * \param lsaHeader LSA Header
   * \param summaryLsa Area Summary LSA Payload
   */
  void ProcessL2SummaryLsa (LsaHeader lsaHeader, Ptr<L2SummaryLsa> summaryLsa);
  /**
   * \brief Process LS Acknowledge as a response for LS Update during Full.
   * \param ipHeader IPv4 Header
   * \param ospfHeader OSPF Header
   * \param lsAck LS Acknowledge Payload
   */
  void HandleLsAck (uint32_t ifIndex, Ipv4Header ipHeader, OspfHeader ospfHeader, Ptr<LsAck> lsAck);

  // Link State Advertisement
  /**
   * \brief Generate local Router-LSA based on adjacencies (Full)
   * \return Router-LSA for this router
   */
  Ptr<L1SummaryLsa> GetL1SummaryLsa ();
  /**
   * \brief Generate local Router-LSA based on adjacencies (Full)
   * \return Router-LSA for this router
   */
  Ptr<RouterLsa> GetRouterLsa ();
  Ptr<RouterLsa> GetRouterLsa (bool allowLastFullNeighborSnapshot,
                               uint32_t* usedLiveRouterLinksCount = nullptr,
                               uint32_t* usedSnapshotRouterLinksCount = nullptr,
                               uint32_t* interfacesUsingSnapshotCount = nullptr,
                               uint64_t* liveRouterLinksHash = nullptr,
                               uint64_t* snapshotRouterLinksHash = nullptr);
  /**
   * \brief Generate local Area-LSA based on L2 adjacencies (Full)
   * \return Router-LSA for this router
   */
  Ptr<AreaLsa> GetAreaLsa ();
  /**
   * \brief Generate Summary Area-LSA for its area
   * \return Summary-LSA containing all prefixes in the areas
   */
  Ptr<L2SummaryLsa> GetL2SummaryLsa ();
  /**
   * \brief Generate local Router-LSA based on adjacencies (Full), filtered by areaId
   * \param areaId Area ID to filter
   * \return Router-LSA for this router
   */
  Ptr<RouterLsa> GetRouterLsa (uint32_t areaId);
  /**
   * \brief Recompute local Router-LSA, increment its Sequence Number, and inject to Router LSDB
   */
  void RecomputeRouterLsa ();
  void RecomputeRouterLsaWithNeighborSnapshotFallback (bool allowLastFullNeighborSnapshot);
  /**
   * \brief Throttled version of RecomputeRouterLsa that respects MinLsInterval
   */
  void ThrottledRecomputeRouterLsa ();
  /**
   * \brief Recompute L1 Summary-LSA, increment its Sequence Number, and inject to L1 Summary LSDB
   */
  void RecomputeL1SummaryLsa ();
  /**
   * \brief Throttled version of RecomputeL1SummaryLsa that respects MinLsInterval
   */
  void ThrottledRecomputeL1SummaryLsa ();
  /**
   * \brief Recompute local Area-LSA, increment its Sequence Number, and inject to Area LSDB
   */
  bool RecomputeAreaLsa ();
  /**
   * \brief Throttled version of RecomputeAreaLsa that respects MinLsInterval
   */
  void ThrottledRecomputeAreaLsa ();
  /**
   * \brief Recompute Area Summary-LSA, increment its Sequence Number, and inject to L2 Summary LSDB
   */
  bool RecomputeL2SummaryLsa ();
  /**
   * \brief Throttled version of RecomputeL2SummaryLsa that respects MinLsInterval
   */
  void ThrottledRecomputeL2SummaryLsa ();
  void LsaAgingTick ();
  void LsaRefreshTick ();
  void RefreshSelfOriginatedL2SummaryLsa ();
  uint16_t GetLsaMaxAgeSeconds () const;
  uint16_t GetLsaRefreshIntervalSeconds () const;
  uint16_t GetLsaMaxAgeDiffSeconds () const;
  uint16_t GetInfTransDelaySeconds () const;

  /**
   * \brief Check if LSA should be throttled and get delay
   * \param lsaKey the LSA key
   * \return Time::Zero() if should proceed immediately, otherwise delay until next allowed origination
   */
  Time GetLsaThrottleDelay (const LsaHeader::LsaKey &lsaKey);

  /**
   * \brief Clean up completed throttle events for an LSA key
   * \param lsaKey the LSA key to clean
   */
  void CleanupThrottleEvent (const LsaHeader::LsaKey &lsaKey);

  /**
   * \brief Wrapper for RecomputeAreaLsa (void return type for Simulator::Schedule)
   */
  void RecomputeAreaLsaWrapper ();

  /**
   * \brief Wrapper for RecomputeL2SummaryLsa (void return type for Simulator::Schedule)
   */
  void RecomputeL2SummaryLsaWrapper ();
  /**
   * \brief Update routing table based on shortest paths and prefixes
   */
  void UpdateRouting ();

  /**
   * \brief Schedule to update shortest paths and prefixes for L1
   */
  void ScheduleUpdateL1ShortestPath ();

  /**
   * \brief Update shortest paths and prefixes for L1
   */
  void UpdateL1ShortestPath ();

  /**
   * \brief Schedule to update shortest paths and prefixes for L2
   */
  void ScheduleUpdateL2ShortestPath ();

  /**
   * \brief Update shortest paths and prefixes for L2
   */
  void UpdateL2ShortestPath ();

  // Hello Protocol
  /**
   * \brief A timeout event for Hello, triggered after not receiving Hello for RouterDeadInterval
   * \param ifIndex Interface index
   * \param neighbor Ospf neighbor
   */
  void HelloTimeout (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor);
  /**
   * \brief Refresh the Hello timeout, triggered after receiving Hello.
   * \param ifIndex Interface index
   * \param neighbor OSPF neighbor
   */
  void RefreshHelloTimeout (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor);

  // Down
  /**
   * \brief Move the neighbor state to Down.
   * 
   * Move the neighbor state to Down, flooding LSAs to update
   * its neighbors
   * 
   * \param ifIndex Interface index
   * \param neighbor OSPF neighbor
   */
  void FallbackToDown (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor);

  // Init
  /**
   * \brief Move the neighbor state to Init.
   * 
   * Move the neighbor state to Init, flooding LSAs to update
   * its neighbors TODO: Defer the Router-LSA update and flooding
   * until it stops receiving two-way Hello within dead interval.
   * 
   * \param ifIndex Interface index
   * \param neighbor OSPF neighbor
   */
  void FallbackToInit (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor);

  // ExStart
  /**
   * \brief Negotiate for Master/Slave, sending DBDs with no LSA header.
   * \param ifIndex Interface index
   * \param neighbor OSPF neighbor
   * \param bitMS true if it wants to be Master
   */
  void NegotiateDbd (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor, bool bitMS);

  // Exchange
  /**
   * \brief Master sends its DBD to Slave, retx enabled.
   * 
   * Only one outstanding DBD is allowed. The next DBD is sent
   * upon receiving DBD from slave as implicit acknowledgement.
   * 
   * \param ifIndex Interface index
   * \param neighbor OSPF neighbor
   */
  void PollMasterDbd (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor);

  // Loading
  /**
   * \brief Move the neighbor state to Loading.
   * 
   * Move the neighbor state to Loading, sending LS Request
   * for any outdated or missing LSAs.
   * 
   * \param ifIndex Interface index
   * \param neighbor OSPF neighbor
   */
  void AdvanceToLoading (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor);
  /**
   * \brief Compare and start sending LS Requests.
   * 
   * Compare the LSDB with its neighbor, and send the first LS Request.
   * 
   * \param ifIndex Interface index
   * \param neighbor OSPF neighbor
   */
  void CompareAndSendLsr (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor);
  /**
   * \brief Send the next LSR or advance to Full if the queue is empty.
   * \param ifIndex Interface index
   * \param neighbor OSPF neighbor
   */
  void SendNextLsr (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor);

  // Full
  /**
   * \brief LSDBs are synchronized, advancing to Full.
   * \param ifIndex Interface index
   * \param neighbor OSPF neighbor
   */
  void AdvanceToFull (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor);

  std::vector<Ptr<Socket>> m_sockets; //!< Unicast socket
  std::vector<Ptr<Socket>> m_helloSockets; //!< Hello multicast socket
  std::vector<Ptr<Socket>> m_lsaSockets; //!< LSA multicast socket
  Address m_local; //!< local multicast address

  bool m_doInitialize = true;

  bool m_enabled = true;
  bool m_protocolRunning = false;
  bool m_resetStateOnDisable = false;

  // Area
  /**
   * \brief Begin as an area leader
   */
  void AreaLeaderBegin ();

  /**
   * \brief End a role as an area leader
   */
  void AreaLeaderEnd ();

  // For OSPF
  // Attributes
  Ipv4Address m_routerId;
  Ipv4Mask m_areaMask; // Area masks
  NetDeviceContainer m_boundDevices;
  std::vector<bool> m_participatingInterfaces;
  uint32_t m_areaId; // Only used for default value and for alt area and
  std::unordered_map<uint32_t, uint32_t> m_interfaceAreaOverrides; //!< Explicit per-interface area
  std::string m_logDir; //!< Log directory
  bool m_enableLsaTimingLog; //!< Enable LSA timing logs
  std::ofstream m_lsaTimingLog; //!< LSA timing log file
  bool m_enablePacketLog; //!< Enable OSPF packet logging
  bool m_includeHelloInPacketLog; //!< Include Hello packets in packet log
  std::ofstream m_packetLog; //!< OSPF packet log file
  bool m_enableNeighborDiag = false; //!< Temporary per-neighbor diagnostics
  int32_t m_diagNodeId = -1; //!< Optional local node-id filter (-1 disables)
  Ipv4Address m_diagNbrRouterId = Ipv4Address ("0.0.0.0"); //!< Optional neighbor RID filter
  std::map<std::tuple<uint32_t, uint32_t, uint32_t, uint8_t, uint8_t, uint8_t>, uint32_t>
      m_diagDbdTxCounts; //!< Counter for identifying DBD retransmissions

  // Randomization
  // For a small time jitter (used for hello/timeout/retx scheduling jitter)
  Ptr<UniformRandomVariable> m_jitterRv = CreateObject<UniformRandomVariable> ();
  // For DD Sequence Number
  Ptr<UniformRandomVariable> m_randomVariableSeq = CreateObject<UniformRandomVariable> ();

  // Hello
  Time m_helloInterval; //!< Hello Interval
  Time m_initialHelloDelay; //!< Delay before the first hello
  Ipv4Address m_helloAddress; //!< Address of multicast hello message
  std::vector<Time> m_lastHelloReceived; //!< Times of last hello received
  std::vector<std::map<uint32_t, EventId>>
      m_helloTimeouts; //!< Timeout Events of not receiving Hello, per interface, per neighbor
  Time m_routerDeadInterval; //!< Router Dead Interval for Hello to become Down
  EventId m_helloEvent; //!< Event to send the next hello packet

  // Interface auto-tracking (opt-in)
  bool m_autoSyncInterfaces = false;
  Time m_interfaceSyncInterval = MilliSeconds (200);
  EventId m_interfaceSyncEvent;

  // Interface
  std::vector<Ptr<OspfInterface>> m_ospfInterfaces; // !< Router interfaces

  // Routing
  Ptr<Ipv4StaticRouting> m_routing; // !< Routing table
  std::unordered_map<uint32_t, NextHop> m_l1NextHop; //!< Next Hopto routers
  std::unordered_map<uint32_t, std::vector<uint32_t>> m_l1Addresses; //!< Addresses for L1 routers
  Time m_shortestPathUpdateDelay; // !< Shortest path before shortest path calculation
  std::vector<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint32_t>> m_externalRoutes;
  uint32_t m_debugUpdateRoutingCallCount{0};
  uint32_t m_debugUpdateL1SpfCallCount{0};
  uint32_t m_debugUpdateL2SpfCallCount{0};
  uint32_t m_debugLastL1SpfConsideredLinks{0};
  uint32_t m_debugLastL1SpfUsedLinks{0};
  uint32_t m_debugLastL1SpfSkippedNonType1{0};
  uint32_t m_debugLastL1SpfSkippedUnresolvedLinkId{0};
  uint32_t m_debugLastL1SpfSkippedAreaMismatch{0};
  uint32_t m_debugLastL1SpfSkippedOther{0};
  uint32_t m_debugLastUsedSnapshotRouterLinksCount{0};
  uint32_t m_debugLastUsedLiveRouterLinksCount{0};
  uint32_t m_debugLastInterfacesUsingSnapshotFallbackCount{0};
  uint32_t m_debugLastRouterLinksFromLiveNeighborsCount{0};
  uint32_t m_debugLastRouterLinksFromSnapshotCount{0};
  uint64_t m_debugLastLiveRouterLinksHash{0};
  uint64_t m_debugLastSnapshotRouterLinksHash{0};
  std::map<uint32_t, uint32_t> m_debugLastL1Distance;
  std::map<uint32_t, uint32_t> m_debugLastL1Parent;
  std::map<uint32_t, uint32_t> m_debugLastL1NextHop;
  std::vector<std::tuple<uint32_t, uint32_t, uint32_t>> m_debugLastSpfCandidateEdges;

  // Area
  std::unordered_map<uint32_t, std::pair<uint32_t, uint32_t>>
      m_l2NextHop; //!< <first-hop area, residual area-path distance> to destination areas
  bool m_isAreaLeader;

  // LSA
  bool m_enableAreaProxy; // True if Proxied L2 LSAs are generated
  Time m_rxmtInterval; // retransmission timer
  EventId m_areaLeaderBeginTimer; // area leadership begin timer
  Ipv4Address m_lsaAddress; //!< multicast address for LSA
  std::map<LsaHeader::LsaKey, uint16_t> m_seqNumbers; // sequence number of stored LSA
  uint16_t m_lsaMaxAgeSeconds = 3600;
  uint16_t m_lsaRefreshIntervalSeconds = 1800;
  uint16_t m_lsaMaxAgeDiffSeconds = 900;
  uint16_t m_infTransDelaySeconds = 1;
  EventId m_lsaAgingEvent;
  EventId m_lsaRefreshEvent;

  // LSA Throttling (RFC 2328 MinLSInterval)
  Time m_minLsInterval; //!< Minimum interval between originating the same LSA
  std::map<LsaHeader::LsaKey, Time> m_lastLsaOriginationTime; //!< Last origination time per LSA key
  std::map<LsaHeader::LsaKey, EventId> m_pendingLsaRegeneration; //!< Pending regeneration events

  bool m_enableLsaThrottleStats = false;
  uint64_t m_lsaThrottleRecomputeTriggers = 0;
  uint64_t m_lsaThrottleImmediate = 0;
  uint64_t m_lsaThrottleDeferredScheduled = 0;
  uint64_t m_lsaThrottleSuppressed = 0;
  uint64_t m_lsaThrottleCancelledPending = 0;

  // L1 LSDB
  std::map<uint32_t, std::pair<LsaHeader, Ptr<RouterLsa>>>
      m_routerLsdb; // LSDB for each remote router ID
  std::map<uint32_t, std::pair<LsaHeader, Ptr<L1SummaryLsa>>>
      m_l1SummaryLsdb; // LSDB for each remote router ID
  std::unordered_map<uint32_t, uint32_t>
      m_l1SummaryIngressArea; //!< Last ingress area for each L1 summary advertiser
  std::unordered_map<uint32_t, std::pair<uint32_t, NextHop>>
      m_nextHopToShortestBorderRouter; // next hop
  std::vector<uint32_t> m_advertisingPrefixes;
  EventId m_updateL1ShortestPathTimeout; // timeout to update the L1 shortest path

  // L2 LSDB
  std::map<uint32_t, std::pair<LsaHeader, Ptr<AreaLsa>>> m_areaLsdb; // LSDB for each remote area ID
  std::map<uint32_t, std::pair<LsaHeader, Ptr<L2SummaryLsa>>>
      m_l2SummaryLsdb; // LSDB for summary prefixes
  std::unordered_map<uint32_t, uint32_t>
      m_l2SummaryIngressArea; //!< Last ingress area for each L2 summary advertiser (ABR router-id)
  EventId m_updateL2ShortestPathTimeout; // timeout to update the L2 shortest path

  /// Callbacks for tracing the packet Tx events
  TracedCallback<Ptr<const Packet>> m_txTrace;

  /// Callbacks for tracing the packet Rx events
  TracedCallback<Ptr<const Packet>> m_rxTrace;

  /// Callbacks for tracing the packet Tx events, includes source and destination addresses
  TracedCallback<Ptr<const Packet>, const Address &, const Address &> m_txTraceWithAddresses;

  /// Callbacks for tracing the packet Rx events, includes source and destination addresses
  TracedCallback<Ptr<const Packet>, const Address &, const Address &> m_rxTraceWithAddresses;
};

} // namespace ns3

#endif /* OSPF_APP_H */
