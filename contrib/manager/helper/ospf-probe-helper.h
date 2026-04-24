#ifndef OSPF_PROBE_HELPER_H
#define OSPF_PROBE_HELPER_H

#include "ns3/application-container.h"
#include "ns3/business-manager-helper.h"
#include "ns3/graph.h"
#include "ns3/ipv4-address.h"
#include "ns3/node-container.h"

#include <cstdint>
#include <ostream>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ns3
{

class OspfProbeHelper
{
public:
    struct NeighborMappingProbeResult
    {
        std::unordered_map<uint32_t, std::unordered_map<uint32_t, uint32_t>> satIfaceToNeighborSat;
        std::unordered_map<uint32_t, std::vector<std::pair<Ipv4Address, uint32_t>>> satNextHopToNeighborSat;
        uint32_t directedSatLinks{0};
        uint32_t missingIpv4OnNeighborIf{0};
    };

    struct BusinessFlowBindingProbeResult
    {
        uint32_t businessCount{0};
        uint32_t clientCount{0};
        uint32_t businessIdFlowIdMismatch{0};
        uint32_t duplicateFlowIdInBusinesses{0};
        uint32_t clientFlowNotInBusinesses{0};
        bool isStableOneToOne{false};
    };

    struct AccessSatelliteMappingProbeResult
    {
        uint32_t userCount{0};
        uint32_t gatewayCount{0};
        uint32_t userMapSize{0};
        uint32_t gatewayMapSize{0};
        uint32_t usersMissingMapping{0};
        uint32_t gatewaysMissingMapping{0};
        bool hasUserMappingSource{false};
        bool hasGatewayMappingSource{false};
    };

    static NeighborMappingProbeResult ProbeSatelliteNeighborMappings(const NodeContainer& satellites);

    static BusinessFlowBindingProbeResult ProbeBusinessFlowBinding(const std::vector<BusinessExt>& businesses,
                                                                   const ApplicationContainer& clients);

    static AccessSatelliteMappingProbeResult ProbeAccessSatelliteMappings(const Graph& graph,
                                                                          const NodeContainer& users,
                                                                          const NodeContainer& gateways);

    static void PrintNeighborMappingSummary(const NeighborMappingProbeResult& result,
                                            std::ostream& os,
                                            uint32_t maxSamples = 5);

    static void PrintBusinessFlowBindingSummary(const BusinessFlowBindingProbeResult& result,
                                                std::ostream& os);

    static void PrintAccessSatelliteMappingSummary(const AccessSatelliteMappingProbeResult& result,
                                                   std::ostream& os);
};

} // namespace ns3

#endif // OSPF_PROBE_HELPER_H
