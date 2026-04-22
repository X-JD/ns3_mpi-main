#ifndef NETWORK_RESILIENCE_EVALUATOR_H
#define NETWORK_RESILIENCE_EVALUATOR_H

#include "network-elasticity-evaluator.h"

namespace ns3
{

using NetworkResilienceResult = StructuralResilienceResult;

class NetworkResilienceEvaluator
{
  public:
    static NetworkResilienceResult
    Evaluate(const Graph& graph,
             const std::vector<uint32_t>& nodeIds,
             double alpha = 1.0,
             double beta = 1.0,
             double gamma = 0.0)
    {
        return NetworkElasticityEvaluator::Struct(graph, nodeIds, alpha, beta, gamma);
    }
};

} // namespace ns3

#endif // NETWORK_RESILIENCE_EVALUATOR_H
