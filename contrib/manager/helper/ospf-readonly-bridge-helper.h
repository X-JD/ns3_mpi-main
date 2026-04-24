#ifndef OSPF_READONLY_BRIDGE_HELPER_H
#define OSPF_READONLY_BRIDGE_HELPER_H

#include "ns3/business-manager-helper.h"
#include "ns3/ipv4-address.h"
#include "ns3/node-container.h"
#include "ns3/ospf-probe-helper.h"

#include <cstdint>
#include <filesystem>
#include <ostream>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace ns3
{

class OspfReadonlyBridgeHelper
{
public:
    struct DirectAreaExitEntry
    {
        uint32_t towardsArea{0};
        uint32_t neighborSatId{0};
        Ipv4Address nextHopIp;
        uint32_t interfaceIndex{0};
        int outPort{-1};
        uint32_t metric{1};
    };

    struct BridgeNextHopEntry
    {
        uint32_t currentSatId{0};
        Ipv4Address currentRouterId;
        uint32_t targetSatId{0};
        Ipv4Address targetRouterId;
        Ipv4Address nextHopIp;
        uint32_t nextHopNeighborSatId{0};
        uint32_t interfaceIndex{0};
        int outPort{-1};
        uint32_t metric{0};
        bool areaGraphDerived{false};
        uint32_t targetArea{0};
        uint32_t selectedTowardsArea{0};
        uint32_t selectedExitSatId{0};
    };

    struct BridgeTable
    {
        std::unordered_map<uint32_t, Ipv4Address> satIdToRouterId;
        std::unordered_map<uint32_t, uint32_t> routerIdRawToSatId;
        std::unordered_map<uint32_t, uint32_t> satIdToArea;
        std::unordered_map<uint32_t, bool> satIdIsAbr;
        std::unordered_map<uint32_t, std::set<uint32_t>> areaAdjacency;
        std::unordered_map<uint32_t, std::unordered_map<uint32_t, uint32_t>> areaDistances;
        std::unordered_map<uint32_t, std::unordered_map<uint32_t, std::vector<uint32_t>>>
            exitSatsByAreaAndTowardsArea;
        std::unordered_map<uint32_t, std::unordered_map<uint32_t, DirectAreaExitEntry>>
            directAreaExitBySatAndTowardsArea;
        std::unordered_map<uint32_t, std::unordered_map<uint32_t, BridgeNextHopEntry>> byCurrentSatAndTargetRouter;
        uint32_t exportedNextHops{0};
        uint32_t installedEntries{0};
        uint32_t exactRouterNextHops{0};
        uint32_t areaResolvedFirstHops{0};
        uint32_t areaGraphResolvedFirstHops{0};
        uint32_t routeResolvedFirstHops{0};
        uint32_t unresolvedNextHopIp{0};
        uint32_t missingNeighborPort{0};
    };

    struct PathRecoveryResult
    {
        bool success{false};
        std::vector<int> satellitePath;
        std::string failureReason;
        std::string failureDetail;
    };

    struct RoutingMetadata
    {
        std::vector<BusinessExt> businesses;
        std::unordered_map<int, std::vector<int>> staticPaths;
        uint32_t parsedLines{0};
        uint32_t skippedLines{0};
    };

    struct CandidateBusinessPath
    {
        int businessId{-1};
        int sourceNodeId{-1};
        int destinationNodeId{-1};
        int ingressSatId{-1};
        int egressSatId{-1};
        bool success{false};
        std::string failureReason;
        std::string failureDetail;
        std::vector<int> satellitePath;
        std::vector<int> candidatePath;
        std::vector<int> staticPath;
    };

    struct CandidateSummary
    {
        uint32_t totalBusinesses{0};
        uint32_t candidatePathCount{0};
        uint32_t missingIngressMapping{0};
        uint32_t missingEgressMapping{0};
        uint32_t pathRecoveryFailed{0};
        uint32_t missingTargetNextHop{0};
        uint32_t loopDetected{0};
        uint32_t loopTwoNode{0};
        uint32_t loopRevisit{0};
        uint32_t noAreaProgress{0};
        uint32_t targetAreaUnknown{0};
        uint32_t noAreaPath{0};
        uint32_t noAbrTowardsTargetArea{0};
        uint32_t areaDistanceKnownButNoCandidateArea{0};
        uint32_t towardAreaHasNoKnownAbr{0};
        uint32_t sourceAreaHasNoReachableAbr{0};
        uint32_t reachableAbrCandidateUnselected{0};
        uint32_t sameAreaTargetNoFirstHop{0};
        uint32_t missingCurrentSatEntries{0};
        uint32_t otherPathRecoveryFailures{0};
        uint32_t invalidEndpoint{0};
        uint32_t staticComparable{0};
        uint32_t staticIngressMatch{0};
        uint32_t staticEgressMatch{0};
        uint32_t staticBothEndpointMatch{0};
        uint32_t hopCountWithinTwo{0};
        uint64_t totalStaticSatHops{0};
        uint64_t totalCandidateSatHops{0};
        std::vector<CandidateBusinessPath> samples;
    };

    static RoutingMetadata LoadRoutingMetadataFromFile(const std::string& routingFilePath,
                                                       uint32_t satelliteCount,
                                                       uint32_t userCount,
                                                       uint32_t gatewayCount,
                                                       uint32_t totalNodeCount);

    static BridgeTable BuildBridgeTable(
        const NodeContainer& satellites,
        const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe,
        const std::vector<std::unordered_map<uint32_t, uint32_t>>& neighborPortMaps);

    static PathRecoveryResult RecoverSatellitePath(const BridgeTable& bridgeTable,
                                                   uint32_t sourceSatId,
                                                   uint32_t targetSatId,
                                                   uint32_t maxHops);

    static CandidateSummary BuildCandidateBusinessPaths(
        const std::vector<BusinessExt>& businesses,
        const std::unordered_map<int, std::vector<int>>& staticPaths,
        const BridgeTable& bridgeTable,
        const std::unordered_map<int, int>& userToSatelliteMap,
        const std::unordered_map<int, int>& gatewayToSatelliteMap,
        uint32_t satelliteCount,
        uint32_t userCount,
        uint32_t gatewayCount,
        std::unordered_map<int, std::vector<int>>* explicitBusinessPaths = nullptr,
        uint32_t maxSamples = 12);

    static void WriteBridgeTableSummary(const BridgeTable& bridgeTable,
                                        std::ostream& os,
                                        uint32_t maxSamples = 12);

    static void WriteCandidateSummary(const CandidateSummary& summary,
                                      std::ostream& os,
                                      uint32_t maxSamples = 12);

    static void WriteCandidatePathsFile(const CandidateSummary& summary,
                                        const std::filesystem::path& outputFile,
                                        uint32_t maxSamples = 50);
};

} // namespace ns3

#endif // OSPF_READONLY_BRIDGE_HELPER_H
