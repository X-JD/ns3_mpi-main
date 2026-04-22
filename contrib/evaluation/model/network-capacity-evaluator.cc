#include "network-capacity-evaluator.h"

#include "ns3/log.h"

#include <algorithm>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("NetworkCapacityEvaluator");

namespace
{

constexpr double EPSILON = 1e-12;

double
SafeLossRate(uint64_t sentPackets, uint64_t receivedPackets)
{
    if (sentPackets == 0)
    {
        return 0.0;
    }

    const uint64_t clampedReceived = std::min(receivedPackets, sentPackets);
    const uint64_t lostPackets = sentPackets - clampedReceived;
    return static_cast<double>(lostPackets) / static_cast<double>(sentPackets);
}

double
BytesToUtilization(uint64_t transmittedBytes, double windowSeconds, double capacityBps)
{
    if (windowSeconds <= EPSILON || capacityBps <= EPSILON)
    {
        return 0.0;
    }
    return static_cast<double>(transmittedBytes) * 8.0 / (windowSeconds * capacityBps);
}

} // namespace

EffectiveServiceCapacityScopeResult
NetworkCapacityEvaluator::EvaluateSingleDomain(
    const std::vector<EffectiveServiceFlowSample>& flowSamples,
    double windowSeconds,
    double lossRateThreshold)
{
    return EvaluateFiltered(
        flowSamples, windowSeconds, lossRateThreshold, false, "single-domain");
}

EffectiveServiceCapacityScopeResult
NetworkCapacityEvaluator::EvaluateCrossDomain(
    const std::vector<EffectiveServiceFlowSample>& flowSamples,
    double windowSeconds,
    double lossRateThreshold)
{
    return EvaluateFiltered(
        flowSamples, windowSeconds, lossRateThreshold, true, "cross-domain");
}

EffectiveServiceCapacitySummaryResult
NetworkCapacityEvaluator::EvaluateAll(
    const std::vector<EffectiveServiceFlowSample>& flowSamples,
    double windowSeconds,
    double lossRateThreshold)
{
    EffectiveServiceCapacitySummaryResult summary;
    summary.windowSeconds = std::max(windowSeconds, 0.0);
    summary.lossRateThreshold = std::max(lossRateThreshold, 0.0);
    summary.singleDomain = EvaluateSingleDomain(flowSamples, windowSeconds, lossRateThreshold);
    summary.crossDomain = EvaluateCrossDomain(flowSamples, windowSeconds, lossRateThreshold);
    return summary;
}

EffectiveServiceCapacityScopeResult
NetworkCapacityEvaluator::EvaluateFiltered(
    const std::vector<EffectiveServiceFlowSample>& flowSamples,
    double windowSeconds,
    double lossRateThreshold,
    bool includeCrossDomain,
    const std::string& scopeName)
{
    EffectiveServiceCapacityScopeResult result;
    result.scopeName = scopeName;
    result.windowSeconds = std::max(windowSeconds, 0.0);
    result.lossRateThreshold = std::max(lossRateThreshold, 0.0);

    if (result.windowSeconds <= EPSILON)
    {
        NS_LOG_WARN("Window seconds is non-positive; returning zero capacity result.");
        return result;
    }

    for (const auto& sample : flowSamples)
    {
        if (sample.isCrossDomain != includeCrossDomain)
        {
            continue;
        }

        EffectiveServiceFlowResult flowResult;
        flowResult.flowId = sample.flowId;
        flowResult.sentPackets = sample.sentPackets;
        flowResult.receivedPackets = std::min(sample.receivedPackets, sample.sentPackets);
        flowResult.lostPackets = sample.sentPackets - flowResult.receivedPackets;
        flowResult.sentBytes = sample.sentBytes;
        flowResult.receivedBytes = sample.receivedBytes;
        flowResult.weight = std::max(sample.weight, 0.0);
        flowResult.isCrossDomain = sample.isCrossDomain;
        flowResult.packetLossRate =
            SafeLossRate(flowResult.sentPackets, flowResult.receivedPackets);
        flowResult.averagePacketSizeBytes =
            (flowResult.receivedPackets == 0)
                ? 0.0
                : static_cast<double>(flowResult.receivedBytes) /
                      static_cast<double>(flowResult.receivedPackets);
        flowResult.throughputBps =
            static_cast<double>(flowResult.receivedBytes) * 8.0 / result.windowSeconds;
        flowResult.weightedThroughputBps = flowResult.throughputBps * flowResult.weight;
        flowResult.qualified =
            (flowResult.sentPackets > 0) && (flowResult.packetLossRate < result.lossRateThreshold);

        result.evaluatedFlowCount++;
        result.offeredPackets += flowResult.sentPackets;
        result.successfulPackets += flowResult.receivedPackets;
        result.offeredBytes += flowResult.sentBytes;
        result.successfulBytes += flowResult.receivedBytes;

        if (flowResult.qualified)
        {
            result.qualifiedFlowCount++;
            result.qualifiedReceivedBytes += flowResult.receivedBytes;
            result.effectiveServiceCapacityBps += flowResult.throughputBps;
            result.weightedEffectiveServiceCapacityBps += flowResult.weightedThroughputBps;
        }

        result.flowResults.push_back(flowResult);
    }

    result.networkPacketLossRate = SafeLossRate(result.offeredPackets, result.successfulPackets);
    result.networkLossThresholdExceeded =
        result.networkPacketLossRate > result.lossRateThreshold;

    NS_LOG_INFO("Evaluated effective service capacity for " << result.scopeName << ", "
                << result.evaluatedFlowCount
                << " flows, qualified flows=" << result.qualifiedFlowCount
                << ", capacity=" << result.effectiveServiceCapacityBps << " bps");
    return result;
}

LoadBalanceResult
NetworkCapacityEvaluator::EvaluateLoadBalance(
    const std::vector<IslTrafficWindowSample>& linkSamples,
    double threshold)
{
    LoadBalanceResult result;
    result.threshold = std::max(threshold, 0.0);

    double totalObservedSeconds = 0.0;
    for (const auto& sample : linkSamples)
    {
        IslLinkLoadBalanceResult linkResult;
        linkResult.linkId = sample.linkId;
        linkResult.capacityBps = std::max(sample.capacityBps, 0.0);
        linkResult.windowSeconds = std::max(sample.windowSeconds, 0.0);

        if (linkResult.windowSeconds <= EPSILON || linkResult.capacityBps <= EPSILON)
        {
            result.perLinkResults.push_back(linkResult);
            continue;
        }

        double utilizationSum = 0.0;
        for (uint64_t bytes : sample.transmittedBytesByWindow)
        {
            const double utilization =
                BytesToUtilization(bytes, linkResult.windowSeconds, linkResult.capacityBps);
            linkResult.utilizationByWindow.push_back(utilization);
            utilizationSum += utilization;
            linkResult.peakUtilization = std::max(linkResult.peakUtilization, utilization);
            if (utilization > result.threshold)
            {
                linkResult.congestedWindowCount++;
                linkResult.congestedSeconds += linkResult.windowSeconds;
            }
        }

        if (!linkResult.utilizationByWindow.empty())
        {
            linkResult.averageUtilization =
                utilizationSum / static_cast<double>(linkResult.utilizationByWindow.size());
            linkResult.congestedRatio =
                static_cast<double>(linkResult.congestedWindowCount) /
                static_cast<double>(linkResult.utilizationByWindow.size());
        }

        result.totalCongestedSeconds += linkResult.congestedSeconds;
        totalObservedSeconds +=
            linkResult.windowSeconds * static_cast<double>(linkResult.utilizationByWindow.size());
        result.perLinkResults.push_back(linkResult);
    }

    result.totalLinks = result.perLinkResults.size();
    if (!result.perLinkResults.empty())
    {
        result.samplingIntervalSeconds = result.perLinkResults.front().windowSeconds;
    }

    if (result.totalLinks > 0 && totalObservedSeconds > EPSILON)
    {
        result.simulationSeconds = totalObservedSeconds / static_cast<double>(result.totalLinks);
        result.congestionRatio = result.totalCongestedSeconds / totalObservedSeconds;
        result.congestionPercentage = result.congestionRatio * 100.0;
        result.balanceScore = std::clamp(1.0 - result.congestionRatio, 0.0, 1.0);
    }

    NS_LOG_INFO("Evaluated load balance for " << result.totalLinks
                                              << " ISL links, congestion ratio="
                                              << result.congestionRatio);
    return result;
}

} // namespace ns3
