#ifndef NETWORK_ELASTICITY_HELPER_H
#define NETWORK_ELASTICITY_HELPER_H

#include "ns3/graph.h"
#include "ns3/network-elasticity-evaluator.h"
#include "ns3/node-container.h"

#include <cstdint>
#include <string>

namespace ns3
{

class NetworkElasticityHelper
{
  public:
    static StructuralResilienceResult
    Struct(const Graph& graph,
           const NodeContainer& satellites,
           double alpha = 1.0,
           double beta = 1.0,
           double gamma = 0.0);

    static RecoveryRatioResult
    Recover(double recoveredCapacityBps,
            double baselineCapacityBps,
            double faultProbability = 0.0,
            double recoveryDelaySeconds = 60.0,
            double observeWindowSeconds = 10.0,
            double boundaryThreshold = -1.0);

    static void PrintRecover(const RecoveryRatioResult& result);
    static void PrintStruct(const StructuralResilienceResult& result, uint32_t topK = 10);

    static std::string SinglePath(const std::string& algo, uint32_t businessCount);

    static bool
    WriteSingle(const std::string& algo,
                uint32_t businessCount,
                const RecoveryRatioResult& recover,
                const StructuralResilienceResult& structure,
                uint32_t topK = 10);

    static bool
    WriteReport(const std::string& path,
                const RecoveryRatioResult& recover,
                const StructuralResilienceResult& structure,
                uint32_t topK = 10);
};

} // namespace ns3

#endif // NETWORK_ELASTICITY_HELPER_H
