#include "network-complexity-evaluator.h"

#include "ns3/log.h"

#include <algorithm>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("NetworkComplexityEvaluator");

namespace
{

constexpr double EPSILON = 1e-12;

double
SafeRatio(double numerator, double denominator)
{
    if (denominator <= EPSILON)
    {
        return 0.0;
    }
    return numerator / denominator;
}

} // namespace

SingleDomainCostEffectivenessResult
NetworkComplexityEvaluator::EvaluateSingle(const SingleDomainCostEffectivenessInput& input)
{
    SingleDomainCostEffectivenessResult result;
    result.effectiveServiceCapacityBps = std::max(input.effectiveServiceCapacityBps, 0.0);
    result.satelliteCount = input.satelliteCount;
    result.accessBeamCount = input.accessBeamCount;
    result.feederBeamCount = input.feederBeamCount;
    result.accessBeamEffectivePeakBps =
        std::max(0.0, std::min(input.accessBeamUplinkBps, input.accessBeamDownlinkBps));
    result.feederBeamEffectivePeakBps =
        std::max(0.0, std::min(input.feederBeamUplinkBps, input.feederBeamDownlinkBps));

    result.totalNetworkCapacityBps =
        static_cast<double>(result.satelliteCount) *
        (static_cast<double>(result.accessBeamCount) * result.accessBeamEffectivePeakBps +
         static_cast<double>(result.feederBeamCount) * result.feederBeamEffectivePeakBps);

    if (result.totalNetworkCapacityBps > EPSILON)
    {
        result.valid = true;
        result.costEffectiveness =
            SafeRatio(result.effectiveServiceCapacityBps, result.totalNetworkCapacityBps);
    }

    NS_LOG_INFO("Evaluated single-domain cost effectiveness, capacity="
                << result.effectiveServiceCapacityBps << " total="
                << result.totalNetworkCapacityBps << " eta=" << result.costEffectiveness);
    return result;
}

CrossDomainCostEffectivenessResult
NetworkComplexityEvaluator::EvaluateMulti(const CrossDomainCostEffectivenessInput& input)
{
    CrossDomainCostEffectivenessResult result;
    result.effectiveServiceCapacityBps = std::max(input.effectiveServiceCapacityBps, 0.0);
    result.gatewayLinkCount = static_cast<uint32_t>(input.gatewayLinks.size());

    for (const auto& sample : input.gatewayLinks)
    {
        result.totalGatewayCapacityBps += std::max(0.0, std::min(sample.uplinkBps, sample.downlinkBps));
    }

    if (result.totalGatewayCapacityBps > EPSILON)
    {
        result.valid = true;
        result.costEffectiveness =
            SafeRatio(result.effectiveServiceCapacityBps, result.totalGatewayCapacityBps);
    }

    NS_LOG_INFO("Evaluated cross-domain cost effectiveness, capacity="
                << result.effectiveServiceCapacityBps << " total="
                << result.totalGatewayCapacityBps << " eta=" << result.costEffectiveness);
    return result;
}

NetworkComplexitySummaryResult
NetworkComplexityEvaluator::EvaluateAll(const SingleDomainCostEffectivenessInput& singleInput,
                                        const CrossDomainCostEffectivenessInput& multiInput)
{
    NetworkComplexitySummaryResult result;
    result.singleDomain = EvaluateSingle(singleInput);
    result.crossDomain = EvaluateMulti(multiInput);
    return result;
}

} // namespace ns3
