#include "ospf-probe-helper.h"

#include "ns3/channel.h"
#include "ns3/ipv4.h"
#include "ns3/my-udp-client.h"
#include "ns3/net-device.h"
#include "ns3/node.h"
#include "ns3/point-to-point-net-device.h"

#include <algorithm>
#include <unordered_set>

namespace ns3
{

OspfProbeHelper::NeighborMappingProbeResult
OspfProbeHelper::ProbeSatelliteNeighborMappings(const NodeContainer& satellites)
{
    NeighborMappingProbeResult result;

    std::unordered_set<uint32_t> satelliteNodeIds;
    satelliteNodeIds.reserve(satellites.GetN());
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> satellite = satellites.Get(i);
        if (satellite)
        {
            satelliteNodeIds.insert(satellite->GetId());
        }
    }

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> localNode = satellites.Get(i);
        if (!localNode)
        {
            continue;
        }

        const uint32_t localNodeId = localNode->GetId();
        for (uint32_t d = 0; d < localNode->GetNDevices(); ++d)
        {
            Ptr<NetDevice> localDevice = localNode->GetDevice(d);
            if (!DynamicCast<PointToPointNetDevice>(localDevice))
            {
                continue;
            }

            Ptr<Channel> channel = localDevice->GetChannel();
            if (!channel || channel->GetNDevices() != 2)
            {
                continue;
            }

            Ptr<NetDevice> remoteDevice = channel->GetDevice(0);
            if (remoteDevice == localDevice)
            {
                remoteDevice = channel->GetDevice(1);
            }

            Ptr<Node> remoteNode = remoteDevice ? remoteDevice->GetNode() : nullptr;
            if (!remoteNode)
            {
                continue;
            }

            const uint32_t remoteNodeId = remoteNode->GetId();
            if (satelliteNodeIds.find(remoteNodeId) == satelliteNodeIds.end())
            {
                continue;
            }

            const uint32_t ifIndex = localDevice->GetIfIndex();
            result.satIfaceToNeighborSat[localNodeId][ifIndex] = remoteNodeId;

            Ptr<Ipv4> remoteIpv4 = remoteNode->GetObject<Ipv4>();
            const uint32_t remoteIfIndex = remoteDevice->GetIfIndex();
            if (!remoteIpv4 || remoteIfIndex >= remoteIpv4->GetNInterfaces() ||
                remoteIpv4->GetNAddresses(remoteIfIndex) == 0)
            {
                ++result.missingIpv4OnNeighborIf;
                continue;
            }

            const Ipv4Address nextHopIp = remoteIpv4->GetAddress(remoteIfIndex, 0).GetLocal();
            auto& nextHopList = result.satNextHopToNeighborSat[localNodeId];
            const auto exists = std::find_if(nextHopList.begin(),
                                             nextHopList.end(),
                                             [nextHopIp, remoteNodeId](const auto& item) {
                                                 return item.first == nextHopIp &&
                                                        item.second == remoteNodeId;
                                             });
            if (exists == nextHopList.end())
            {
                nextHopList.emplace_back(nextHopIp, remoteNodeId);
            }
        }
    }

    for (const auto& [satId, ifMap] : result.satIfaceToNeighborSat)
    {
        (void)satId;
        result.directedSatLinks += ifMap.size();
    }

    return result;
}

OspfProbeHelper::BusinessFlowBindingProbeResult
OspfProbeHelper::ProbeBusinessFlowBinding(const std::vector<BusinessExt>& businesses,
                                          const ApplicationContainer& clients)
{
    BusinessFlowBindingProbeResult result;
    result.businessCount = businesses.size();

    std::unordered_set<uint32_t> businessFlowIds;
    businessFlowIds.reserve(businesses.size());

    for (const auto& business : businesses)
    {
        if (business.BusinessID != business.FlowID)
        {
            ++result.businessIdFlowIdMismatch;
        }

        const uint32_t flowId = static_cast<uint32_t>(business.FlowID);
        if (!businessFlowIds.insert(flowId).second)
        {
            ++result.duplicateFlowIdInBusinesses;
        }
    }

    for (uint32_t i = 0; i < clients.GetN(); ++i)
    {
        Ptr<MyUdpClient> client = DynamicCast<MyUdpClient>(clients.Get(i));
        if (!client)
        {
            continue;
        }

        ++result.clientCount;
        const uint32_t flowId = client->GetFlowId();
        if (businessFlowIds.find(flowId) == businessFlowIds.end())
        {
            ++result.clientFlowNotInBusinesses;
        }
    }

    result.isStableOneToOne = (result.businessIdFlowIdMismatch == 0) &&
                              (result.duplicateFlowIdInBusinesses == 0) &&
                              (result.clientFlowNotInBusinesses == 0);

    return result;
}

OspfProbeHelper::AccessSatelliteMappingProbeResult
OspfProbeHelper::ProbeAccessSatelliteMappings(const Graph& graph,
                                              const NodeContainer& users,
                                              const NodeContainer& gateways)
{
    AccessSatelliteMappingProbeResult result;
    const auto& userMap = graph.GetUserToSatelliteMap();
    const auto& gatewayMap = graph.GetGatewayToSatelliteMap();

    result.userCount = users.GetN();
    result.gatewayCount = gateways.GetN();
    result.userMapSize = userMap.size();
    result.gatewayMapSize = gatewayMap.size();

    for (uint32_t i = 0; i < users.GetN(); ++i)
    {
        Ptr<Node> userNode = users.Get(i);
        if (!userNode)
        {
            continue;
        }

        if (userMap.find(userNode->GetId()) == userMap.end())
        {
            ++result.usersMissingMapping;
        }
    }

    for (uint32_t i = 0; i < gateways.GetN(); ++i)
    {
        Ptr<Node> gatewayNode = gateways.Get(i);
        if (!gatewayNode)
        {
            continue;
        }

        if (gatewayMap.find(gatewayNode->GetId()) == gatewayMap.end())
        {
            ++result.gatewaysMissingMapping;
        }
    }

    result.hasUserMappingSource = !userMap.empty();
    result.hasGatewayMappingSource = !gatewayMap.empty();

    return result;
}

void
OspfProbeHelper::PrintNeighborMappingSummary(const NeighborMappingProbeResult& result,
                                             std::ostream& os,
                                             uint32_t maxSamples)
{
    os << "[Probe][NeighborMapping] satellites_with_if_map=" << result.satIfaceToNeighborSat.size()
       << " directed_links=" << result.directedSatLinks
       << " next_hop_maps=" << result.satNextHopToNeighborSat.size()
       << " missing_neighbor_ipv4=" << result.missingIpv4OnNeighborIf << std::endl;

    uint32_t printed = 0;
    for (const auto& [satId, ifMap] : result.satIfaceToNeighborSat)
    {
        for (const auto& [ifIndex, neighborSat] : ifMap)
        {
            os << "  sat=" << satId << " ifIndex=" << ifIndex
               << " -> neighborSat=" << neighborSat << std::endl;
            ++printed;
            if (printed >= maxSamples)
            {
                return;
            }
        }
    }
}

void
OspfProbeHelper::PrintBusinessFlowBindingSummary(const BusinessFlowBindingProbeResult& result,
                                                 std::ostream& os)
{
    os << "[Probe][BusinessFlowBinding] businesses=" << result.businessCount
       << " clients=" << result.clientCount
       << " id_flow_mismatch=" << result.businessIdFlowIdMismatch
       << " duplicate_flow_in_businesses=" << result.duplicateFlowIdInBusinesses
       << " client_flow_not_in_businesses=" << result.clientFlowNotInBusinesses
       << " stable_one_to_one=" << (result.isStableOneToOne ? "true" : "false") << std::endl;
}

void
OspfProbeHelper::PrintAccessSatelliteMappingSummary(const AccessSatelliteMappingProbeResult& result,
                                                    std::ostream& os)
{
    os << "[Probe][AccessMapping] users=" << result.userCount
       << " user_map_size=" << result.userMapSize
       << " users_missing=" << result.usersMissingMapping
       << " gateways=" << result.gatewayCount
       << " gateway_map_size=" << result.gatewayMapSize
       << " gateways_missing=" << result.gatewaysMissingMapping
       << " has_user_source=" << (result.hasUserMappingSource ? "true" : "false")
       << " has_gateway_source=" << (result.hasGatewayMappingSource ? "true" : "false")
       << std::endl;
}

} // namespace ns3
