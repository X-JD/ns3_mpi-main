#ifndef GATEWAY_PARAMETER_H
#define GATEWAY_PARAMETER_H

#include "ns3/core-module.h"
#include <iostream>
#include <vector>
#include <string>

using namespace ns3;

// 三维坐标结构体
struct Coordinate3D {
    double lon;    // 经度 [-180, 180]
    double lat;    // 纬度 [-90, 90]
    double height; // 高度 ≥ 0 (单位：米)
};

// 信关站参数结构体
struct Gateway {
    std::vector<Coordinate3D> coordinates;   // 站点坐标
    int uplink;       // 上行速率 (bps)
    int downlink;     // 下行速率
    float minElevation;  // 最小仰角 (°)
    float maxElevation;  // 最大仰角 (°)
};

class GatewayConfig : public Object {
public:
    static TypeId GetTypeId();

    GatewayConfig() {}

    void LoadFromFile(const std::string& filename);

    // 直接作为public成员变量
    std::vector<Coordinate3D> coordinates;       // 站点坐标
    int uplink;                                  // 上行速率 (bps)
    int downlink;                                // 下行速率 (bps)
    float minElevation;                          // 最小仰角 (°)
    float maxElevation;                          // 最大仰角 (°)

    // 为了兼容性保留的getter/setter方法
    int GetUplink() const { return uplink; }
    void SetUplink(int v) { uplink = v; }

    int GetDownlink() const { return downlink; }
    void SetDownlink(int v) { downlink = v; }

    double GetMinElevation() const { return minElevation; }
    void SetMinElevation(double v) { minElevation = v; }

    double GetMaxElevation() const { return maxElevation; }
    void SetMaxElevation(double v) { maxElevation = v; }

private:
    std::string EncodeCoordinates() const;
    void DecodeCoordinates(const std::string& str);
};


#endif // GATEWAY_PARAMETER_H
