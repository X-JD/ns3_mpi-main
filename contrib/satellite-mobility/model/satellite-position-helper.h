#ifndef SATELLITE_POSITION_HELPER_MODEL_H
#define SATELLITE_POSITION_HELPER_MODEL_H

#include "satellite.h"

#include "ns3/attribute-helper.h"
#include "ns3/attribute.h"
#include "ns3/ptr.h"
#include "ns3/vector.h"

namespace ns3
{
class SatellitePositionHelper
{
  public:
    /**
     * @brief 默认构造函数
     */
    SatellitePositionHelper(void);
    /**
     * @brief 默认析构函数
     */
     ~SatellitePositionHelper(void);

    /**
     * @brief 构造函数，并用一个卫星设置卫星位置助手
     * @param sat 卫星对象
     */
    SatellitePositionHelper(Ptr<Satellite> sat);

    /**
     * @brief 构造函数，用一个卫星和一个时间设置卫星位置助手
     * @param sat 卫星对象
     * @param t 时间，作为仿真开始的时间
     */
    SatellitePositionHelper(Ptr<Satellite> sat, const JulianDate& t);

    /**
     * @brief 设置卫星对象
     * @param sat 卫星对象
     */
    void SetSatellite(Ptr<Satellite> sat);

    /**
     * @brief 设置仿真开始时间
     * @param t 仿真开始时间
     */
    void SetStartTime(const JulianDate& t);

    /**
     * @brief 卫星是否已设置
     * @return 卫星是(1)否(0)已设置
     */
    bool IsInitialized(void) const;

    /**
     * @brief 获取卫星位置
     * @return 卫星位置
     */
    Vector3D GetPosition(void) const;

    /**
     * @brief 获取卫星速度
     * @return 卫星速度
     */
    Vector3D GetVelocity(void) const;

    /**
     * @brief 获取卫星对象
     * @return 卫星对象
     */
    Ptr<Satellite> GetSatellite(void) const;

    /**
     * @brief 获取仿真开始时间
     * @return 仿真开始时间
     */
    JulianDate GetStartTime(void) const;

  private:
    Ptr<Satellite> m_satellite; // 卫星对象
    JulianDate m_startTime;     // 仿真开始时间
};

/**
 * \brief 重载输出流操作符
 *
 * \param os 输出流
 * \param satellitePositionHelper 卫星位置助手
 * \returns 输出流的引用
 */
std::ostream& operator<<(std::ostream& os, const SatellitePositionHelper& satellitePositionHelper);

/**
 * \brief 重载输入流操作符
 *
 * \param is 输入流
 * \param satellitePositionHelper 卫星位置助手
 * \returns 输入流的引用
 */
std::istream& operator>>(std::istream& is, SatellitePositionHelper& satellitePositionHelper);

ATTRIBUTE_HELPER_HEADER(SatellitePositionHelper);

} // namespace ns3
#endif
