#ifndef NETWORK_CAPACITY_HELPER_H
#define NETWORK_CAPACITY_HELPER_H

#include "ns3/application-container.h"
#include "ns3/business-manager-helper.h"
#include "ns3/graph.h"
#include "ns3/network-capacity-evaluator.h"
#include "ns3/net-device-container.h"
#include "ns3/node-container.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ns3
{

struct IslTraceLink
{
    uint32_t linkId{0};
    double capacityBps{0.0};
    std::vector<uint64_t> txBytes;
};

struct IslTrace
{
    double windowSeconds{0.0};
    double simulationSeconds{0.0};
    std::vector<IslTraceLink> links;
};

class NetworkCapacityHelper
{
  public:
    static std::vector<EffectiveServiceFlowSample>
    CollectFlows(const ApplicationContainer& clientApps,
                 const ApplicationContainer& serverApps,
                 const std::vector<BusinessExt>& businesses);

    static std::shared_ptr<IslTrace>
    TrackIsl(const NetDeviceContainer& islDevices,
             const Graph& graph,
             const NodeContainer& satellites,
             uint32_t orbitNum,
             uint32_t orbitSat,
             bool innerOrbitEnabled,
             bool interOrbitEnabled,
             double windowSeconds,
             double simulationSeconds);

    static LoadBalanceResult
    Load(const IslTrace& trace, double threshold = 0.8);

    static void PrintCap(const EffectiveServiceCapacityScopeResult& result);
    static void PrintLoad(const LoadBalanceResult& result);

    static std::string SinglePath(const std::string& algo, uint32_t businessCount);

    static bool
    WriteSingle(const std::string& algo,
                uint32_t businessCount,
                const EffectiveServiceCapacityScopeResult& cap,
                const LoadBalanceResult& load);

    static bool
    WriteReport(const std::string& path,
                const EffectiveServiceCapacityScopeResult& cap,
                const LoadBalanceResult& load);
};

} // namespace ns3

#endif // NETWORK_CAPACITY_HELPER_H
