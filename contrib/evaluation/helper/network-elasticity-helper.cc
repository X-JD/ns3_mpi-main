#include "network-elasticity-helper.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <utility>
#include <vector>

namespace ns3
{

namespace
{

std::vector<std::pair<uint32_t, double>>
RankNodes(const StructuralResilienceResult& result)
{
    std::vector<std::pair<uint32_t, double>> ranked(result.rawBetweennessByNode.begin(),
                                                    result.rawBetweennessByNode.end());
    std::sort(ranked.begin(),
              ranked.end(),
              [](const auto& lhs, const auto& rhs) {
                  if (lhs.second != rhs.second)
                  {
                      return lhs.second > rhs.second;
                  }
                  return lhs.first < rhs.first;
              });
    return ranked;
}

} // namespace

StructuralResilienceResult
NetworkElasticityHelper::Struct(const Graph& graph,
                                const NodeContainer& satellites,
                                double alpha,
                                double beta,
                                double gamma)
{
    std::vector<uint32_t> nodeIds;
    nodeIds.reserve(satellites.GetN());
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        nodeIds.push_back(satellites.Get(i)->GetId());
    }
    return NetworkElasticityEvaluator::Struct(graph, nodeIds, alpha, beta, gamma);
}

RecoveryRatioResult
NetworkElasticityHelper::Recover(double recoveredCapacityBps,
                                 double baselineCapacityBps,
                                 double faultProbability,
                                 double recoveryDelaySeconds,
                                 double observeWindowSeconds,
                                 double boundaryThreshold)
{
    return NetworkElasticityEvaluator::Recover(recoveredCapacityBps,
                                               baselineCapacityBps,
                                               faultProbability,
                                               recoveryDelaySeconds,
                                               observeWindowSeconds,
                                               boundaryThreshold);
}

void
NetworkElasticityHelper::PrintRecover(const RecoveryRatioResult& result)
{
    std::cout << std::fixed << std::setprecision(6);
    std::cout << "网络弹性统计:" << std::endl;
    std::cout << "  faultProbability: " << result.faultProbability << std::endl;
    std::cout << "  recoveryDelaySeconds: " << result.recoveryDelaySeconds << std::endl;
    std::cout << "  observeWindowSeconds: " << result.observeWindowSeconds << std::endl;
    std::cout << "  boundaryThreshold: " << result.boundaryThreshold << std::endl;
    std::cout << "  baselineCapacityBps: " << result.baselineCapacityBps << std::endl;
    std::cout << "  recoveredCapacityBps: " << result.recoveredCapacityBps << std::endl;
    std::cout << "  recoveryRatio: " << result.recoveryRatio << std::endl;
    std::cout << "  valid: " << (result.valid ? "true" : "false") << std::endl;
    std::cout << "  meetsBoundary: " << (result.meetsBoundary ? "true" : "false")
              << std::endl;
}

void
NetworkElasticityHelper::PrintStruct(const StructuralResilienceResult& result, uint32_t topK)
{
    const auto ranked = RankNodes(result);
    std::cout << std::fixed << std::setprecision(6);
    std::cout << "网络韧性统计:" << std::endl;
    std::cout << "  nodeCount: " << result.nodeCount << std::endl;
    std::cout << "  edgeCount: " << result.edgeCount << std::endl;
    std::cout << "  averageDegree: " << result.averageDegree << std::endl;
    std::cout << "  maxDegree: " << result.maxDegree << std::endl;
    std::cout << "  betweennessSum: " << result.betweennessSum << std::endl;
    std::cout << "  structuralEntropy: " << result.structuralEntropy << std::endl;
    std::cout << "  normalizedStructuralEntropy: " << result.normalizedStructuralEntropy
              << std::endl;
    std::cout << "  gamma: " << result.gamma << std::endl;
    std::cout << "  resilienceScore: " << result.resilienceScore << std::endl;
    std::cout << "  topBetweennessNodes:" << std::endl;

    const uint32_t limit = std::min<uint32_t>(topK, ranked.size());
    for (uint32_t i = 0; i < limit; ++i)
    {
        const uint32_t nodeId = ranked[i].first;
        std::cout << "    node=" << nodeId << " degree=" << result.degreeByNode.at(nodeId)
                  << " rawBC=" << ranked[i].second
                  << " p=" << result.normalizedBetweennessByNode.at(nodeId) << std::endl;
    }
}

std::string
NetworkElasticityHelper::SinglePath(const std::string& algo, uint32_t businessCount)
{
    return "Statistics_874/output/single_domain_network_elasticity_" + algo + "_" +
           std::to_string(businessCount) + ".txt";
}

bool
NetworkElasticityHelper::WriteSingle(const std::string& algo,
                                     uint32_t businessCount,
                                     const RecoveryRatioResult& recover,
                                     const StructuralResilienceResult& structure,
                                     uint32_t topK)
{
    return WriteReport(SinglePath(algo, businessCount), recover, structure, topK);
}

bool
NetworkElasticityHelper::WriteReport(const std::string& path,
                                     const RecoveryRatioResult& recover,
                                     const StructuralResilienceResult& structure,
                                     uint32_t topK)
{
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open())
    {
        return false;
    }

    const auto ranked = RankNodes(structure);
    out << std::fixed << std::setprecision(6);
    out << "[network_elasticity]" << '\n';
    out << "faultProbability: " << recover.faultProbability << '\n';
    out << "recoveryDelaySeconds: " << recover.recoveryDelaySeconds << '\n';
    out << "observeWindowSeconds: " << recover.observeWindowSeconds << '\n';
    out << "boundaryThreshold: " << recover.boundaryThreshold << '\n';
    out << "baselineCapacityBps: " << recover.baselineCapacityBps << '\n';
    out << "recoveredCapacityBps: " << recover.recoveredCapacityBps << '\n';
    out << "recoveryRatio: " << recover.recoveryRatio << '\n';
    out << "valid: " << (recover.valid ? "true" : "false") << '\n';
    out << "meetsBoundary: " << (recover.meetsBoundary ? "true" : "false") << '\n';
    out << '\n';

    out << "[network_resilience]" << '\n';
    out << "nodeCount: " << structure.nodeCount << '\n';
    out << "edgeCount: " << structure.edgeCount << '\n';
    out << "averageDegree: " << structure.averageDegree << '\n';
    out << "maxDegree: " << structure.maxDegree << '\n';
    out << "betweennessSum: " << structure.betweennessSum << '\n';
    out << "structuralEntropy: " << structure.structuralEntropy << '\n';
    out << "normalizedStructuralEntropy: " << structure.normalizedStructuralEntropy << '\n';
    out << "gamma: " << structure.gamma << '\n';
    out << "resilienceScore: " << structure.resilienceScore << '\n';
    out << '\n';
    out << "nodeId degree rawBC p" << '\n';

    const uint32_t limit = std::min<uint32_t>(topK, ranked.size());
    for (uint32_t i = 0; i < limit; ++i)
    {
        const uint32_t nodeId = ranked[i].first;
        out << nodeId << ' ' << structure.degreeByNode.at(nodeId) << ' ' << ranked[i].second
            << ' ' << structure.normalizedBetweennessByNode.at(nodeId) << '\n';
    }

    return true;
}

} // namespace ns3
