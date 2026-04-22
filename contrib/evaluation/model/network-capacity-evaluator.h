#ifndef NETWORK_CAPACITY_EVALUATOR_H
#define NETWORK_CAPACITY_EVALUATOR_H

#include <cstdint>
#include <string>
#include <vector>

namespace ns3
{

struct EffectiveServiceFlowSample
{
    uint32_t flowId{0};
    uint64_t sentPackets{0};
    uint64_t receivedPackets{0};
    uint64_t sentBytes{0};
    uint64_t receivedBytes{0};
    double weight{1.0};
    bool isCrossDomain{false};
};

struct EffectiveServiceFlowResult
{
    uint32_t flowId{0};
    uint64_t sentPackets{0};
    uint64_t receivedPackets{0};
    uint64_t lostPackets{0};
    uint64_t sentBytes{0};
    uint64_t receivedBytes{0};
    double averagePacketSizeBytes{0.0};
    double packetLossRate{0.0};
    double throughputBps{0.0};
    double weightedThroughputBps{0.0};
    double weight{1.0};
    bool isCrossDomain{false};
    bool qualified{false};
};

struct EffectiveServiceCapacityScopeResult
{
    std::string scopeName;
    double windowSeconds{0.0};
    double lossRateThreshold{0.01};
    uint32_t evaluatedFlowCount{0};
    uint32_t qualifiedFlowCount{0};
    uint64_t offeredPackets{0};
    uint64_t successfulPackets{0};
    uint64_t offeredBytes{0};
    uint64_t successfulBytes{0};
    uint64_t qualifiedReceivedBytes{0};
    double networkPacketLossRate{0.0};
    bool networkLossThresholdExceeded{false};
    double effectiveServiceCapacityBps{0.0};
    double weightedEffectiveServiceCapacityBps{0.0};
    std::vector<EffectiveServiceFlowResult> flowResults;
};

struct EffectiveServiceCapacitySummaryResult
{
    double windowSeconds{0.0};
    double lossRateThreshold{0.01};
    EffectiveServiceCapacityScopeResult singleDomain;
    EffectiveServiceCapacityScopeResult crossDomain;
};

struct IslTrafficWindowSample
{
    uint32_t linkId{0};
    double capacityBps{0.0};
    double windowSeconds{0.0};
    std::vector<uint64_t> transmittedBytesByWindow;
};

struct IslLinkLoadBalanceResult
{
    uint32_t linkId{0};
    double capacityBps{0.0};
    double windowSeconds{0.0};
    uint32_t congestedWindowCount{0};
    double congestedSeconds{0.0};
    double congestedRatio{0.0};
    double peakUtilization{0.0};
    double averageUtilization{0.0};
    std::vector<double> utilizationByWindow;
};

struct LoadBalanceResult
{
    double threshold{0.8};
    double samplingIntervalSeconds{0.0};
    double simulationSeconds{0.0};
    uint32_t totalLinks{0};
    double totalCongestedSeconds{0.0};
    double congestionRatio{0.0};
    double congestionPercentage{0.0};
    double balanceScore{1.0};
    std::vector<IslLinkLoadBalanceResult> perLinkResults;
};

class NetworkCapacityEvaluator
{
  public:
    static EffectiveServiceCapacityScopeResult
    EvaluateSingleDomain(const std::vector<EffectiveServiceFlowSample>& flowSamples,
                         double windowSeconds,
                         double lossRateThreshold = 0.01);

    static EffectiveServiceCapacityScopeResult
    EvaluateCrossDomain(const std::vector<EffectiveServiceFlowSample>& flowSamples,
                        double windowSeconds,
                        double lossRateThreshold = 0.01);

    static EffectiveServiceCapacitySummaryResult
    EvaluateAll(const std::vector<EffectiveServiceFlowSample>& flowSamples,
                double windowSeconds,
                double lossRateThreshold = 0.01);

    static LoadBalanceResult
    EvaluateLoadBalance(const std::vector<IslTrafficWindowSample>& linkSamples,
                        double threshold = 0.8);

  private:
    static EffectiveServiceCapacityScopeResult
    EvaluateFiltered(const std::vector<EffectiveServiceFlowSample>& flowSamples,
                     double windowSeconds,
                     double lossRateThreshold,
                     bool includeCrossDomain,
                     const std::string& scopeName);
};

} // namespace ns3

#endif // NETWORK_CAPACITY_EVALUATOR_H
