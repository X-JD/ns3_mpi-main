#ifndef TLE_H
#define TLE_H
#include "ns3/vector-extensions.h"
#include "ns3/vector.h"

#include <cmath>
#include <iostream>

using namespace ns3;

/**
 * @brief 判断卫星和地面站是否可见
 * @param sat_pos 卫星的位置
 * @param GS_pos 地面站的位置
 * @param sat_visible_angle 卫星的可见角度
 * @param GS_visible_angle 地面站的可见角度
 * @return 如果可见返回true，否则返回false
 */
bool Sat_GS_Visible(Vector3D sat_pos,
                    Vector3D GS_pos,
                    double sat_visible_angle,
                    double GS_visible_angle);

/**
 * @brief 判断卫星和卫星是否可见
 * @param sat_pos1 卫星1的位置
 * @param sat_pos2 卫星2的位置
 * @param ISL_max_length ISL的最大长度
 * @return 如果可见返回true，否则返回false
 */
bool Sat_Sat_Visible(Vector3D sat_pos1, Vector3D sat_pos2, double ISL_max_length);

#endif