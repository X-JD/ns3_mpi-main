#ifndef TOPOLOGY_PARAMETER_H
#define TOPOLOGY_PARAMETER_H

#include "ns3/core-module.h"
#include <iostream>
using namespace ns3;
// 星座通信参数结构体
struct CommunicationParameters {
    float minElevation;   // 最小仰角（°）
    int beamCount;        // 波束数量
    long islRate;          // 星间链路速率（bps）
    int beamCapacity;     // 波束容量（bps）
};

// 跨域网关结构体
struct CrossDomainGateway {
    std::vector<int> positions;                  // 每项为一个卫星ID
    std::vector<int> bandwidths;                 // 每个卫星的带宽（bps）
};

class ConstellationConfig : public Object {
public:
    static TypeId GetTypeId();

    ConstellationConfig() {}

    // 加载 JSON
    void LoadFromFile(const std::string& filename);

    // 直接作为public成员变量
    std::string domainName;                      // 星座域名，如 "leo"
    std::string tle;                             // TLE文件
    CommunicationParameters commParams;          // 通信参数
    CrossDomainGateway crossGateway;             // 跨域网关
    uint32_t orbitNum;                           // 轨道数
    uint32_t orbitSat;                           // 每轨卫星数
    uint32_t phaseFactor;                        // 轨道相位参数
    bool ISL_Inner_Orbit;                        // 是否有同轨道面星间链路
    bool ISL_Inter_Orbit;                        // 是否有跨轨道面星间链路
    uint32_t interOrbitLinkCount = 3;            // DGM跨轨道面每轨参与通信的卫星数量

    // 为了兼容性保留的getter/setter方法
    std::string GetDomainName() const { return domainName; }
    void SetDomainName(const std::string& v) { domainName = v; }

    std::string GetTleFile() const { return tle; }
    void SetTleFile(const std::string& v) { tle = v; }

    double GetMinElevation() const { return commParams.minElevation; }
    void SetMinElevation(double v) { commParams.minElevation = v; }

    int GetBeamCount() const { return commParams.beamCount; }
    void SetBeamCount(int v) { commParams.beamCount = v; }

    int GetIslRate() const { return commParams.islRate; }
    void SetIslRate(int v) { commParams.islRate = v; }

    int GetBeamCapacity() const { return commParams.beamCapacity; }
    void SetBeamCapacity(int v) { commParams.beamCapacity = v; }

    uint32_t GetOrbitNum() const { return orbitNum; }
    void SetOrbitNum(uint32_t v) { orbitNum = v; }

    uint32_t GetOrbitSat() const { return orbitSat; }
    void SetOrbitSat(uint32_t v) { orbitSat = v; }

    uint32_t GetPhaseFactor() const { return phaseFactor; }
    void SetPhaseFactor(uint32_t v) { phaseFactor = v; }

    bool GetISL_Inner_Orbit() const { return ISL_Inner_Orbit; }
    void SetISL_Inner_Orbit(bool v) { ISL_Inner_Orbit = v; }

    bool GetISL_Inter_Orbit() const { return ISL_Inter_Orbit; }
    void SetISL_Inter_Orbit(bool v) { ISL_Inter_Orbit = v; }

    uint32_t GetInterOrbitLinkCount() const { return interOrbitLinkCount; }
    void SetInterOrbitLinkCount(uint32_t v) { interOrbitLinkCount = v; }

private:
    // 移除原来的私有成员
};


#endif
