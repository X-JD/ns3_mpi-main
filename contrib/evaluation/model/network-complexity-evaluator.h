#ifndef NETWORK_COMPLEXITY_EVALUATOR_H
#define NETWORK_COMPLEXITY_EVALUATOR_H

#include <cstdint>
#include <string>
#include <vector>

namespace ns3
{

struct SingleDomainCostEffectivenessInput
{
    double effectiveServiceCapacityBps{0.0};
    uint32_t satelliteCount{0};
    uint32_t accessBeamCount{0};
    double accessBeamUplinkBps{0.0};
    double accessBeamDownlinkBps{0.0};
    uint32_t feederBeamCount{0};
    double feederBeamUplinkBps{0.0};
    double feederBeamDownlinkBps{0.0};
};

struct CrossDomainGatewayCapacitySample
{
    double uplinkBps{0.0};
    double downlinkBps{0.0};
};

struct CrossDomainCostEffectivenessInput
{
    double effectiveServiceCapacityBps{0.0};
    std::vector<CrossDomainGatewayCapacitySample> gatewayLinks;
};

struct SingleDomainCostEffectivenessResult
{
    std::string scopeName{"single-domain"};
    double effectiveServiceCapacityBps{0.0};
    uint32_t satelliteCount{0};
    uint32_t accessBeamCount{0};
    uint32_t feederBeamCount{0};
    double accessBeamEffectivePeakBps{0.0};
    double feederBeamEffectivePeakBps{0.0};
    double totalNetworkCapacityBps{0.0};
    double costEffectiveness{0.0};
    bool valid{false};
};

struct CrossDomainCostEffectivenessResult
{
    std::string scopeName{"cross-domain"};
    double effectiveServiceCapacityBps{0.0};
    uint32_t gatewayLinkCount{0};
    double totalGatewayCapacityBps{0.0};
    double costEffectiveness{0.0};
    bool valid{false};
};

struct NetworkComplexitySummaryResult
{
    SingleDomainCostEffectivenessResult singleDomain;
    CrossDomainCostEffectivenessResult crossDomain;
};

class NetworkComplexityEvaluator
{
  public:
    static SingleDomainCostEffectivenessResult
    EvaluateSingle(const SingleDomainCostEffectivenessInput& input);

    static CrossDomainCostEffectivenessResult
    EvaluateMulti(const CrossDomainCostEffectivenessInput& input);

    static NetworkComplexitySummaryResult
    EvaluateAll(const SingleDomainCostEffectivenessInput& singleInput,
                const CrossDomainCostEffectivenessInput& multiInput);
};

} // namespace ns3

#endif // NETWORK_COMPLEXITY_EVALUATOR_H
