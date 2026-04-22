#include "network-elasticity-evaluator.h"

#include "ns3/log.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <set>
#include <unordered_map>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("NetworkElasticityEvaluator");

namespace
{

constexpr double EPSILON = 1e-12;

struct LocalEdge
{
    uint32_t to;
    double weight;
};

struct QueueState
{
    double distance;
    uint32_t node;

    bool operator>(const QueueState& other) const
    {
        return distance > other.distance;
    }
};

struct InducedTopology
{
    std::vector<uint32_t> nodeIds;
    std::vector<std::vector<LocalEdge>> adjacency;
    std::vector<uint32_t> degrees;
    std::size_t edgeCount{0};
};

InducedTopology
BuildInducedTopology(const Graph& graph, const std::vector<uint32_t>& nodeIds)
{
    InducedTopology topology;
    topology.nodeIds = nodeIds;
    topology.adjacency.resize(nodeIds.size());
    topology.degrees.resize(nodeIds.size(), 0);

    std::unordered_map<uint32_t, uint32_t> indexByNode;
    indexByNode.reserve(nodeIds.size());
    for (uint32_t i = 0; i < nodeIds.size(); ++i)
    {
        indexByNode[nodeIds[i]] = i;
    }

    std::map<std::pair<uint32_t, uint32_t>, double> undirectedEdges;
    for (uint32_t uNodeId : nodeIds)
    {
        if (uNodeId >= static_cast<uint32_t>(graph.size()))
        {
            continue;
        }

        for (const auto& [vNodeIdInt, weight] : graph.getNeighbors(static_cast<int>(uNodeId)))
        {
            if (vNodeIdInt < 0)
            {
                continue;
            }

            const uint32_t vNodeId = static_cast<uint32_t>(vNodeIdInt);
            if (uNodeId == vNodeId)
            {
                continue;
            }

            const auto it = indexByNode.find(vNodeId);
            if (it == indexByNode.end())
            {
                continue;
            }

            const auto key = std::minmax(uNodeId, vNodeId);
            auto existing = undirectedEdges.find(key);
            if (existing == undirectedEdges.end() || weight < existing->second)
            {
                undirectedEdges[key] = weight;
            }
        }
    }

    for (const auto& [key, weight] : undirectedEdges)
    {
        const uint32_t u = indexByNode.at(key.first);
        const uint32_t v = indexByNode.at(key.second);
        topology.adjacency[u].push_back({v, weight});
        topology.adjacency[v].push_back({u, weight});
        topology.degrees[u]++;
        topology.degrees[v]++;
    }

    topology.edgeCount = undirectedEdges.size();
    return topology;
}

std::vector<double>
ComputeWeightedBetweenness(const InducedTopology& topology)
{
    const std::size_t n = topology.nodeIds.size();
    std::vector<double> centrality(n, 0.0);

    for (std::size_t source = 0; source < n; ++source)
    {
        std::vector<std::vector<uint32_t>> predecessors(n);
        std::vector<double> sigma(n, 0.0);
        std::vector<double> distance(n, std::numeric_limits<double>::infinity());
        std::vector<uint32_t> stack;
        stack.reserve(n);

        sigma[source] = 1.0;
        distance[source] = 0.0;

        std::priority_queue<QueueState, std::vector<QueueState>, std::greater<QueueState>> queue;
        queue.push({0.0, static_cast<uint32_t>(source)});

        while (!queue.empty())
        {
            const QueueState current = queue.top();
            queue.pop();

            if (current.distance > distance[current.node] + EPSILON)
            {
                continue;
            }

            stack.push_back(current.node);

            for (const auto& edge : topology.adjacency[current.node])
            {
                const double candidateDistance = distance[current.node] + edge.weight;
                if (candidateDistance + EPSILON < distance[edge.to])
                {
                    distance[edge.to] = candidateDistance;
                    sigma[edge.to] = sigma[current.node];
                    predecessors[edge.to].clear();
                    predecessors[edge.to].push_back(current.node);
                    queue.push({candidateDistance, edge.to});
                }
                else if (std::fabs(candidateDistance - distance[edge.to]) <= EPSILON)
                {
                    sigma[edge.to] += sigma[current.node];
                    predecessors[edge.to].push_back(current.node);
                }
            }
        }

        std::vector<double> dependency(n, 0.0);
        while (!stack.empty())
        {
            const uint32_t w = stack.back();
            stack.pop_back();

            for (uint32_t v : predecessors[w])
            {
                if (sigma[w] <= EPSILON)
                {
                    continue;
                }
                dependency[v] += (sigma[v] / sigma[w]) * (1.0 + dependency[w]);
            }

            if (w != source)
            {
                centrality[w] += dependency[w];
            }
        }
    }

    for (double& value : centrality)
    {
        value /= 2.0;
    }
    return centrality;
}

double
ComputeEntropy(const std::vector<double>& probabilities)
{
    double entropy = 0.0;
    for (double p : probabilities)
    {
        if (p <= EPSILON)
        {
            continue;
        }
        entropy -= p * std::log(p);
    }
    return entropy;
}

} // namespace

RecoveryRatioResult
NetworkElasticityEvaluator::Recover(double recoveredCapacityBps,
                                    double baselineCapacityBps,
                                    double faultProbability,
                                    double recoveryDelaySeconds,
                                    double observeWindowSeconds,
                                    double boundaryThreshold)
{
    RecoveryRatioResult result;
    result.faultProbability = std::max(faultProbability, 0.0);
    result.recoveryDelaySeconds = std::max(recoveryDelaySeconds, 0.0);
    result.observeWindowSeconds = std::max(observeWindowSeconds, 0.0);
    result.baselineCapacityBps = std::max(baselineCapacityBps, 0.0);
    result.recoveredCapacityBps = std::max(recoveredCapacityBps, 0.0);
    result.boundaryThreshold = (boundaryThreshold >= 0.0)
                                   ? boundaryThreshold
                                   : std::max(0.0, (1.0 - result.faultProbability) * 0.9);

    if (result.baselineCapacityBps > EPSILON)
    {
        result.valid = true;
        result.recoveryRatio = result.recoveredCapacityBps / result.baselineCapacityBps;
        result.meetsBoundary = result.recoveryRatio >= result.boundaryThreshold;
    }

    NS_LOG_INFO("Recovery ratio evaluated, recovered=" << result.recoveredCapacityBps
                                                       << " bps baseline="
                                                       << result.baselineCapacityBps
                                                       << " bps ratio="
                                                       << result.recoveryRatio);
    return result;
}

StructuralResilienceResult
NetworkElasticityEvaluator::Struct(const Graph& graph,
                                   const std::vector<uint32_t>& nodeIds,
                                   double alpha,
                                   double beta,
                                   double gamma)
{
    StructuralResilienceResult result;
    result.alpha = alpha;
    result.beta = beta;

    if (nodeIds.empty())
    {
        return result;
    }

    const InducedTopology topology = BuildInducedTopology(graph, nodeIds);
    result.nodeCount = topology.nodeIds.size();
    result.edgeCount = topology.edgeCount;

    const std::vector<double> rawBetweenness = ComputeWeightedBetweenness(topology);
    double betweennessSum = 0.0;
    double degreeSum = 0.0;

    for (std::size_t i = 0; i < topology.nodeIds.size(); ++i)
    {
        const uint32_t nodeId = topology.nodeIds[i];
        const uint32_t degree = topology.degrees[i];
        result.degreeByNode[nodeId] = degree;
        result.rawBetweennessByNode[nodeId] = rawBetweenness[i];
        result.maxDegree = std::max(result.maxDegree, degree);
        degreeSum += degree;
        betweennessSum += rawBetweenness[i];
    }

    result.betweennessSum = betweennessSum;
    result.averageDegree =
        topology.nodeIds.empty() ? 0.0 : degreeSum / static_cast<double>(topology.nodeIds.size());

    std::vector<double> normalizedDistribution;
    normalizedDistribution.reserve(topology.nodeIds.size());

    if (betweennessSum <= EPSILON)
    {
        const double uniform = 1.0 / static_cast<double>(topology.nodeIds.size());
        for (uint32_t nodeId : topology.nodeIds)
        {
            result.normalizedBetweennessByNode[nodeId] = uniform;
            normalizedDistribution.push_back(uniform);
        }
    }
    else
    {
        for (std::size_t i = 0; i < topology.nodeIds.size(); ++i)
        {
            const uint32_t nodeId = topology.nodeIds[i];
            const double normalized = rawBetweenness[i] / betweennessSum;
            result.normalizedBetweennessByNode[nodeId] = normalized;
            normalizedDistribution.push_back(normalized);
        }
    }

    result.structuralEntropy = ComputeEntropy(normalizedDistribution);
    if (topology.nodeIds.size() <= 1)
    {
        result.normalizedStructuralEntropy = 1.0;
    }
    else
    {
        result.normalizedStructuralEntropy =
            result.structuralEntropy / std::log(static_cast<double>(topology.nodeIds.size()));
    }

    result.normalizedStructuralEntropy =
        std::clamp(result.normalizedStructuralEntropy, 0.0, 1.0);

    result.gamma = (gamma > EPSILON) ? gamma : static_cast<double>(result.maxDegree);

    double normalizedDegree = 0.0;
    if (result.gamma > EPSILON)
    {
        normalizedDegree = std::clamp(result.averageDegree / result.gamma, 0.0, 1.0);
    }

    result.resilienceScore = std::pow(result.normalizedStructuralEntropy, result.alpha) *
                             std::pow(normalizedDegree, result.beta);
    result.resilienceScore = std::clamp(result.resilienceScore, 0.0, 1.0);

    NS_LOG_INFO("Structural resilience evaluated on " << result.nodeCount << " nodes, score="
                                                      << result.resilienceScore);
    return result;
}

} // namespace ns3
