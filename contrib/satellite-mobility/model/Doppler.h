/*用于计算由于卫星高速移动导致的多普勒频移*/

#ifndef DOPPLER_H
#define DOPPLER_H

#include "ns3/ptr.h"
#include "ns3/satellite-position-mobility-model.h"
#include "ns3/vector-extensions.h"
#include "ns3/vector.h"

using namespace ns3;

/**
 * @brief 计算多普勒频移
 * @param p1 发射机位置
 * @param p2 接收机位置
 * @param v1 发射机速度
 * @param v2 接收机速度
 * @param lambda 载波波长
 * @return 多普勒频移的频率，单位Hz
 */
double FrequencyShift_lambda(const Vector3D& p1,
                             const Vector3D& p2,
                             const Vector3D& v1,
                             const Vector3D& v2,
                             double lambda);

/**
 * @brief 计算多普勒频移
 * @param p1 发射机位置
 * @param p2 接收机位置
 * @param v1 发射机速度
 * @param v2 接收机速度
 * @param f 载波频率
 * @return 多普勒频移的频率，单位Hz
 */
double FrequencyShift_f(const Vector3D& p1,
                        const Vector3D& p2,
                        const Vector3D& v1,
                        const Vector3D& v2,
                        double f);

/**
 * @brief 计算多普勒频移
 * @param m1 发射机运动模型
 * @param m2 接收机运动模型
 * @param lambda 载波波长
 * @return 多普勒频移的频率，单位Hz
 */
double FrequencyShift_lambda(const Ptr<SatellitePositionMobilityModel>& m1,
                             const Ptr<MobilityModel>& m2,
                             double lambda);

/**
 * @brief 计算多普勒频移
 * @param m1 发射机运动模型
 * @param m2 接收机运动模型
 * @param f 载波频率
 * @return 多普勒频移的频率，单位Hz
 */
double FrequencyShift_f(const Ptr<SatellitePositionMobilityModel>& m1,
                        const Ptr<MobilityModel>& m2,
                        double f);

#endif
