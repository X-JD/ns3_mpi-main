/*在NS3的基础上定义了卫星类*/
#ifndef SATELLITE_H
#define SATELLITE_H

#include "julian-date.h"

#include "ns3/nstime.h"
#include "ns3/object.h"
#include "ns3/ptr.h"
#include "ns3/type-id.h"
#include "ns3/vector.h"

#include <iostream>
#include <string>
#include <utility>

namespace ns3
{

class Satellite : public Object
{
  public:
    // 卫星名称的字段大小
    static const uint32_t TleSatNameWidth = 24;
    // 卫星TLE信息的字段大小，由TLE数据格式定义
    static const uint32_t TleSatInfoWidth = 69;

    /**
     * @brief 获取 type ID.
     * @return TypeId 对象
     */
    static TypeId GetTypeId(void);

    /**
     * @brief 默认构造函数
     */
    Satellite(void);
    /**
     * @brief 构造函数
     */
    Satellite(const std::string& name, const std::string& line1, const std::string& line2);
    /**
     * @brief 默认析构函数
     */
    ~Satellite(void);

    /**
     * @brief 获取卫星名称
     * @return 卫星名称，未初始化则返回空字符串
     */
    std::string GetName(void) const;

    /**
     * @brief 获取卫星的TLE参数
     * @return std::pair的形式返回卫星的两行TLE参数，未初始化则返回空字符串pair
     */
    std::pair<std::string, std::string> GetTleInfo(void) const;

    /**
     * @brief 获取卫星编号
     * @return 卫星编号，未初始化则返回-1
     */
    int32_t GetSatelliteNumber(void) const;

    /**
     * @brief 获取卫星的TLE纪元时间
     * @return JulianDate类型的纪元时间，未初始化则返回"0h, 1 January 1992"?
     */
    JulianDate GetTleEpoch(void) const;

    /**
     * @brief 获取卫星的轨道倾角
     * @return 轨道倾角 (单位 rad)
     */
    double GetInclination(void) const;

    /**
     * @brief 获取卫星的升交点赤经
     * @return 升交点赤经 (单位 rad)
     */
    double GetRAAN(void) const;

    /**
     * @brief 获取卫星的轨道偏心率
     * @return 轨道偏心率 (0 <= e < 1)
     */
    double GetEccentricity(void) const;

    /**
     * @brief 获取卫星的近地点幅角
     * @return 近地点幅角 (单位 rad)
     */
    double GetArgumentOfPerigee(void) const;

    /**
     * @brief 获取卫星的平近点角
     * @return 平近点角 (单位 rad)
     */
    double GetMeanAnomaly(void) const;

    /**
     * @brief 获取卫星的平均运动
     * @return 平均运动 (一个太阳日24h内卫星运动的轨道圈数)
     */
    double GetMeanMotion(void) const;

    /**
     * @brief 获取卫星的轨道周期
     * @return 一个 ns3::Time 对象，描述卫星的轨道周期
     */
    Time GetOrbitalPeriod(void) const;
    /**
     * @brief 获取卫星的半长轴
     * @return 半长轴 (单位 m)
     */
    double GetSemiMajorAxis(void) const;

    /**
     * @brief 获取指定时间的卫星位置
     * @param t 时间
     * @return 一个 ns3::Vector3D 对象，以"米"为单位，在地心地固坐标系下的位置
     */
    Vector3D GetPosition(const JulianDate& t) const;

    /**
     * @brief 获取指定时间的卫星速度
     * @param t 时间
     * @return 一个 ns3::Vector3D 对象，以"米/秒"为单位，在地心地固坐标系下的速度
     */
    Vector3D GetVelocity(const JulianDate& t) const;

    /**
     * @brief 获取指定时间的卫星地理位置
     * @param t 时间
     * @return 一个 ns3::Vector3D 对象，包含卫星的地理位置：
     *         x = latitude (in degrees), y = longitude (in degrees), z = altitude (in meters)
     */
    Vector3D GetGeographicPosition(const JulianDate& t) const;

    /**
     * @brief 设置卫星的名称
     * @param name 卫星名称
     */
    void SetName(const std::string& name);

    /**
     * @brief 设置卫星的TLE参数
     * @param line1 TLE第一行
     * @param line2 TLE第二行
     * @return 设置成功返回true，否则返回false
     */
    bool SetTleInfo(const std::string& line1, const std::string& line2);

    /** 疑似有用，先保留
     * @brief 从字符串中提取卫星名称
     * @param name 包含卫星名称的字符串
     * @return 卫星名称，最多包含TLE数据格式所允许的最大字符数
     */
    static std::string ExtractTleSatName(const std::string& name);
    /** 疑似有用，先保留
     * @brief 从字符串中提取卫星TLE信息
     * @param info 包含卫星TLE信息的字符串
     * @return TLE数据，恰包含TLE数据格式所要求的字符数
     */
    static std::string ExtractTleSatInfo(const std::string& info);

  private:
    std::string m_satName = "";
    std::string m_tleLine1 = "", m_tleLine2 = "";
    int32_t m_satNumber = -1; // 卫星编号
    JulianDate m_tleEpoch;    // TLE纪元时间
    // double _m_i = 0.0;           // 轨道倾角(角度)
    double m_i = 0.0; // 轨道倾角(弧度)
    // double _m_raan = 0.0;        // 升交点赤经(角度)
    double m_raan = 0.0; // 升交点赤经(弧度)
    double m_e = 0.0;    // 轨道偏心率
    // double _m_w = 0.0;           // 近地点幅角(角度)
    double m_w = 0.0; // 近地点幅角(弧度)
    // double _m_M = 0.0;           // 平近点角(角度)
    double m_M = 0.0;  // 平近点角(弧度)
    double m_n = 10.0; // 平均运动(一个太阳日24h内卫星运动的轨道圈数)
    // double m_T = 8460;           // 轨道周期(单位s)
    Time m_T = Seconds(8460);    // 轨道周期(单位s)
    double m_a = 8973728.851469; // 半长轴(单位m)
};

} // namespace ns3

#endif /* SATELLITE_H */