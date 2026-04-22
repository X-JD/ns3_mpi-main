#ifndef NS3_MANAGER_INTERFACE_H
#define NS3_MANAGER_INTERFACE_H

#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include "ns3/simulator-parameter-module.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ns3
{

class MultiDomainInterface
{
  public:
    MultiDomainInterface() = default;

    bool ExportInitialization(
        const std::vector<ConstellationConfig>& constellations,
        const std::vector<NodeContainer>& constellationSatellites,
        const std::string& outputPath);

    bool ExportInitializationJson(
        const std::vector<ConstellationConfig>& constellations,
        const std::vector<NodeContainer>& constellationSatellites,
        const std::string& outputPath);

    bool InitializeTimeStream(const std::string& outputPath);
    bool InitializeTimeStreamJson(const std::string& outputPath);

    bool PublishSimulationTime(Time now);
    bool PublishSimulationTimeJson(Time now);

    // 占位接口：链路负载（本版本不实现具体内容）
    void ExportLinkLoadSnapshot();

    // 占位接口：业务信息（本版本不实现具体内容）
    void ExportBusinessSnapshot();

  private:
    std::string m_timeStreamPath;
    bool m_timeStreamInitialized = false;
    std::string m_timeStreamJsonPath;
    bool m_timeStreamJsonInitialized = false;
};

} // namespace ns3

#endif // NS3_MANAGER_INTERFACE_H
