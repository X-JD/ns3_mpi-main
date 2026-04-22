#ifndef NETWORK_ELASTICITY_EVALUATOR_H
#define NETWORK_ELASTICITY_EVALUATOR_H

#include "ns3/graph.h"

#include <cstdint>
#include <map>
#include <vector>

namespace ns3
{

struct RecoveryRatioResult
{
    double faultProbability{0.0};
    double recoveryDelaySeconds{60.0};
    double observeWindowSeconds{10.0};
    double boundaryThreshold{0.9};
    double baselineCapacityBps{0.0};
    double recoveredCapacityBps{0.0};
    double recoveryRatio{0.0};
    bool valid{false};
    bool meetsBoundary{false};
};

struct StructuralResilienceResult
{
    std::size_t nodeCount{0};
    std::size_t edgeCount{0};
    double alpha{1.0};
    double beta{1.0};
    double gamma{0.0};
    double averageDegree{0.0};
    uint32_t maxDegree{0};
    double betweennessSum{0.0};
    double structuralEntropy{0.0};
    double normalizedStructuralEntropy{0.0};
    double resilienceScore{0.0};
    std::map<uint32_t, uint32_t> degreeByNode;
    std::map<uint32_t, double> rawBetweennessByNode;
    std::map<uint32_t, double> normalizedBetweennessByNode;
};

class NetworkElasticityEvaluator
{
  public:
    static RecoveryRatioResult
    Recover(double recoveredCapacityBps,
            double baselineCapacityBps,
            double faultProbability = 0.0,
            double recoveryDelaySeconds = 60.0,
            double observeWindowSeconds = 10.0,
            double boundaryThreshold = -1.0);

    static StructuralResilienceResult
    Struct(const Graph& graph,
           const std::vector<uint32_t>& nodeIds,
           double alpha = 1.0,
           double beta = 1.0,
           double gamma = 0.0);
};

} // namespace ns3

#endif // NETWORK_ELASTICITY_EVALUATOR_H
