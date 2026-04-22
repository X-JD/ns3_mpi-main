#ifndef NETWORK_COMPLEXITY_HELPER_H
#define NETWORK_COMPLEXITY_HELPER_H

#include "ns3/gateway-parameter.h"
#include "ns3/network-capacity-evaluator.h"
#include "ns3/network-complexity-evaluator.h"
#include "ns3/topology-parameter.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ns3
{

class NetworkComplexityHelper
{
  public:
    static SingleDomainCostEffectivenessResult
    Single(const EffectiveServiceCapacityScopeResult& capacity,
           const ConstellationConfig& constellation,
           const GatewayConfig& gateway,
           uint32_t feederBeamCount = 1);

    static CrossDomainCostEffectivenessResult
    Multi(const EffectiveServiceCapacityScopeResult& capacity,
          const std::vector<int>& gatewayBandwidths);

    static CrossDomainCostEffectivenessResult
    Multi(const EffectiveServiceCapacityScopeResult& capacity,
          const std::vector<CrossDomainGatewayCapacitySample>& gatewayLinks);

    static void PrintSingle(const SingleDomainCostEffectivenessResult& result);
    static void PrintMulti(const CrossDomainCostEffectivenessResult& result);

    static std::string SinglePath(const std::string& algo, uint32_t businessCount);

    static bool
    WriteSingle(const std::string& algo,
                uint32_t businessCount,
                const SingleDomainCostEffectivenessResult& result);

    static bool
    WriteReport(const std::string& path, const SingleDomainCostEffectivenessResult& result);
};

} // namespace ns3

#endif // NETWORK_COMPLEXITY_HELPER_H
