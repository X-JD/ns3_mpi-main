#ifndef USER_PARAMETER_H
#define USER_PARAMETER_H
#include "ns3/core-module.h"
#include <iostream>
#include <vector>
#include "ns3/vector.h"
using namespace ns3;

// 用户分布类型枚举
enum class UserDistributionType
{
    POISSON,
    UNIFORM,
    CUSTOM
};

// 用户通信参数
struct UserCommunication
{
    int uplink;     // 编码格式 [A, B]
    int downlink;
    float minElevation;
    float maxElevation;
    float interferenceGEO = 0.0f;
};

// 用户分布参数
struct UserDistribution
{
    UserDistributionType type;

    // type = poisson or custom
    std::vector<std::pair<int, double>> poissonCoordinates;
    std::vector<std::vector<double>> customCoordinates;

    // type = uniform
    int rangeMin = 0;
    int rangeMax = 0;
    double minLongitude = -180.0;
    double maxLongitude = 180.0;
    double minLatitude = -60.0;
    double maxLatitude = 60.0;
};

class UserConfig : public Object {
public:
    static TypeId GetTypeId();

    UserConfig() {}

    void LoadUserLocations(const std::string& filename);

    // 直接作为public成员的结构体
    UserCommunication communication;
    UserDistribution distribution;
    uint32_t totalUser = 0;                      // 用户总数
    std::vector<std::vector<double>> userPositions; // 保存所有用户的位置

    // 为了兼容性保留的getter/setter方法
    int GetUplink() const { return communication.uplink; }
    void SetUplink(int v) { communication.uplink = v; }

    int GetDownlink() const { return communication.downlink; }
    void SetDownlink(int v) { communication.downlink = v; }

    double GetMinElevation() const { return communication.minElevation; }
    void SetMinElevation(double v) { communication.minElevation = v; }

    double GetMaxElevation() const { return communication.maxElevation; }
    void SetMaxElevation(double v) { communication.maxElevation = v; }

    double GetInterferenceGEO() const { return communication.interferenceGEO; }
    void SetInterferenceGEO(double v) { communication.interferenceGEO = v; }

    int GetRangeMin() const { return distribution.rangeMin; }
    void SetRangeMin(int v) { distribution.rangeMin = v; }

    int GetRangeMax() const { return distribution.rangeMax; }
    void SetRangeMax(int v) { distribution.rangeMax = v; }

    double GetMinLongitude() const { return distribution.minLongitude; }
    void SetMinLongitude(double v) { distribution.minLongitude = v; }

    double GetMaxLongitude() const { return distribution.maxLongitude; }
    void SetMaxLongitude(double v) { distribution.maxLongitude = v; }

    double GetMinLatitude() const { return distribution.minLatitude; }
    void SetMinLatitude(double v) { distribution.minLatitude = v; }

    double GetMaxLatitude() const { return distribution.maxLatitude; }
    void SetMaxLatitude(double v) { distribution.maxLatitude = v; }

    uint32_t GetTotalUser() const { return totalUser; }
    void SetTotalUser(uint32_t v) { totalUser = v; }

private:
    // 移除原来的私有成员
    // std::string EncodePoissonCoordinates() const;
    // void DecodePoissonCoordinates(const std::string& jsonStr);
    // std::string EncodeCustomCoordinates() const;
    // void DecodeCustomCoordinates(const std::string& jsonStr);
};
#endif