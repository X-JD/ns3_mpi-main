#ifndef SATELLITE_POSITION_MOBILITY_MODEL_H
#define SATELLITE_POSITION_MOBILITY_MODEL_H

#include "julian-date.h"
#include "satellite-position-helper.h"
#include "satellite.h"

#include "ns3/mobility-model.h"
#include "ns3/ptr.h"
#include "ns3/type-id.h"

#include <string>

namespace ns3
{
class SatellitePositionMobilityModel : public MobilityModel
{
  public:
    /**
     * @brief 获取type Id
     * @return TypeId对象
     */
    static TypeId GetTypeId(void);

    /**
     * @brief 默认构造函数
     */
    SatellitePositionMobilityModel(void);
    /**
     * @brief 默认析构函数
     */
    virtual ~SatellitePositionMobilityModel(void);

    /**
     * @brief 用一颗卫星来设置底层的卫星对象
     * @param sat 用来设置的卫星的智能指针
     */
    void SetSatellite(Ptr<Satellite> sat);

    /**
     * @brief 用一个时间来设置仿真开始时间
     * @param t 用来设置开始仿真时间的JulianDate对象
     */
    void SetStartTime(const JulianDate& t);

    /**
     * @brief 卫星是否已设置
     * @return 卫星是(1)否(0)已设置
     */
    bool IsInitialized(void) const;

    /**
     * @brief 获取底层的卫星
     * @return 底层卫星对象的智能指针
     */
    Ptr<Satellite> GetSatellite(void) const;

    /**
     * @brief 获取仿真开始时间
     * @return 代表仿真开始时间的JulianDate对象
     */
    JulianDate GetStartTime(void) const;

    // 获取卫星的其他基本信息(来自TLE)
    /**
     * @brief 获取卫星名称
     * @return 卫星名称，若未设置卫星则返回空字符串
     */
    std::string GetSatelliteName(void) const;
    /**
     * @brief 获取卫星的TLE信息
     * @return std::pair的形式返回卫星的两行TLE参数，未初始化则返回空字符串pair
     */
    std::pair<std::string, std::string> GetSatelliteTleInfo(void) const;
    /**
     * @brief 获取卫星编号
     * @return 卫星编号，若未设置卫星则返回-1
     */
    int32_t GetSatelliteNumber(void) const;
    /**
     * @brief 获取卫星的TLE纪元时间
     * @return JulianDate类型的卫星的TLE纪元时间，未初始化则返回一个缺省值
     */
    JulianDate GetSatelliteTleEpoch(void) const;
    /**
     * @brief 获取卫星的轨道倾角
     * @return 卫星的轨道倾角 (单位 rad)
     */
    double GetSatelliteInclination(void) const;
    /**
     * @brief 获取卫星的升交点赤经
     * @return 卫星的升交点赤经 (单位 rad)
     */
    double GetSatelliteRAAN(void) const;
    /**
     * @brief 获取卫星的轨道偏心率
     * @return 卫星的轨道偏心率 (0 <= e < 1)
     */
    double GetSatelliteEccentricity(void) const;
    /**
     * @brief 获取卫星的近地点幅角
     * @return 卫星的近地点幅角 (单位 rad)
     */
    double GetSatelliteArgumentOfPerigee(void) const;
    /**
     * @brief 获取卫星的平近点角
     * @return 卫星的平近点角 (单位 rad)
     */
    double GetSatelliteMeanAnomaly(void) const;
    /**
     * @brief 获取卫星的平均运动
     * @return 卫星的平均运动 (一个太阳日24h内卫星运动的轨道圈数)
     */
    double GetSatelliteMeanMotion(void) const;
    /**
     * @brief 获取卫星的轨道周期
     * @return 一个ns3::Time对象，表示卫星的轨道周期
     */
    Time GetSatelliteOrbitPeriod(void) const;
    /**
     * @brief 获取卫星的轨道半长轴
     * @return 卫星的轨道半长轴 (单位 m)
     */
    double GetSatelliteSemiMajorAxis(void) const;

  private:
    virtual Vector DoGetPosition(void) const;
    virtual void DoSetPosition(const Vector& position);
    virtual Vector DoGetVelocity(void) const;

    SatellitePositionHelper m_helper;
};

} // namespace ns3

#endif