#include "ospf-readonly-bridge-helper.h"

#include "ns3/ipv4.h"
#include "ns3/node.h"
#include "ns3/ospf-app.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <queue>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_set>

namespace ns3
{
namespace
{

std::string
Trim(const std::string& input)
{
    const size_t start = input.find_first_not_of(" \t\r\n");
    if (start == std::string::npos)
    {
        return "";
    }
    const size_t end = input.find_last_not_of(" \t\r\n");
    return input.substr(start, end - start + 1);
}

std::vector<std::string>
Split(const std::string& input, char delimiter)
{
    std::vector<std::string> parts;
    std::stringstream ss(input);
    std::string part;
    while (std::getline(ss, part, delimiter))
    {
        parts.push_back(Trim(part));
    }
    return parts;
}

bool
ParseRoutingNodeToken(const std::string& token,
                      uint32_t satelliteCount,
                      uint32_t userCount,
                      uint32_t gatewayCount,
                      int& nodeId)
{
    const std::string trimmed = Trim(token);
    if (trimmed.size() < 3)
    {
        return false;
    }

    if (trimmed.rfind("YG", 0) == 0)
    {
        int satNumber = 0;
        try
        {
            satNumber = std::stoi(trimmed.substr(2));
        }
        catch (const std::exception&)
        {
            return false;
        }
        if (satNumber <= 0 || satNumber > static_cast<int>(satelliteCount))
        {
            return false;
        }
        nodeId = satNumber - 1;
        return true;
    }

    if (trimmed.rfind("GW", 0) == 0)
    {
        int gwNumber = 0;
        try
        {
            gwNumber = std::stoi(trimmed.substr(2));
        }
        catch (const std::exception&)
        {
            return false;
        }
        if (gwNumber <= 0 || gwNumber > static_cast<int>(gatewayCount))
        {
            return false;
        }
        nodeId = static_cast<int>(satelliteCount + userCount + gwNumber - 1);
        return true;
    }

    return false;
}

Ptr<OspfApp>
FindOspfApp(Ptr<Node> node)
{
    if (node == nullptr)
    {
        return nullptr;
    }
    for (uint32_t i = 0; i < node->GetNApplications(); ++i)
    {
        Ptr<OspfApp> app = DynamicCast<OspfApp>(node->GetApplication(i));
        if (app != nullptr)
        {
            return app;
        }
    }
    return nullptr;
}

bool
FindNeighborByNextHopIp(const std::vector<std::pair<Ipv4Address, uint32_t>>& entries,
                        Ipv4Address nextHopIp,
                        uint32_t& neighborSatId)
{
    for (const auto& [ip, satId] : entries)
    {
        if (ip == nextHopIp)
        {
            neighborSatId = satId;
            return true;
        }
    }
    return false;
}

bool
FindNextHopIpByNeighborSat(const std::vector<std::pair<Ipv4Address, uint32_t>>& entries,
                           uint32_t neighborSatId,
                           Ipv4Address& nextHopIp)
{
    for (const auto& [ip, satId] : entries)
    {
        if (satId == neighborSatId)
        {
            nextHopIp = ip;
            return true;
        }
    }
    return false;
}

std::string
PathToString(const std::vector<int>& path)
{
    std::ostringstream os;
    for (size_t i = 0; i < path.size(); ++i)
    {
        if (i > 0)
        {
            os << "->";
        }
        os << path[i];
    }
    return os.str();
}

std::vector<int>
ExtractSatelliteSegment(const std::vector<int>& path, uint32_t satelliteCount)
{
    std::vector<int> segment;
    for (int nodeId : path)
    {
        if (nodeId >= 0 && nodeId < static_cast<int>(satelliteCount))
        {
            segment.push_back(nodeId);
        }
    }
    return segment;
}

bool
ResolveEndpointSatellite(int endpointNodeId,
                         const std::unordered_map<int, int>& userToSatelliteMap,
                         const std::unordered_map<int, int>& gatewayToSatelliteMap,
                         uint32_t satelliteCount,
                         uint32_t userCount,
                         uint32_t gatewayCount,
                         int& satId,
                         std::string& failureReason,
                         bool isIngress)
{
    const int userStart = static_cast<int>(satelliteCount);
    const int gatewayStart = static_cast<int>(satelliteCount + userCount);
    const int nodeLimit = static_cast<int>(satelliteCount + userCount + gatewayCount);

    if (endpointNodeId < 0 || endpointNodeId >= nodeLimit)
    {
        failureReason = "invalid_endpoint";
        return false;
    }
    if (endpointNodeId < static_cast<int>(satelliteCount))
    {
        satId = endpointNodeId;
        return true;
    }
    if (endpointNodeId < gatewayStart)
    {
        auto it = userToSatelliteMap.find(endpointNodeId);
        if (it == userToSatelliteMap.end())
        {
            failureReason = isIngress ? "missing_ingress_user_mapping" : "missing_egress_user_mapping";
            return false;
        }
        satId = it->second;
        return true;
    }

    auto it = gatewayToSatelliteMap.find(endpointNodeId);
    if (it == gatewayToSatelliteMap.end())
    {
        failureReason = isIngress ? "missing_ingress_gateway_mapping" : "missing_egress_gateway_mapping";
        return false;
    }
    satId = it->second;
    return true;
}

void
CountEndpointMappingFailure(const std::string& reason,
                            bool ingress,
                            OspfReadonlyBridgeHelper::CandidateSummary& summary)
{
    if (reason == "invalid_endpoint")
    {
        ++summary.invalidEndpoint;
        return;
    }
    if (ingress)
    {
        ++summary.missingIngressMapping;
    }
    else
    {
        ++summary.missingEgressMapping;
    }
}

std::unordered_map<uint32_t, uint32_t>
ComputeAreaDistancesFrom(const std::unordered_map<uint32_t, std::set<uint32_t>>& areaAdjacency,
                         uint32_t sourceArea)
{
    std::unordered_map<uint32_t, uint32_t> distance;
    std::queue<uint32_t> queue;
    distance[sourceArea] = 0;
    queue.push(sourceArea);
    while (!queue.empty())
    {
        const uint32_t area = queue.front();
        queue.pop();
        auto adjIt = areaAdjacency.find(area);
        if (adjIt == areaAdjacency.end())
        {
            continue;
        }
        for (uint32_t nextArea : adjIt->second)
        {
            if (distance.find(nextArea) != distance.end())
            {
                continue;
            }
            distance[nextArea] = distance[area] + 1;
            queue.push(nextArea);
        }
    }
    return distance;
}

bool
GetAreaDistance(const OspfReadonlyBridgeHelper::BridgeTable& bridgeTable,
                uint32_t fromArea,
                uint32_t targetArea,
                uint32_t& distance)
{
    auto fromIt = bridgeTable.areaDistances.find(fromArea);
    if (fromIt == bridgeTable.areaDistances.end())
    {
        return false;
    }
    auto targetIt = fromIt->second.find(targetArea);
    if (targetIt == fromIt->second.end())
    {
        return false;
    }
    distance = targetIt->second;
    return true;
}

std::string
JoinUintVector(const std::vector<uint32_t>& values)
{
    std::ostringstream os;
    for (size_t i = 0; i < values.size(); ++i)
    {
        if (i > 0)
        {
            os << ",";
        }
        os << values[i];
    }
    return os.str();
}

std::vector<uint32_t>
GetTowardTargetAreas(const OspfReadonlyBridgeHelper::BridgeTable& bridgeTable,
                     uint32_t sourceArea,
                     uint32_t targetArea)
{
    std::vector<uint32_t> towardAreas;
    uint32_t sourceDistance = 0;
    if (!GetAreaDistance(bridgeTable, sourceArea, targetArea, sourceDistance))
    {
        return towardAreas;
    }

    auto adjacencyIt = bridgeTable.areaAdjacency.find(sourceArea);
    if (adjacencyIt == bridgeTable.areaAdjacency.end())
    {
        return towardAreas;
    }

    for (uint32_t nextArea : adjacencyIt->second)
    {
        uint32_t nextDistance = 0;
        if (!GetAreaDistance(bridgeTable, nextArea, targetArea, nextDistance))
        {
            continue;
        }
        if (nextDistance < sourceDistance)
        {
            towardAreas.push_back(nextArea);
        }
    }

    std::sort(towardAreas.begin(), towardAreas.end());
    towardAreas.erase(std::unique(towardAreas.begin(), towardAreas.end()), towardAreas.end());
    return towardAreas;
}

struct TowardAbrResolution
{
    bool resolved{false};
    OspfReadonlyBridgeHelper::BridgeNextHopEntry entry;
    std::string failureReason;
    std::string failureDetail;
};

TowardAbrResolution
ResolveTowardTargetAbr(const OspfReadonlyBridgeHelper::BridgeTable& bridgeTable,
                       uint32_t currentSatId,
                       uint32_t targetSatId,
                       Ipv4Address targetRouterId)
{
    TowardAbrResolution resolution;
    auto currentAreaIt = bridgeTable.satIdToArea.find(currentSatId);
    auto targetAreaIt = bridgeTable.satIdToArea.find(targetSatId);
    if (targetAreaIt == bridgeTable.satIdToArea.end())
    {
        resolution.failureReason = "target_area_unknown";
        return resolution;
    }
    if (currentAreaIt == bridgeTable.satIdToArea.end())
    {
        resolution.failureReason = "current_area_unknown";
        return resolution;
    }
    if (currentAreaIt->second == targetAreaIt->second)
    {
        resolution.failureReason = "same_area_target_no_first_hop";
        return resolution;
    }

    uint32_t sourceDistance = 0;
    if (!GetAreaDistance(bridgeTable, currentAreaIt->second, targetAreaIt->second, sourceDistance))
    {
        resolution.failureReason = "no_area_path";
        return resolution;
    }

    const std::vector<uint32_t> towardAreas =
        GetTowardTargetAreas(bridgeTable, currentAreaIt->second, targetAreaIt->second);
    if (towardAreas.empty())
    {
        resolution.failureReason = "area_distance_known_but_no_candidate_area";
        resolution.failureDetail = "sourceArea=" + std::to_string(currentAreaIt->second) +
                                   " targetArea=" + std::to_string(targetAreaIt->second) +
                                   " sourceAreaDistance=" + std::to_string(sourceDistance);
        return resolution;
    }

    std::vector<uint32_t> towardAreasWithAbr;
    std::vector<uint32_t> abrCandidates;
    std::vector<uint32_t> reachableAbrCandidates;
    auto currentEntriesIt = bridgeTable.byCurrentSatAndTargetRouter.find(currentSatId);

    bool resolved = false;
    OspfReadonlyBridgeHelper::BridgeNextHopEntry bestEntry;
    auto bestScore = std::make_tuple(std::numeric_limits<uint32_t>::max(),
                                     std::numeric_limits<uint32_t>::max(),
                                     std::numeric_limits<uint32_t>::max(),
                                     std::numeric_limits<uint32_t>::max());

    auto exitsByAreaIt = bridgeTable.exitSatsByAreaAndTowardsArea.find(currentAreaIt->second);
    for (uint32_t towardArea : towardAreas)
    {
        if (exitsByAreaIt == bridgeTable.exitSatsByAreaAndTowardsArea.end())
        {
            continue;
        }
        auto exitSatIt = exitsByAreaIt->second.find(towardArea);
        if (exitSatIt == exitsByAreaIt->second.end() || exitSatIt->second.empty())
        {
            continue;
        }

        towardAreasWithAbr.push_back(towardArea);
        std::vector<uint32_t> exitSats = exitSatIt->second;
        std::sort(exitSats.begin(), exitSats.end());
        exitSats.erase(std::unique(exitSats.begin(), exitSats.end()), exitSats.end());

        uint32_t towardDistance = std::numeric_limits<uint32_t>::max();
        (void)GetAreaDistance(bridgeTable, towardArea, targetAreaIt->second, towardDistance);

        for (uint32_t exitSatId : exitSats)
        {
            abrCandidates.push_back(exitSatId);

            OspfReadonlyBridgeHelper::BridgeNextHopEntry candidate;
            bool candidateReachable = false;
            if (exitSatId == currentSatId)
            {
                auto directSatIt =
                    bridgeTable.directAreaExitBySatAndTowardsArea.find(currentSatId);
                if (directSatIt != bridgeTable.directAreaExitBySatAndTowardsArea.end())
                {
                    auto directIt = directSatIt->second.find(towardArea);
                    if (directIt != directSatIt->second.end())
                    {
                        candidate.currentSatId = currentSatId;
                        candidate.currentRouterId = bridgeTable.satIdToRouterId.at(currentSatId);
                        candidate.targetSatId = targetSatId;
                        candidate.targetRouterId = targetRouterId;
                        candidate.nextHopIp = directIt->second.nextHopIp;
                        candidate.nextHopNeighborSatId = directIt->second.neighborSatId;
                        candidate.interfaceIndex = directIt->second.interfaceIndex;
                        candidate.outPort = directIt->second.outPort;
                        candidate.metric = directIt->second.metric;
                        candidate.areaGraphDerived = true;
                        candidate.targetArea = targetAreaIt->second;
                        candidate.selectedTowardsArea = towardArea;
                        candidate.selectedExitSatId = currentSatId;
                        candidateReachable = true;
                    }
                }
            }
            else if (currentEntriesIt != bridgeTable.byCurrentSatAndTargetRouter.end())
            {
                auto exitRouterIt = bridgeTable.satIdToRouterId.find(exitSatId);
                if (exitRouterIt != bridgeTable.satIdToRouterId.end())
                {
                    auto toExitIt = currentEntriesIt->second.find(exitRouterIt->second.Get());
                    if (toExitIt != currentEntriesIt->second.end())
                    {
                        candidate = toExitIt->second;
                        candidate.targetSatId = targetSatId;
                        candidate.targetRouterId = targetRouterId;
                        candidate.areaGraphDerived = true;
                        candidate.targetArea = targetAreaIt->second;
                        candidate.selectedTowardsArea = towardArea;
                        candidate.selectedExitSatId = exitSatId;
                        candidateReachable = true;
                    }
                }
            }

            if (!candidateReachable)
            {
                continue;
            }

            reachableAbrCandidates.push_back(exitSatId);
            const auto score =
                std::make_tuple(towardDistance, candidate.metric, towardArea, exitSatId);
            if (!resolved || score < bestScore)
            {
                bestScore = score;
                bestEntry = candidate;
                resolved = true;
            }
        }
    }

    std::sort(towardAreasWithAbr.begin(), towardAreasWithAbr.end());
    towardAreasWithAbr.erase(std::unique(towardAreasWithAbr.begin(), towardAreasWithAbr.end()),
                             towardAreasWithAbr.end());
    std::sort(abrCandidates.begin(), abrCandidates.end());
    abrCandidates.erase(std::unique(abrCandidates.begin(), abrCandidates.end()), abrCandidates.end());
    std::sort(reachableAbrCandidates.begin(), reachableAbrCandidates.end());
    reachableAbrCandidates.erase(std::unique(reachableAbrCandidates.begin(), reachableAbrCandidates.end()),
                                 reachableAbrCandidates.end());

    if (resolved)
    {
        resolution.resolved = true;
        resolution.entry = bestEntry;
        return resolution;
    }

    resolution.failureDetail = "sourceArea=" + std::to_string(currentAreaIt->second) +
                               " targetArea=" + std::to_string(targetAreaIt->second) +
                               " sourceAreaDistance=" + std::to_string(sourceDistance) +
                               " towardAreas=" + JoinUintVector(towardAreas) +
                               " towardAreasWithAbr=" + JoinUintVector(towardAreasWithAbr) +
                               " abrCandidates=" + JoinUintVector(abrCandidates) +
                               " reachableAbrCandidates=" + JoinUintVector(reachableAbrCandidates);
    if (towardAreasWithAbr.empty())
    {
        resolution.failureReason = "toward_area_has_no_known_abr";
    }
    else if (reachableAbrCandidates.empty())
    {
        resolution.failureReason = "source_area_has_no_reachable_abr";
    }
    else
    {
        resolution.failureReason = "reachable_abr_candidate_unselected";
    }
    return resolution;
}

TowardAbrResolution
ClassifyMissingTargetNextHop(const OspfReadonlyBridgeHelper::BridgeTable& bridgeTable,
                             uint32_t currentSatId,
                             uint32_t targetSatId)
{
    auto targetRouterIt = bridgeTable.satIdToRouterId.find(targetSatId);
    if (targetRouterIt == bridgeTable.satIdToRouterId.end())
    {
        TowardAbrResolution resolution;
        resolution.failureReason = "missing_target_router_id";
        return resolution;
    }
    return ResolveTowardTargetAbr(bridgeTable, currentSatId, targetSatId, targetRouterIt->second);
}

bool
IsMissingFirstHopReason(const std::string& reason)
{
    return reason == "missing_target_next_hop" || reason == "target_area_unknown" ||
           reason == "current_area_unknown" || reason == "same_area_target_no_first_hop" ||
           reason == "no_area_path" || reason == "no_abr_towards_target_area" ||
           reason == "area_distance_known_but_no_candidate_area" ||
           reason == "toward_area_has_no_known_abr" ||
           reason == "source_area_has_no_reachable_abr" ||
           reason == "reachable_abr_candidate_unselected";
}

bool
CanTryRelayRecovery(const std::string& reason)
{
    return IsMissingFirstHopReason(reason) || reason == "loop_detected" ||
           reason == "loop_two_node" || reason == "loop_revisit" ||
           reason == "no_area_progress";
}

OspfReadonlyBridgeHelper::PathRecoveryResult
RecoverSatellitePathDirect(const OspfReadonlyBridgeHelper::BridgeTable& bridgeTable,
                           uint32_t sourceSatId,
                           uint32_t targetSatId,
                           uint32_t maxHops)
{
    OspfReadonlyBridgeHelper::PathRecoveryResult result;
    auto targetRouterIt = bridgeTable.satIdToRouterId.find(targetSatId);
    if (targetRouterIt == bridgeTable.satIdToRouterId.end())
    {
        result.failureReason = "missing_target_router_id";
        return result;
    }

    std::unordered_set<uint32_t> visited;
    uint32_t currentSatId = sourceSatId;
    result.satellitePath.push_back(static_cast<int>(currentSatId));

    for (uint32_t hop = 0; hop <= maxHops; ++hop)
    {
        if (currentSatId == targetSatId)
        {
            result.success = true;
            return result;
        }
        if (visited.find(currentSatId) != visited.end())
        {
            result.failureReason = "loop_detected";
            return result;
        }
        visited.insert(currentSatId);

        auto currentIt = bridgeTable.byCurrentSatAndTargetRouter.find(currentSatId);
        if (currentIt == bridgeTable.byCurrentSatAndTargetRouter.end())
        {
            result.failureReason = "missing_current_sat_entries";
            return result;
        }
        auto nextIt = currentIt->second.find(targetRouterIt->second.Get());
        if (nextIt == currentIt->second.end())
        {
            const auto diagnosis =
                ClassifyMissingTargetNextHop(bridgeTable, currentSatId, targetSatId);
            result.failureReason = diagnosis.failureReason;
            result.failureDetail = diagnosis.failureDetail;
            return result;
        }

        const uint32_t nextSatId = nextIt->second.nextHopNeighborSatId;
        if (nextSatId == currentSatId)
        {
            result.failureReason = "self_next_hop";
            return result;
        }
        auto currentAreaIt = bridgeTable.satIdToArea.find(currentSatId);
        auto nextAreaIt = bridgeTable.satIdToArea.find(nextSatId);
        auto targetAreaIt = bridgeTable.satIdToArea.find(targetSatId);
        if (currentAreaIt != bridgeTable.satIdToArea.end() &&
            nextAreaIt != bridgeTable.satIdToArea.end() &&
            targetAreaIt != bridgeTable.satIdToArea.end() &&
            currentAreaIt->second != targetAreaIt->second &&
            nextAreaIt->second != currentAreaIt->second)
        {
            uint32_t currentDistance = 0;
            uint32_t nextDistance = 0;
            if (!GetAreaDistance(bridgeTable, currentAreaIt->second, targetAreaIt->second, currentDistance) ||
                !GetAreaDistance(bridgeTable, nextAreaIt->second, targetAreaIt->second, nextDistance) ||
                nextDistance >= currentDistance)
            {
                result.failureReason = "no_area_progress";
                return result;
            }
        }
        if (visited.find(nextSatId) != visited.end())
        {
            if (result.satellitePath.size() >= 2 &&
                static_cast<uint32_t>(result.satellitePath[result.satellitePath.size() - 2]) == nextSatId)
            {
                result.failureReason = "loop_two_node";
            }
            else
            {
                result.failureReason = "loop_revisit";
            }
            result.satellitePath.push_back(static_cast<int>(nextSatId));
            return result;
        }
        currentSatId = nextSatId;
        result.satellitePath.push_back(static_cast<int>(currentSatId));
    }

    result.failureReason = "hop_limit_exceeded";
    return result;
}

void
AppendPathWithoutDuplicate(std::vector<int>& base, const std::vector<int>& suffix)
{
    for (int satId : suffix)
    {
        if (base.empty() || base.back() != satId)
        {
            base.push_back(satId);
        }
    }
}

} // namespace

OspfReadonlyBridgeHelper::RoutingMetadata
OspfReadonlyBridgeHelper::LoadRoutingMetadataFromFile(const std::string& routingFilePath,
                                                      uint32_t satelliteCount,
                                                      uint32_t userCount,
                                                      uint32_t gatewayCount,
                                                      uint32_t totalNodeCount)
{
    RoutingMetadata result;
    std::ifstream in(routingFilePath);
    if (!in.is_open())
    {
        return result;
    }

    std::unordered_set<int> seenBusinessIds;
    std::string line;
    while (std::getline(in, line))
    {
        line = Trim(line);
        if (line.empty() || line[0] == '#')
        {
            continue;
        }
        ++result.parsedLines;
        const auto columns = Split(line, ';');
        if (columns.size() < 6)
        {
            ++result.skippedLines;
            continue;
        }

        int businessId = -1;
        double rateMbps = 0.0;
        try
        {
            businessId = std::stoi(columns[0]);
            const std::string& rateToken = columns[4];
            size_t splitPos = 0;
            while (splitPos < rateToken.size() &&
                   (std::isdigit(static_cast<unsigned char>(rateToken[splitPos])) || rateToken[splitPos] == '.'))
            {
                ++splitPos;
            }
            rateMbps = splitPos > 0 ? std::stod(rateToken.substr(0, splitPos)) : 0.0;
        }
        catch (const std::exception&)
        {
            ++result.skippedLines;
            continue;
        }
        if (businessId < 0 || seenBusinessIds.find(businessId) != seenBusinessIds.end())
        {
            ++result.skippedLines;
            continue;
        }

        std::vector<std::string> routeTokens;
        size_t pos = 0;
        while (pos <= columns[5].size())
        {
            const size_t next = columns[5].find("->", pos);
            const std::string token = Trim(columns[5].substr(pos, next - pos));
            if (!token.empty())
            {
                routeTokens.push_back(token);
            }
            if (next == std::string::npos)
            {
                break;
            }
            pos = next + 2;
        }

        std::vector<int> path;
        bool valid = !routeTokens.empty();
        for (const auto& token : routeTokens)
        {
            int nodeId = -1;
            if (!ParseRoutingNodeToken(token, satelliteCount, userCount, gatewayCount, nodeId) ||
                nodeId < 0 || nodeId >= static_cast<int>(totalNodeCount))
            {
                valid = false;
                break;
            }
            path.push_back(nodeId);
        }
        if (!valid || path.empty())
        {
            ++result.skippedLines;
            continue;
        }

        BusinessType type = UserToUser;
        const int gatewayStart = static_cast<int>(satelliteCount + userCount);
        if (path.front() >= gatewayStart && path.back() < gatewayStart)
        {
            type = GatewayToUser;
        }
        else if (path.front() < gatewayStart && path.back() >= gatewayStart)
        {
            type = UserToGateway;
        }

        BusinessExt business = {businessId,
                                businessId,
                                path.front(),
                                path.back(),
                                rateMbps,
                                1.0,
                                0.0,
                                0.0,
                                type,
                                QoSGuaranteed,
                                1,
                                Command,
                                -1};
        result.businesses.push_back(business);
        result.staticPaths[businessId] = path;
        seenBusinessIds.insert(businessId);
    }
    return result;
}

OspfReadonlyBridgeHelper::BridgeTable
OspfReadonlyBridgeHelper::BuildBridgeTable(
    const NodeContainer& satellites,
    const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe,
    const std::vector<std::unordered_map<uint32_t, uint32_t>>& neighborPortMaps)
{
    BridgeTable table;
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        Ptr<OspfApp> app = FindOspfApp(sat);
        if (sat == nullptr || app == nullptr)
        {
            continue;
        }
        const uint32_t satId = sat->GetId();
        const Ipv4Address routerId = app->GetRouterId();
        table.satIdToRouterId[satId] = routerId;
        table.routerIdRawToSatId[routerId.Get()] = satId;
        table.satIdToArea[satId] = app->GetArea();
        table.satIdIsAbr[satId] = app->IsAbr();
    }

    std::vector<OspfApp::ResolvedFirstHopTarget> targetRouterIds;
    targetRouterIds.reserve(table.satIdToRouterId.size());
    for (const auto& [satId, routerId] : table.satIdToRouterId)
    {
        uint32_t targetArea = 0;
        auto areaIt = table.satIdToArea.find(satId);
        if (areaIt != table.satIdToArea.end())
        {
            targetArea = areaIt->second;
        }
        targetRouterIds.push_back(OspfApp::ResolvedFirstHopTarget{routerId, targetArea});
    }

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        Ptr<OspfApp> app = FindOspfApp(sat);
        if (sat == nullptr || app == nullptr)
        {
            continue;
        }
        const uint32_t currentSatId = sat->GetId();
        auto nextHopMapIt = neighborProbe.satNextHopToNeighborSat.find(currentSatId);
        for (const auto& nextHop : app->ExportResolvedRouterFirstHops(targetRouterIds))
        {
            ++table.exportedNextHops;
            if (nextHop.exactRouterNextHop)
            {
                ++table.exactRouterNextHops;
            }
            else if (nextHop.areaResolvedNextHop)
            {
                ++table.areaResolvedFirstHops;
            }
            else
            {
                ++table.routeResolvedFirstHops;
            }
            auto targetIt = table.routerIdRawToSatId.find(nextHop.targetRouterId.Get());
            if (targetIt == table.routerIdRawToSatId.end())
            {
                continue;
            }

            uint32_t neighborSatId = 0;
            if (nextHopMapIt == neighborProbe.satNextHopToNeighborSat.end() ||
                !FindNeighborByNextHopIp(nextHopMapIt->second, nextHop.gateway, neighborSatId))
            {
                ++table.unresolvedNextHopIp;
                continue;
            }

            int outPort = -1;
            if (currentSatId >= neighborPortMaps.size())
            {
                ++table.missingNeighborPort;
                continue;
            }
            auto portIt = neighborPortMaps[currentSatId].find(neighborSatId);
            if (portIt == neighborPortMaps[currentSatId].end())
            {
                ++table.missingNeighborPort;
                continue;
            }
            outPort = static_cast<int>(portIt->second) + 6;

            BridgeNextHopEntry entry;
            entry.currentSatId = currentSatId;
            entry.currentRouterId = app->GetRouterId();
            entry.targetSatId = targetIt->second;
            entry.targetRouterId = nextHop.targetRouterId;
            entry.nextHopIp = nextHop.gateway;
            entry.nextHopNeighborSatId = neighborSatId;
            entry.interfaceIndex = nextHop.interfaceIndex;
            entry.outPort = outPort;
            entry.metric = nextHop.metric;
            table.byCurrentSatAndTargetRouter[currentSatId][nextHop.targetRouterId.Get()] = entry;
            ++table.installedEntries;
        }
    }

    std::unordered_map<uint32_t, std::set<uint32_t>> areaAdjacency;
    std::unordered_map<uint32_t, std::unordered_map<uint32_t, std::vector<uint32_t>>> exitSatsByArea;
    std::unordered_map<uint32_t, std::unordered_map<uint32_t, DirectAreaExitEntry>>
        directAreaExits;
    for (const auto& [satId, ifMap] : neighborProbe.satIfaceToNeighborSat)
    {
        auto localAreaIt = table.satIdToArea.find(satId);
        if (localAreaIt == table.satIdToArea.end())
        {
            continue;
        }

        for (const auto& [ifIndex, neighborSatId] : ifMap)
        {
            auto neighborAreaIt = table.satIdToArea.find(neighborSatId);
            if (neighborAreaIt == table.satIdToArea.end() ||
                neighborAreaIt->second == localAreaIt->second)
            {
                continue;
            }

            const uint32_t localArea = localAreaIt->second;
            const uint32_t neighborArea = neighborAreaIt->second;
            areaAdjacency[localArea].insert(neighborArea);
            areaAdjacency[neighborArea].insert(localArea);
            exitSatsByArea[localArea][neighborArea].push_back(satId);

            auto nextHopMapIt = neighborProbe.satNextHopToNeighborSat.find(satId);
            if (nextHopMapIt == neighborProbe.satNextHopToNeighborSat.end())
            {
                continue;
            }

            Ipv4Address nextHopIp;
            if (!FindNextHopIpByNeighborSat(nextHopMapIt->second, neighborSatId, nextHopIp))
            {
                continue;
            }
            if (satId >= neighborPortMaps.size())
            {
                continue;
            }
            auto portIt = neighborPortMaps[satId].find(neighborSatId);
            if (portIt == neighborPortMaps[satId].end())
            {
                continue;
            }

            DirectAreaExitEntry directEntry;
            directEntry.towardsArea = neighborArea;
            directEntry.neighborSatId = neighborSatId;
            directEntry.nextHopIp = nextHopIp;
            directEntry.interfaceIndex = ifIndex;
            directEntry.outPort = static_cast<int>(portIt->second) + 6;
            directEntry.metric = 1;
            directAreaExits[satId][neighborArea] = directEntry;
        }
    }
    table.areaAdjacency = areaAdjacency;
    table.exitSatsByAreaAndTowardsArea = exitSatsByArea;
    table.directAreaExitBySatAndTowardsArea = directAreaExits;
    std::set<uint32_t> allAreas;
    for (const auto& [satId, area] : table.satIdToArea)
    {
        (void)satId;
        allAreas.insert(area);
    }
    for (const auto& [area, neighbors] : areaAdjacency)
    {
        allAreas.insert(area);
        allAreas.insert(neighbors.begin(), neighbors.end());
    }
    for (uint32_t area : allAreas)
    {
        table.areaDistances[area] = ComputeAreaDistancesFrom(areaAdjacency, area);
    }

    for (const auto& [currentSatId, currentRouterId] : table.satIdToRouterId)
    {
        (void)currentRouterId;
        auto sourceAreaIt = table.satIdToArea.find(currentSatId);
        if (sourceAreaIt == table.satIdToArea.end())
        {
            continue;
        }
        for (const auto& [targetSatId, targetRouterId] : table.satIdToRouterId)
        {
            if (currentSatId == targetSatId)
            {
                continue;
            }
            if (table.byCurrentSatAndTargetRouter[currentSatId].find(targetRouterId.Get()) !=
                table.byCurrentSatAndTargetRouter[currentSatId].end())
            {
                continue;
            }

            auto targetAreaIt = table.satIdToArea.find(targetSatId);
            if (targetAreaIt == table.satIdToArea.end() ||
                targetAreaIt->second == sourceAreaIt->second)
            {
                continue;
            }

            const auto resolution =
                ResolveTowardTargetAbr(table, currentSatId, targetSatId, targetRouterId);
            if (resolution.resolved)
            {
                table.byCurrentSatAndTargetRouter[currentSatId][targetRouterId.Get()] =
                    resolution.entry;
                ++table.areaGraphResolvedFirstHops;
                ++table.installedEntries;
            }
        }
    }
    return table;
}

OspfReadonlyBridgeHelper::PathRecoveryResult
OspfReadonlyBridgeHelper::RecoverSatellitePath(const BridgeTable& bridgeTable,
                                               uint32_t sourceSatId,
                                               uint32_t targetSatId,
                                               uint32_t maxHops)
{
    PathRecoveryResult direct = RecoverSatellitePathDirect(bridgeTable, sourceSatId, targetSatId, maxHops);
    if (direct.success || !CanTryRelayRecovery(direct.failureReason))
    {
        return direct;
    }

    auto targetRouterIt = bridgeTable.satIdToRouterId.find(targetSatId);
    if (targetRouterIt == bridgeTable.satIdToRouterId.end())
    {
        PathRecoveryResult result;
        result.failureReason = "missing_target_router_id";
        return result;
    }

    auto targetAreaIt = bridgeTable.satIdToArea.find(targetSatId);
    auto sourceEntriesIt = bridgeTable.byCurrentSatAndTargetRouter.find(sourceSatId);
    if (targetAreaIt == bridgeTable.satIdToArea.end() ||
        sourceEntriesIt == bridgeTable.byCurrentSatAndTargetRouter.end())
    {
        return direct;
    }

    PathRecoveryResult best;
    best.failureReason = direct.failureReason;
    best.failureDetail = direct.failureDetail;
    for (const auto& [relayRouterRaw, relayEntry] : sourceEntriesIt->second)
    {
        (void)relayRouterRaw;
        const uint32_t relaySatId = relayEntry.targetSatId;
        if (relaySatId == sourceSatId || relaySatId == targetSatId)
        {
            continue;
        }
        auto relayAreaIt = bridgeTable.satIdToArea.find(relaySatId);
        if (relayAreaIt == bridgeTable.satIdToArea.end() || relayAreaIt->second != targetAreaIt->second)
        {
            continue;
        }

        const PathRecoveryResult toRelay =
            RecoverSatellitePathDirect(bridgeTable, sourceSatId, relaySatId, maxHops);
        if (!toRelay.success)
        {
            continue;
        }
        const PathRecoveryResult relayToTarget =
            RecoverSatellitePathDirect(bridgeTable, relaySatId, targetSatId, maxHops);
        if (!relayToTarget.success)
        {
            continue;
        }

        PathRecoveryResult combined;
        combined.success = true;
        combined.satellitePath = toRelay.satellitePath;
        AppendPathWithoutDuplicate(combined.satellitePath, relayToTarget.satellitePath);
        if (!best.success || combined.satellitePath.size() < best.satellitePath.size())
        {
            best = combined;
        }
    }

    return best.success ? best : direct;
}

OspfReadonlyBridgeHelper::CandidateSummary
OspfReadonlyBridgeHelper::BuildCandidateBusinessPaths(
    const std::vector<BusinessExt>& businesses,
    const std::unordered_map<int, std::vector<int>>& staticPaths,
    const BridgeTable& bridgeTable,
    const std::unordered_map<int, int>& userToSatelliteMap,
    const std::unordered_map<int, int>& gatewayToSatelliteMap,
    uint32_t satelliteCount,
    uint32_t userCount,
    uint32_t gatewayCount,
    std::unordered_map<int, std::vector<int>>* explicitBusinessPaths,
    uint32_t maxSamples)
{
    CandidateSummary summary;
    summary.totalBusinesses = businesses.size();
    const uint32_t maxHops = std::max<uint32_t>(satelliteCount + 1, 1);
    if (explicitBusinessPaths)
    {
        explicitBusinessPaths->clear();
    }

    for (const auto& business : businesses)
    {
        CandidateBusinessPath candidate;
        candidate.businessId = business.BusinessID;
        candidate.sourceNodeId = business.SourceUserID;
        candidate.destinationNodeId = business.DestinationUserID;
        auto staticIt = staticPaths.find(business.BusinessID);
        if (staticIt != staticPaths.end())
        {
            candidate.staticPath = staticIt->second;
        }

        int ingressSatId = -1;
        int egressSatId = -1;
        std::string reason;
        if (!ResolveEndpointSatellite(business.SourceUserID,
                                      userToSatelliteMap,
                                      gatewayToSatelliteMap,
                                      satelliteCount,
                                      userCount,
                                      gatewayCount,
                                      ingressSatId,
                                      reason,
                                      true))
        {
            candidate.failureReason = reason;
            CountEndpointMappingFailure(reason, true, summary);
        }
        else if (!ResolveEndpointSatellite(business.DestinationUserID,
                                           userToSatelliteMap,
                                           gatewayToSatelliteMap,
                                           satelliteCount,
                                           userCount,
                                           gatewayCount,
                                           egressSatId,
                                           reason,
                                           false))
        {
            candidate.failureReason = reason;
            CountEndpointMappingFailure(reason, false, summary);
        }
        else
        {
            candidate.ingressSatId = ingressSatId;
            candidate.egressSatId = egressSatId;
            auto recovered = RecoverSatellitePath(bridgeTable,
                                                  static_cast<uint32_t>(ingressSatId),
                                                  static_cast<uint32_t>(egressSatId),
                                                  maxHops);
            if (!recovered.success)
            {
                candidate.failureReason = recovered.failureReason;
                candidate.failureDetail = recovered.failureDetail;
                candidate.satellitePath = recovered.satellitePath;
                ++summary.pathRecoveryFailed;
                if (recovered.failureReason == "missing_target_next_hop")
                {
                    ++summary.missingTargetNextHop;
                }
                else if (recovered.failureReason == "loop_detected")
                {
                    ++summary.loopDetected;
                }
                else if (recovered.failureReason == "loop_two_node")
                {
                    ++summary.loopDetected;
                    ++summary.loopTwoNode;
                }
                else if (recovered.failureReason == "loop_revisit")
                {
                    ++summary.loopDetected;
                    ++summary.loopRevisit;
                }
                else if (recovered.failureReason == "no_area_progress")
                {
                    ++summary.noAreaProgress;
                }
                else if (recovered.failureReason == "target_area_unknown")
                {
                    ++summary.missingTargetNextHop;
                    ++summary.targetAreaUnknown;
                }
                else if (recovered.failureReason == "no_area_path")
                {
                    ++summary.missingTargetNextHop;
                    ++summary.noAreaPath;
                }
                else if (recovered.failureReason == "no_abr_towards_target_area" ||
                         recovered.failureReason == "area_distance_known_but_no_candidate_area" ||
                         recovered.failureReason == "toward_area_has_no_known_abr" ||
                         recovered.failureReason == "source_area_has_no_reachable_abr" ||
                         recovered.failureReason == "reachable_abr_candidate_unselected")
                {
                    ++summary.missingTargetNextHop;
                    ++summary.noAbrTowardsTargetArea;
                    if (recovered.failureReason == "area_distance_known_but_no_candidate_area")
                    {
                        ++summary.areaDistanceKnownButNoCandidateArea;
                    }
                    else if (recovered.failureReason == "toward_area_has_no_known_abr")
                    {
                        ++summary.towardAreaHasNoKnownAbr;
                    }
                    else if (recovered.failureReason == "source_area_has_no_reachable_abr")
                    {
                        ++summary.sourceAreaHasNoReachableAbr;
                    }
                    else if (recovered.failureReason == "reachable_abr_candidate_unselected")
                    {
                        ++summary.reachableAbrCandidateUnselected;
                    }
                }
                else if (recovered.failureReason == "same_area_target_no_first_hop")
                {
                    ++summary.missingTargetNextHop;
                    ++summary.sameAreaTargetNoFirstHop;
                }
                else if (recovered.failureReason == "missing_current_sat_entries")
                {
                    ++summary.missingCurrentSatEntries;
                }
                else
                {
                    ++summary.otherPathRecoveryFailures;
                }
            }
            else
            {
                candidate.success = true;
                candidate.satellitePath = recovered.satellitePath;
                if (business.SourceUserID >= static_cast<int>(satelliteCount))
                {
                    candidate.candidatePath.push_back(business.SourceUserID);
                }
                for (int satId : recovered.satellitePath)
                {
                    if (candidate.candidatePath.empty() || candidate.candidatePath.back() != satId)
                    {
                        candidate.candidatePath.push_back(satId);
                    }
                }
                if (business.DestinationUserID >= static_cast<int>(satelliteCount) &&
                    (candidate.candidatePath.empty() || candidate.candidatePath.back() != business.DestinationUserID))
                {
                    candidate.candidatePath.push_back(business.DestinationUserID);
                }
                if (explicitBusinessPaths)
                {
                    (*explicitBusinessPaths)[business.BusinessID] = candidate.candidatePath;
                }
                ++summary.candidatePathCount;

                if (!candidate.staticPath.empty())
                {
                    const auto staticSatSegment = ExtractSatelliteSegment(candidate.staticPath, satelliteCount);
                    if (!staticSatSegment.empty())
                    {
                        ++summary.staticComparable;
                        summary.totalStaticSatHops += staticSatSegment.size();
                        summary.totalCandidateSatHops += candidate.satellitePath.size();
                        const bool ingressMatch = staticSatSegment.front() == candidate.ingressSatId;
                        const bool egressMatch = staticSatSegment.back() == candidate.egressSatId;
                        if (ingressMatch)
                        {
                            ++summary.staticIngressMatch;
                        }
                        if (egressMatch)
                        {
                            ++summary.staticEgressMatch;
                        }
                        if (ingressMatch && egressMatch)
                        {
                            ++summary.staticBothEndpointMatch;
                        }
                        const int hopDiff = std::abs(static_cast<int>(staticSatSegment.size()) -
                                                     static_cast<int>(candidate.satellitePath.size()));
                        if (hopDiff <= 2)
                        {
                            ++summary.hopCountWithinTwo;
                        }
                    }
                }
            }
        }

        if (summary.samples.size() < maxSamples)
        {
            summary.samples.push_back(candidate);
        }
    }

    return summary;
}

void
OspfReadonlyBridgeHelper::WriteBridgeTableSummary(const BridgeTable& bridgeTable,
                                                  std::ostream& os,
                                                  uint32_t maxSamples)
{
    os << "[BridgeInputModel]" << std::endl;
    os << "primaryPathKey=routerId" << std::endl;
    os << "currentSatKey=nodeId" << std::endl;
    os << "fields=currentSatId,currentRouterId,targetSatId,targetRouterId,nextHopIp,nextHopNeighborSatId,interfaceIndex,outPort,metric" << std::endl;
    os << "outPortRule=neighborPortMaps[currentSatId][nextHopNeighborSatId]+6" << std::endl;
    os << "satRouterIdCount=" << bridgeTable.satIdToRouterId.size() << std::endl;
    os << "satAreaCount=" << bridgeTable.satIdToArea.size() << std::endl;
    os << "exportedResolvedFirstHops=" << bridgeTable.exportedNextHops << std::endl;
    os << "exactRouterNextHops=" << bridgeTable.exactRouterNextHops << std::endl;
    os << "areaResolvedFirstHops=" << bridgeTable.areaResolvedFirstHops << std::endl;
    os << "areaGraphResolvedFirstHops=" << bridgeTable.areaGraphResolvedFirstHops << std::endl;
    os << "routeResolvedFirstHops=" << bridgeTable.routeResolvedFirstHops << std::endl;
    os << "installedBridgeEntries=" << bridgeTable.installedEntries << std::endl;
    os << "areaAdjacencyCount=" << bridgeTable.areaAdjacency.size() << std::endl;
    os << "exitAreaGroupCount=" << bridgeTable.exitSatsByAreaAndTowardsArea.size() << std::endl;
    os << "directAreaExitSatCount=" << bridgeTable.directAreaExitBySatAndTowardsArea.size()
       << std::endl;
    os << "unresolvedNextHopIp=" << bridgeTable.unresolvedNextHopIp << std::endl;
    os << "missingNeighborPort=" << bridgeTable.missingNeighborPort << std::endl;

    uint32_t printed = 0;
    for (const auto& [currentSatId, entries] : bridgeTable.byCurrentSatAndTargetRouter)
    {
        for (const auto& [targetRouterRaw, entry] : entries)
        {
            (void)targetRouterRaw;
            if (printed >= maxSamples)
            {
                return;
            }
            os << "  currentSat=" << currentSatId
               << " currentRouter=" << entry.currentRouterId
               << " targetSat=" << entry.targetSatId
               << " targetRouter=" << entry.targetRouterId
               << " nextHopIp=" << entry.nextHopIp
               << " nextHopSat=" << entry.nextHopNeighborSatId
               << " ifIndex=" << entry.interfaceIndex
               << " outPort=" << entry.outPort
               << " metric=" << entry.metric
               << " towardsArea=" << entry.selectedTowardsArea
               << " exitSat=" << entry.selectedExitSatId << std::endl;
            ++printed;
        }
    }
}

void
OspfReadonlyBridgeHelper::WriteCandidateSummary(const CandidateSummary& summary,
                                                std::ostream& os,
                                                uint32_t maxSamples)
{
    os << "[CandidateBusinessPaths]" << std::endl;
    os << "totalBusinesses=" << summary.totalBusinesses << std::endl;
    os << "candidatePathCount=" << summary.candidatePathCount << std::endl;
    os << "missingIngressMapping=" << summary.missingIngressMapping << std::endl;
    os << "missingEgressMapping=" << summary.missingEgressMapping << std::endl;
    os << "pathRecoveryFailed=" << summary.pathRecoveryFailed << std::endl;
    os << "missingTargetNextHop=" << summary.missingTargetNextHop << std::endl;
    os << "loopDetected=" << summary.loopDetected << std::endl;
    os << "loopTwoNode=" << summary.loopTwoNode << std::endl;
    os << "loopRevisit=" << summary.loopRevisit << std::endl;
    os << "noAreaProgress=" << summary.noAreaProgress << std::endl;
    os << "targetAreaUnknown=" << summary.targetAreaUnknown << std::endl;
    os << "noAreaPath=" << summary.noAreaPath << std::endl;
    os << "noAbrTowardsTargetArea=" << summary.noAbrTowardsTargetArea << std::endl;
    os << "areaDistanceKnownButNoCandidateArea=" << summary.areaDistanceKnownButNoCandidateArea
       << std::endl;
    os << "towardAreaHasNoKnownAbr=" << summary.towardAreaHasNoKnownAbr << std::endl;
    os << "sourceAreaHasNoReachableAbr=" << summary.sourceAreaHasNoReachableAbr << std::endl;
    os << "reachableAbrCandidateUnselected=" << summary.reachableAbrCandidateUnselected
       << std::endl;
    os << "sameAreaTargetNoFirstHop=" << summary.sameAreaTargetNoFirstHop << std::endl;
    os << "missingCurrentSatEntries=" << summary.missingCurrentSatEntries << std::endl;
    os << "otherPathRecoveryFailures=" << summary.otherPathRecoveryFailures << std::endl;
    os << "invalidEndpoint=" << summary.invalidEndpoint << std::endl;
    os << "staticComparable=" << summary.staticComparable << std::endl;
    os << "staticIngressMatch=" << summary.staticIngressMatch << std::endl;
    os << "staticEgressMatch=" << summary.staticEgressMatch << std::endl;
    os << "staticBothEndpointMatch=" << summary.staticBothEndpointMatch << std::endl;
    os << "hopCountWithinTwo=" << summary.hopCountWithinTwo << std::endl;
    os << "totalStaticSatHops=" << summary.totalStaticSatHops << std::endl;
    os << "totalCandidateSatHops=" << summary.totalCandidateSatHops << std::endl;

    uint32_t printed = 0;
    for (const auto& sample : summary.samples)
    {
        if (printed >= maxSamples)
        {
            break;
        }
        os << "  business=" << sample.businessId
           << " success=" << (sample.success ? "true" : "false")
           << " src=" << sample.sourceNodeId
           << " dst=" << sample.destinationNodeId
           << " ingressSat=" << sample.ingressSatId
           << " egressSat=" << sample.egressSatId
           << " reason=" << sample.failureReason
           << " detail=" << sample.failureDetail
           << " satPath=" << PathToString(sample.satellitePath)
           << " candidatePath=" << PathToString(sample.candidatePath)
           << " staticPath=" << PathToString(sample.staticPath) << std::endl;
        ++printed;
    }
}

void
OspfReadonlyBridgeHelper::WriteCandidatePathsFile(const CandidateSummary& summary,
                                                  const std::filesystem::path& outputFile,
                                                  uint32_t maxSamples)
{
    std::ofstream out(outputFile, std::ios::trunc);
    if (!out.is_open())
    {
        return;
    }
    WriteCandidateSummary(summary, out, maxSamples);
}

} // namespace ns3
