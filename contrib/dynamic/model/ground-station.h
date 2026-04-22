#ifndef GROUND_STATION_H
#define GROUND_STATION_H

#include "ns3/core-module.h"
#include "ns3/ipv4-interface-container.h"
#include "ns3/net-device-container.h"
#include "ns3/node-container.h"

namespace ns3
{
class GroundStation : public Object
{
  public:
    // Constructors
    static TypeId GetTypeId();

    GroundStation(){};
    GroundStation(uint32_t gid,
                  std::string name,
                  double latitude,
                  double longitude,
                  double elevation, 
                  double min_angle);
    GroundStation(uint32_t gid, std::string name, Vector cartesian_position, double min_angle);
    GroundStation(uint32_t gid,
                  std::string name,
                  double latitude,
                  double longitude,
                  double elevation,
                  Vector cartesian_position,
                  double min_angle);
    ~GroundStation();

    // Accessors
    uint32_t GetGid(); //获取地面站的唯一标识符
    std::string GetName(); //获取地面站的名称
    double GetLatitude(); //获取地面站的纬度
    double GetLongitude(); //获取地面站的经度
    double GetElevation(); //获取地面站的海拔
    Vector GetCartesianPosition(); //获取地面站的笛卡尔坐标系下的位置
    double GetMinElevationAngle(); //获取地面站的最小仰角
    std::string ToString(); //获取地面站的信息，以字符串输出

  private:
    uint32_t m_gid;              // Unique ground stations identifier
    std::string m_name;          // Name
    double m_latitude;           // 纬度(单位：度degree)
    double m_longitude;          // 经度(单位：度degree)
    double m_elevation;          // 海拔(单位：m)
    Vector m_cartesian_position; // 笛卡尔坐标系下的位置(采用地心地固坐标系，单位：m)
    double m_min_angle;          // 最小仰角(范围：0~90°，单位：度degree)
};

} // namespace ns3

#endif // GROUND_STATION_H
