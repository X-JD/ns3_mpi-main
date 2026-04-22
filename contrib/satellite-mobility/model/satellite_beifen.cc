#include "satellite.h"

#include "vector-extensions.h" //修改前用到过，目前不需要，但暂且保留

#include "ns3/log.h"
#include "ns3/nstime.h"
#include "ns3/object.h"
#include "ns3/simulator.h"
#include "ns3/string.h" //不知道用处，暂时保留
#include "ns3/type-id.h"
#include "ns3/vector.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdint.h>
#include <string>
#include <utility>

#define TLE_offset "1992-01-01 00:00:00.000"
#define wk_offset_0000_1992 (1.747274)
//#define TLE_offset "2000-01-01 17:16:52.800"
//#define wk_offset_0000_1992 0

namespace ns3
{
NS_LOG_COMPONENT_DEFINE("Satellite");
NS_OBJECT_ENSURE_REGISTERED(Satellite);

// const uint32_t Satellite::TleSatNameWidth = 24;
// const uint32_t Satellite::TleSatInfoWidth = 69;

TypeId
Satellite::GetTypeId(void)
{
    static TypeId tid = TypeId("ns3::Satellite")
                            .SetParent<Object>()
                            .SetGroupName("Satellite")
                            .AddConstructor<Satellite>();
    return tid;
}

Satellite::Satellite(void)
{
    NS_LOG_FUNCTION_NOARGS();
}

Satellite::Satellite(const std::string& name, const std::string& line1, const std::string& line2)
{
    SetName(name);
    SetTleInfo(line1, line2);
}

Satellite::~Satellite(void)
{
}

std::string
Satellite::GetName(void) const
{
    return m_satName;
}

std::pair<std::string, std::string>
Satellite::GetTleInfo(void) const
{
    return std::make_pair(m_tleLine1, m_tleLine2);
}

int32_t
Satellite::GetSatelliteNumber(void) const
{
    return m_satNumber;
}

JulianDate
Satellite::GetTleEpoch(void) const
{
    return m_tleEpoch;
}

double
Satellite::GetInclination(void) const
{
    return m_i;
}

double
Satellite::GetRAAN(void) const
{
    return m_raan;
}

double
Satellite::GetEccentricity(void) const
{
    return m_e;
}

double
Satellite::GetArgumentOfPerigee(void) const
{
    return m_w;
}

double
Satellite::GetMeanAnomaly(void) const
{
    return m_M;
}

double
Satellite::GetMeanMotion(void) const
{
    return m_n;
}

Time
Satellite::GetOrbitalPeriod(void) const
{
    // return Seconds(m_T);
    return m_T;
}

double
Satellite::GetSemiMajorAxis(void) const
{
    return m_a;
}

Vector3D
Satellite::GetPosition(const JulianDate& t) const
{
    const double pi = 3.14159265358979323846;
    if (m_satNumber == -1)
    {
        // NS_LOG_ERROR("Satellite number is not initialized.");
        return Vector3D();
    }

    Time t_temp = t - m_tleEpoch;                                  // 与TLE的epoch时间的差值
    Time toe = m_tleEpoch - JulianDate(TLE_offset); // “奇怪的偏置时间”
    // Time toe = Seconds(0);
    double tk = t_temp.GetSeconds(); // 与TLE的epoch时间的差值，单位 s

    double w = 2 * pi / m_T.GetSeconds(); // 平均角速度，单位 rad/s
    double Mk = m_M + w * tk;             // 平近点角，单位 rad

    double Ek = Mk; // 偏近点角，单位 rad
    // 迭代计算偏近点角
    double Ek_temp = 0;
    while (fabs(Ek_temp - Ek) > 1e-9)
    {
        Ek_temp = Ek;
        Ek = Mk + m_e * sin(Ek_temp);
    }

    double vk = atan2(sqrt(1 - m_e * m_e) * sin(Ek), (cos(Ek) - m_e)); // 真近点角，单位 rad
    double rk = m_a * (1 - m_e * cos(Ek)); // 卫星矢径长度，单位 m

    double uk = vk + m_w; // 升交点角距，单位 rad

    double xk_ = rk * cos(uk); // 卫星在轨道平面下的坐标，单位 m
    double yk_ = rk * sin(uk);
    // double zk_ = 0;

    double w_earth = 7.2921151467e-5; // 地球自转角速度，单位 rad/s
    // double w_k = m_raan - w_earth * tk; // 升交点赤经，单位 rad
    double w_k = m_raan - w_earth * (tk + toe.GetSeconds()) - wk_offset_0000_1992; // 升交点赤经，单位 rad

    double xk = xk_ * cos(w_k) - yk_ * cos(m_i) * sin(w_k); // 卫星在地心地固坐标系下的坐标，单位 m
    double yk = xk_ * sin(w_k) + yk_ * cos(m_i) * cos(w_k);
    double zk = yk_ * sin(m_i);

    return Vector3D(xk, yk, zk);
}

Vector3D
Satellite::GetVelocity(const JulianDate& t) const
{
    const double pi = 3.14159265358979323846;
    if (m_satNumber == -1)
    {
        // NS_LOG_ERROR("Satellite number is not initialized.");
        return Vector3D();
    }
    Time t_temp = t - m_tleEpoch;         // 与TLE的epoch时间的差值
    Time toe = m_tleEpoch - JulianDate(TLE_offset); // “奇怪的偏置时间”

    double tk = t_temp.GetSeconds();      // 与TLE的epoch时间的差值，单位 s
    double w = 2 * pi / m_T.GetSeconds(); // 平均角速度，单位 rad/s
    double Mk = m_M + w * tk;             // 平近点角，单位 rad
    double Ek = Mk;                       // 偏近点角，单位 rad
    // 迭代计算偏近点角
    double Ek_temp = 0;
    while (fabs(Ek_temp - Ek) > 1e-9)
    {
        Ek_temp = Ek;
        Ek = Mk + m_e * sin(Ek_temp);
    }
    double vk = atan2(sqrt(1 - m_e * m_e) * sin(Ek), (cos(Ek) - m_e)); // 真近点角，单位 rad
    double rk = m_a * (1 - m_e * cos(Ek)); // 卫星矢径长度，单位 m
    double uk = vk + m_w;                  // 升交点角距，单位 rad
    double xk_ = rk * cos(uk);             // 卫星在轨道平面下的坐标，单位 m
    double yk_ = rk * sin(uk);
    // double zk_ = 0;
    double w_earth = 7.2921151467e-5;   // 地球自转角速度，单位 rad/s
    double w_k = m_raan - w_earth * (tk + toe.GetSeconds()) - wk_offset_0000_1992; // 升交点赤经，单位 rad

    double xk = xk_ * cos(w_k) - yk_ * cos(m_i) * sin(w_k); // 卫星在地心地固坐标系下的坐标，单位 m
    double yk = xk_ * sin(w_k) + yk_ * cos(m_i) * cos(w_k);
    // double zk = yk_ * sin(m_i);

    double dot_Ek = w / (1 - m_e * cos(Ek)); // 偏近点角的导数，单位 rad/s
    double dot_uk = sqrt(1 - m_e * m_e) * dot_Ek /
                    (1 - m_e * cos(Ek)); // dot_uk = dot_vk，真近点角的导数，单位 rad/s
    double dot_rk = m_a * m_e * dot_Ek * sin(Ek); // 卫星矢径长度的导数，单位 m/s

    double dot_xk_ = dot_rk * cos(uk) - rk * dot_uk * sin(uk); // 卫星在轨道平面下的速度，单位 m/s
    double dot_yk_ = dot_rk * sin(uk) + rk * dot_uk * cos(uk);
    // double dot_zk_ = 0;

    // double dot_w_k = -w_earth; // 升交点赤经的导数，单位 rad/s
    double dot_xk = yk * w_earth - dot_yk_ * cos(m_i) * sin(w_k) +
                    dot_xk_ * cos(w_k); // 卫星在地心地固坐标系下的速度，单位 m/s
    double dot_yk = -xk * w_earth + dot_yk_ * cos(m_i) * cos(w_k) + dot_xk_ * sin(w_k);
    //double dot_xk = dot_xk_ * cos(w_k) + xk_ * w_earth * sin(w_k) - dot_yk_ * cos(m_i) * sin(w_k) + yk_ * w_earth * cos(w_k) * cos(m_i);
    //double dot_yk = dot_xk_ * sin(w_k) - xk_ * w_earth * cos(w_k) + dot_yk_ * cos(m_i) * cos(w_k) - yk_ * w_earth * sin(w_k) * cos(m_i);
    double dot_zk = dot_yk_ * sin(m_i);

    return Vector3D(dot_xk, dot_yk, dot_zk);
}

Vector3D
Satellite::GetGeographicPosition(const JulianDate& t) const
{
    const double pi = 3.14159265358979323846;
    double R = 6371000.0; // 地球半径，单位 m(将地球视为正球体)

    Vector3D posECEF = GetPosition(t);
    Vector3D posGeo;
    double p = sqrt(posECEF.x * posECEF.x + posECEF.y * posECEF.y);
    posGeo.x = atan2(posECEF.z, p);         // 纬度
    posGeo.y = atan2(posECEF.y, posECEF.x); // 经度
    posGeo.z =
        sqrt(posECEF.x * posECEF.x + posECEF.y * posECEF.y + posECEF.z * posECEF.z) - R; // 海拔

    posGeo.x = posGeo.x * 180 / pi;
    posGeo.y = posGeo.y * 180 / pi;
    return posGeo;
}

void
Satellite::SetName(const std::string& name)
{
    NS_ASSERT_MSG(!name.empty(), "Name cannot be empty!");
    m_satName = name.substr(0, name.find_last_not_of(" ") + 1);
}

bool
Satellite::SetTleInfo(const std::string& line1, const std::string& line2)
{
    const double pi = 3.14159265358979323846;
    NS_ASSERT_MSG(line1.size() == TleSatInfoWidth && line2.size() == TleSatInfoWidth,
                  "Two-Line Element info lines must be of length" << TleSatInfoWidth << "!");

    m_tleLine1 = std::string(line1.c_str());
    m_tleLine2 = std::string(line2.c_str());

    m_satNumber = std::stoi(m_tleLine1.substr(2, 5)); // 卫星编号

    // TLE纪元时间转化为儒略纪元时间
    int year = std::stoi(m_tleLine1.substr(18, 2));
    if (year < 57)
        year += 2000;
    else
        year += 1900;
    double day = std::stod(m_tleLine1.substr(20, 12));
    std::string date = std::to_string(year) + "-01-01 00:00:00";
    m_tleEpoch = JulianDate(date) + Seconds(day * 24 * 60 * 60);

    m_i = std::stod(m_tleLine2.substr(8, 8)) * pi / 180;     // 轨道倾角，单位 rad
    m_raan = std::stod(m_tleLine2.substr(17, 8)) * pi / 180; // 升交点赤经，单位 rad
    m_e = std::stod("0." + m_tleLine2.substr(26, 7));        // 轨道偏心率
    m_w = std::stod(m_tleLine2.substr(34, 8)) * pi / 180;    // 近地点幅角，单位 rad
    m_M = std::stod(m_tleLine2.substr(43, 8)) * pi / 180;    // 平近点角，单位 rad
    m_n = std::stod(m_tleLine2.substr(52, 11));              // 平均运动(24h内卫星运动的轨道圈数)
    m_T = Seconds(24 * 60 * 60 / m_n);                       // 轨道周期，单位 s

    double w = 2 * pi * m_n / 86400;  // 平均角速度，单位 rad/s
    const double GM = 3.986004418e14; // 地球引力常数，单位 m^3/s^2
    m_a = pow(GM / (w * w), 1.0 / 3); // 半长轴，单位 m

    return (m_satNumber != -1 && m_tleLine1 == line1 && m_tleLine2 == line2);
}

std::string
Satellite::ExtractTleSatName(const std::string& name)
{
    NS_ASSERT_MSG(name.size() <= TleSatNameWidth,
                  "Name cannot have a length greater than " << TleSatNameWidth << "!");
    return name.substr(0, std::min(name.size(), static_cast<size_t>(TleSatNameWidth)));
}

std::string
Satellite::ExtractTleSatInfo(const std::string& info)
{
    NS_ASSERT_MSG(info.size() == TleSatInfoWidth,
                  "Two-Line Element info lines must be of length" << TleSatInfoWidth << "!");
    return info.substr(0, TleSatInfoWidth);
}

} // namespace ns3