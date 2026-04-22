#include "network-complexity-helper.h"

#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>

namespace ns3
{

SingleDomainCostEffectivenessResult
NetworkComplexityHelper::Single(const EffectiveServiceCapacityScopeResult& capacity,
                                const ConstellationConfig& constellation,
                                const GatewayConfig& gateway,
                                uint32_t feederBeamCount)
{
    SingleDomainCostEffectivenessInput input;
    input.effectiveServiceCapacityBps = capacity.effectiveServiceCapacityBps;
    input.satelliteCount = constellation.orbitNum * constellation.orbitSat;
    input.accessBeamCount = std::max(0, constellation.commParams.beamCount);
    // 现有配置文件没有区分接入波束上下行峰值，先按同一个 beamCapacity 处理。
    input.accessBeamUplinkBps = std::max(0, constellation.commParams.beamCapacity);
    input.accessBeamDownlinkBps = std::max(0, constellation.commParams.beamCapacity);
    // 现有单域脚本里未显式配置每星馈电波束数，这里保留为外部可调参数，默认按 1 处理。
    input.feederBeamCount = feederBeamCount;
    input.feederBeamUplinkBps = std::max(0, gateway.uplink);
    input.feederBeamDownlinkBps = std::max(0, gateway.downlink);
    return NetworkComplexityEvaluator::EvaluateSingle(input);
}

CrossDomainCostEffectivenessResult
NetworkComplexityHelper::Multi(const EffectiveServiceCapacityScopeResult& capacity,
                               const std::vector<int>& gatewayBandwidths)
{
    std::vector<CrossDomainGatewayCapacitySample> links;
    links.reserve(gatewayBandwidths.size());
    for (int bandwidth : gatewayBandwidths)
    {
        const double safeBandwidth = std::max(0, bandwidth);
        links.push_back({safeBandwidth, safeBandwidth});
    }
    return Multi(capacity, links);
}

CrossDomainCostEffectivenessResult
NetworkComplexityHelper::Multi(const EffectiveServiceCapacityScopeResult& capacity,
                               const std::vector<CrossDomainGatewayCapacitySample>& gatewayLinks)
{
    CrossDomainCostEffectivenessInput input;
    input.effectiveServiceCapacityBps = capacity.effectiveServiceCapacityBps;
    input.gatewayLinks = gatewayLinks;
    return NetworkComplexityEvaluator::EvaluateMulti(input);
}

void
NetworkComplexityHelper::PrintSingle(const SingleDomainCostEffectivenessResult& result)
{
    std::cout << std::fixed << std::setprecision(6);
    std::cout << "单域网络效费比统计:" << std::endl;
    std::cout << "  satelliteCount: " << result.satelliteCount << std::endl;
    std::cout << "  accessBeamCount: " << result.accessBeamCount << std::endl;
    std::cout << "  feederBeamCount: " << result.feederBeamCount << std::endl;
    std::cout << "  accessBeamEffectivePeakBps: " << result.accessBeamEffectivePeakBps
              << std::endl;
    std::cout << "  feederBeamEffectivePeakBps: " << result.feederBeamEffectivePeakBps
              << std::endl;
    std::cout << "  effectiveServiceCapacityBps: " << result.effectiveServiceCapacityBps
              << std::endl;
    std::cout << "  totalNetworkCapacityBps: " << result.totalNetworkCapacityBps << std::endl;
    std::cout << std::scientific << std::setprecision(6);
    std::cout << "  costEffectiveness: " << result.costEffectiveness << std::endl;
    std::cout << std::fixed << std::setprecision(6);
    std::cout << "  valid: " << (result.valid ? "true" : "false") << std::endl;
}

void
NetworkComplexityHelper::PrintMulti(const CrossDomainCostEffectivenessResult& result)
{
    std::cout << std::fixed << std::setprecision(6);
    std::cout << "跨域网络效费比统计:" << std::endl;
    std::cout << "  gatewayLinkCount: " << result.gatewayLinkCount << std::endl;
    std::cout << "  effectiveServiceCapacityBps: " << result.effectiveServiceCapacityBps
              << std::endl;
    std::cout << "  totalGatewayCapacityBps: " << result.totalGatewayCapacityBps << std::endl;
    std::cout << std::scientific << std::setprecision(6);
    std::cout << "  costEffectiveness: " << result.costEffectiveness << std::endl;
    std::cout << std::fixed << std::setprecision(6);
    std::cout << "  valid: " << (result.valid ? "true" : "false") << std::endl;
}

std::string
NetworkComplexityHelper::SinglePath(const std::string& algo, uint32_t businessCount)
{
    return "Statistics_874/output/single_domain_network_complexity_" + algo + "_" +
           std::to_string(businessCount) + ".txt";
}

bool
NetworkComplexityHelper::WriteSingle(const std::string& algo,
                                     uint32_t businessCount,
                                     const SingleDomainCostEffectivenessResult& result)
{
    return WriteReport(SinglePath(algo, businessCount), result);
}

bool
NetworkComplexityHelper::WriteReport(const std::string& path,
                                     const SingleDomainCostEffectivenessResult& result)
{
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open())
    {
        return false;
    }

    out << std::fixed << std::setprecision(6);
    out << "[single_domain_network_cost_effectiveness]" << '\n';
    out << "satelliteCount: " << result.satelliteCount << '\n';
    out << "accessBeamCount: " << result.accessBeamCount << '\n';
    out << "feederBeamCount: " << result.feederBeamCount << '\n';
    out << "accessBeamEffectivePeakBps: " << result.accessBeamEffectivePeakBps << '\n';
    out << "feederBeamEffectivePeakBps: " << result.feederBeamEffectivePeakBps << '\n';
    out << "effectiveServiceCapacityBps: " << result.effectiveServiceCapacityBps << '\n';
    out << "totalNetworkCapacityBps: " << result.totalNetworkCapacityBps << '\n';
    out << std::scientific << std::setprecision(6);
    out << "costEffectiveness: " << result.costEffectiveness << '\n';
    out << "valid: " << (result.valid ? "true" : "false") << '\n';
    return true;
}

} // namespace ns3
