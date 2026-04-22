#include "network-capacity-helper.h"

#include "ns3/data-rate.h"
#include "ns3/log.h"
#include "ns3/my-udp-client.h"
#include "ns3/my-udp-server.h"
#include "ns3/point-to-point-net-device.h"
#include "ns3/simulator.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("NetworkCapacityHelper");

namespace
{

constexpr double EPSILON = 1e-12;

void
RecordTx(IslTrace* trace, uint32_t linkId, Ptr<const Packet> packet)
{
    if (!trace || !packet || linkId >= trace->links.size())
    {
        return;
    }

    if (trace->windowSeconds <= 0.0 || trace->simulationSeconds <= 0.0)
    {
        return;
    }

    const double nowSeconds = Simulator::Now().GetSeconds();
    if (nowSeconds < 0.0 || nowSeconds >= trace->simulationSeconds)
    {
        return;
    }

    const uint32_t windowIndex = static_cast<uint32_t>(nowSeconds / trace->windowSeconds);
    auto& link = trace->links[linkId];
    if (windowIndex >= link.txBytes.size())
    {
        return;
    }

    link.txBytes[windowIndex] += packet->GetSize();
}

std::set<std::pair<uint32_t, uint32_t>>
BuildActiveEdges(const Graph& graph, const NodeContainer& satellites)
{
    std::unordered_set<uint32_t> satIds;
    satIds.reserve(satellites.GetN());
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        satIds.insert(satellites.Get(i)->GetId());
    }

    std::set<std::pair<uint32_t, uint32_t>> edges;
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        const uint32_t nodeId = satellites.Get(i)->GetId();
        if (nodeId >= static_cast<uint32_t>(graph.size()))
        {
            continue;
        }

        for (const auto& [neighborInt, weight] : graph.getNeighbors(static_cast<int>(nodeId)))
        {
            if (neighborInt < 0 || weight <= 0.0)
            {
                continue;
            }

            const uint32_t neighborId = static_cast<uint32_t>(neighborInt);
            if (neighborId == nodeId || satIds.find(neighborId) == satIds.end())
            {
                continue;
            }

            edges.insert(std::minmax(nodeId, neighborId));
        }
    }

    return edges;
}

} // namespace

std::vector<EffectiveServiceFlowSample>
NetworkCapacityHelper::CollectFlows(const ApplicationContainer& clientApps,
                                    const ApplicationContainer& serverApps,
                                    const std::vector<BusinessExt>& businesses)
{
    std::unordered_map<uint32_t, EffectiveServiceFlowSample> samplesByFlowId;
    std::unordered_map<uint32_t, double> weightsByFlowId;

    for (const auto& business : businesses)
    {
        const double weight = business.Weight > 0.0 ? business.Weight : 1.0;
        weightsByFlowId[static_cast<uint32_t>(business.FlowID)] = weight;
    }

    for (uint32_t i = 0; i < clientApps.GetN(); ++i)
    {
        Ptr<MyUdpClient> client = DynamicCast<MyUdpClient>(clientApps.Get(i));
        if (!client)
        {
            continue;
        }

        const uint32_t flowId = client->GetFlowId();
        auto& sample = samplesByFlowId[flowId];
        sample.flowId = flowId;
        sample.sentPackets += client->GetSent();
        sample.sentBytes += client->GetTotalTx();
    }

    for (uint32_t i = 0; i < serverApps.GetN(); ++i)
    {
        Ptr<MyUdpServer> server = DynamicCast<MyUdpServer>(serverApps.Get(i));
        if (!server)
        {
            continue;
        }

        for (uint32_t flowId : server->GetFlowIds())
        {
            auto& sample = samplesByFlowId[flowId];
            sample.flowId = flowId;
            sample.receivedPackets += server->GetReceivedByFlowId(flowId);
            sample.receivedBytes += server->GetReceivedBytesByFlowId(flowId);
        }
    }

    std::vector<EffectiveServiceFlowSample> samples;
    samples.reserve(samplesByFlowId.size());
    for (auto& [flowId, sample] : samplesByFlowId)
    {
        auto it = weightsByFlowId.find(flowId);
        sample.weight = (it != weightsByFlowId.end()) ? it->second : 1.0;
        sample.isCrossDomain = false;
        samples.push_back(sample);
    }
    return samples;
}

std::shared_ptr<IslTrace>
NetworkCapacityHelper::TrackIsl(const NetDeviceContainer& islDevices,
                                const Graph& graph,
                                const NodeContainer& satellites,
                                uint32_t orbitNum,
                                uint32_t orbitSat,
                                bool innerOrbitEnabled,
                                bool interOrbitEnabled,
                                double windowSeconds,
                                double simulationSeconds)
{
    auto trace = std::make_shared<IslTrace>();
    trace->windowSeconds = windowSeconds;
    trace->simulationSeconds = simulationSeconds;

    if (windowSeconds <= EPSILON || simulationSeconds <= EPSILON)
    {
        return trace;
    }

    const auto activeEdges = BuildActiveEdges(graph, satellites);
    const uint32_t windowCount =
        std::max(1u, static_cast<uint32_t>(std::ceil(simulationSeconds / windowSeconds)));
    uint32_t deviceIndex = 0;
    auto addTrackedLink = [&](uint32_t nodeIdA, uint32_t nodeIdB) {
        if (deviceIndex + 1 >= islDevices.GetN())
        {
            return;
        }

        Ptr<PointToPointNetDevice> a =
            DynamicCast<PointToPointNetDevice>(islDevices.Get(deviceIndex));
        Ptr<PointToPointNetDevice> b =
            DynamicCast<PointToPointNetDevice>(islDevices.Get(deviceIndex + 1));
        deviceIndex += 2;

        if (!a || !b)
        {
            return;
        }

        const auto edge = std::minmax(nodeIdA, nodeIdB);
        if (activeEdges.find(edge) == activeEdges.end())
        {
            return;
        }

        DataRateValue rateValue;
        double capacityBps = 0.0;
        if (a->GetAttributeFailSafe("DataRate", rateValue))
        {
            capacityBps = static_cast<double>(rateValue.Get().GetBitRate());
        }

        IslTraceLink link;
        link.linkId = static_cast<uint32_t>(trace->links.size());
        link.capacityBps = capacityBps;
        link.txBytes.assign(windowCount, 0);
        trace->links.push_back(link);

        const uint32_t linkId = link.linkId;
        a->TraceConnectWithoutContext("PhyTxEnd", MakeBoundCallback(&RecordTx, trace.get(), linkId));
        b->TraceConnectWithoutContext("PhyTxEnd", MakeBoundCallback(&RecordTx, trace.get(), linkId));
    };

    if (orbitNum == 0 || orbitSat == 0 || satellites.GetN() < orbitNum * orbitSat)
    {
        for (uint32_t i = 0; i + 1 < islDevices.GetN(); i += 2)
        {
            Ptr<PointToPointNetDevice> a = DynamicCast<PointToPointNetDevice>(islDevices.Get(i));
            Ptr<PointToPointNetDevice> b =
                DynamicCast<PointToPointNetDevice>(islDevices.Get(i + 1));
            if (!a || !b || !a->GetNode() || !b->GetNode())
            {
                continue;
            }

            const auto edge = std::minmax(a->GetNode()->GetId(), b->GetNode()->GetId());
            if (activeEdges.find(edge) == activeEdges.end())
            {
                continue;
            }

            DataRateValue rateValue;
            double capacityBps = 0.0;
            if (a->GetAttributeFailSafe("DataRate", rateValue))
            {
                capacityBps = static_cast<double>(rateValue.Get().GetBitRate());
            }

            IslTraceLink link;
            link.linkId = static_cast<uint32_t>(trace->links.size());
            link.capacityBps = capacityBps;
            link.txBytes.assign(windowCount, 0);
            trace->links.push_back(link);

            const uint32_t linkId = link.linkId;
            a->TraceConnectWithoutContext("PhyTxEnd", MakeBoundCallback(&RecordTx, trace.get(), linkId));
            b->TraceConnectWithoutContext("PhyTxEnd", MakeBoundCallback(&RecordTx, trace.get(), linkId));
        }
        return trace;
    }

    for (uint32_t orbit = 0; orbit < orbitNum; ++orbit)
    {
        for (uint32_t sat = 0; sat < orbitSat; ++sat)
        {
            const uint32_t srcIndex = orbit * orbitSat + sat;
            const uint32_t srcNodeId = satellites.Get(srcIndex)->GetId();

            if (innerOrbitEnabled)
            {
                const uint32_t dstIndex = orbit * orbitSat + (sat + 1) % orbitSat;
                addTrackedLink(srcNodeId, satellites.Get(dstIndex)->GetId());
            }

            if (interOrbitEnabled)
            {
                const uint32_t dstIndex = ((orbit + 1) % orbitNum) * orbitSat + sat;
                addTrackedLink(srcNodeId, satellites.Get(dstIndex)->GetId());
            }
        }
    }

    return trace;
}

LoadBalanceResult
NetworkCapacityHelper::Load(const IslTrace& trace, double threshold)
{
    std::vector<IslTrafficWindowSample> samples;
    samples.reserve(trace.links.size());

    for (const auto& link : trace.links)
    {
        IslTrafficWindowSample sample;
        sample.linkId = link.linkId;
        sample.capacityBps = link.capacityBps;
        sample.windowSeconds = trace.windowSeconds;
        sample.transmittedBytesByWindow = link.txBytes;
        samples.push_back(std::move(sample));
    }

    auto result = NetworkCapacityEvaluator::EvaluateLoadBalance(samples, threshold);
    std::sort(result.perLinkResults.begin(),
              result.perLinkResults.end(),
              [](const IslLinkLoadBalanceResult& lhs, const IslLinkLoadBalanceResult& rhs) {
                  return lhs.linkId < rhs.linkId;
              });
    return result;
}

void
NetworkCapacityHelper::PrintCap(const EffectiveServiceCapacityScopeResult& result)
{
    std::cout << std::fixed << std::setprecision(6);
    std::cout << "单域有效服务容量统计:" << std::endl;
    std::cout << "  windowSeconds: " << result.windowSeconds << std::endl;
    std::cout << "  lossRateThreshold: " << result.lossRateThreshold << std::endl;
    std::cout << "  evaluatedFlows: " << result.evaluatedFlowCount << std::endl;
    std::cout << "  qualifiedFlows: " << result.qualifiedFlowCount << std::endl;
    std::cout << "  networkPacketLossRate: " << result.networkPacketLossRate << std::endl;
    std::cout << "  thresholdExceeded: "
              << (result.networkLossThresholdExceeded ? "true" : "false") << std::endl;
    std::cout << "  effectiveServiceCapacity(bps): " << result.effectiveServiceCapacityBps
              << std::endl;
    std::cout << "  effectiveServiceCapacity(Mbps): "
              << result.effectiveServiceCapacityBps / 1e6 << std::endl;
    std::cout << "  weightedEffectiveServiceCapacity(bps): "
              << result.weightedEffectiveServiceCapacityBps << std::endl;
}

void
NetworkCapacityHelper::PrintLoad(const LoadBalanceResult& result)
{
    std::cout << std::fixed << std::setprecision(6);
    std::cout << "单域ISL负载均衡统计:" << std::endl;
    std::cout << "  threshold: " << result.threshold << std::endl;
    std::cout << "  samplingIntervalSeconds: " << result.samplingIntervalSeconds << std::endl;
    std::cout << "  simulationSeconds: " << result.simulationSeconds << std::endl;
    std::cout << "  totalLinks: " << result.totalLinks << std::endl;
    std::cout << "  totalCongestedSeconds: " << result.totalCongestedSeconds << std::endl;
    std::cout << "  congestionRatio: " << result.congestionRatio << std::endl;
    std::cout << "  congestionPercentage: " << result.congestionPercentage << std::endl;
    std::cout << "  balanceScore: " << result.balanceScore << std::endl;
}

std::string
NetworkCapacityHelper::SinglePath(const std::string& algo, uint32_t businessCount)
{
    return "Statistics_874/output/single_domain_network_capacity_" + algo + "_" +
           std::to_string(businessCount) + ".txt";
}

bool
NetworkCapacityHelper::WriteSingle(const std::string& algo,
                                   uint32_t businessCount,
                                   const EffectiveServiceCapacityScopeResult& cap,
                                   const LoadBalanceResult& load)
{
    return WriteReport(SinglePath(algo, businessCount), cap, load);
}

bool
NetworkCapacityHelper::WriteReport(const std::string& path,
                                   const EffectiveServiceCapacityScopeResult& cap,
                                   const LoadBalanceResult& load)
{
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open())
    {
        return false;
    }

    out << std::fixed << std::setprecision(6);
    out << "[effective_service_capacity]" << '\n';
    out << "windowSeconds: " << cap.windowSeconds << '\n';
    out << "lossRateThreshold: " << cap.lossRateThreshold << '\n';
    out << "evaluatedFlows: " << cap.evaluatedFlowCount << '\n';
    out << "qualifiedFlows: " << cap.qualifiedFlowCount << '\n';
    out << "offeredPackets: " << cap.offeredPackets << '\n';
    out << "successfulPackets: " << cap.successfulPackets << '\n';
    out << "offeredBytes: " << cap.offeredBytes << '\n';
    out << "successfulBytes: " << cap.successfulBytes << '\n';
    out << "qualifiedReceivedBytes: " << cap.qualifiedReceivedBytes << '\n';
    out << "networkPacketLossRate: " << cap.networkPacketLossRate << '\n';
    out << "networkLossThresholdExceeded: "
        << (cap.networkLossThresholdExceeded ? "true" : "false") << '\n';
    out << "effectiveServiceCapacityBps: " << cap.effectiveServiceCapacityBps << '\n';
    out << "effectiveServiceCapacityMbps: " << cap.effectiveServiceCapacityBps / 1e6 << '\n';
    out << "weightedEffectiveServiceCapacityBps: " << cap.weightedEffectiveServiceCapacityBps
        << '\n';
    out << '\n';
    out << "flowId sentPackets receivedPackets lostPackets sentBytes receivedBytes "
           "avgPacketSizeBytes packetLossRate throughputBps weight qualified"
        << '\n';

    for (const auto& flow : cap.flowResults)
    {
        out << flow.flowId << ' ' << flow.sentPackets << ' ' << flow.receivedPackets << ' '
            << flow.lostPackets << ' ' << flow.sentBytes << ' ' << flow.receivedBytes << ' '
            << flow.averagePacketSizeBytes << ' ' << flow.packetLossRate << ' '
            << flow.throughputBps << ' ' << flow.weight << ' '
            << (flow.qualified ? "true" : "false") << '\n';
    }

    out << '\n';
    out << "[isl_load_balance]" << '\n';
    out << "threshold: " << load.threshold << '\n';
    out << "samplingIntervalSeconds: " << load.samplingIntervalSeconds << '\n';
    out << "simulationSeconds: " << load.simulationSeconds << '\n';
    out << "totalLinks: " << load.totalLinks << '\n';
    out << "totalCongestedSeconds: " << load.totalCongestedSeconds << '\n';
    out << "congestionRatio: " << load.congestionRatio << '\n';
    out << "congestionPercentage: " << load.congestionPercentage << '\n';
    out << "balanceScore: " << load.balanceScore << '\n';
    out << '\n';
    out << "linkId capacityBps windowSeconds congestedWindowCount congestedSeconds "
           "congestedRatio peakUtilization averageUtilization"
        << '\n';

    for (const auto& link : load.perLinkResults)
    {
        out << link.linkId << ' ' << link.capacityBps << ' ' << link.windowSeconds << ' '
            << link.congestedWindowCount << ' ' << link.congestedSeconds << ' '
            << link.congestedRatio << ' ' << link.peakUtilization << ' '
            << link.averageUtilization << '\n';
    }

    return true;
}

} // namespace ns3
