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
// #define wk_offset_1992_0000 (1.747274-0.00178)
#define wk_offset_1992_0000 (1.747274 - 0.00178)


namespace {
    // SGP4 constants (WGS-72)
    const double ck2 = 5.413080e-4;
    const double ck4 = 6.209887e-7;
    // const double e6a = 1.0e-6; // Unused
    const double qoms2t = 1.88027916e-9;
    const double s = 1.01222928;
    const double tothrd = 2.0 / 3.0; // 2/3
    const double xj3 = -0.00000253881;
    const double xke = 0.0743669161; // sqrt(GM) in (er/min)^(3/2) ? No, xke = 0.0743669161
    const double xkmper = 6378.135; // Earth radius km
    const double xmnpda = 1440.0;   // min per day
    const double ae = 1.0;
    // const double de2ra = 0.0174532925199433; // Unused
    // const double pi = 3.14159265358979323846; // Unused
    const double pio2 = 1.57079632679489656;
    const double twopi = 6.28318530717958623;
    const double x3pio2 = 4.712388980384689858;

    double FMod2p(double x) {
        double r = std::fmod(x, twopi);
        if (r < 0.0) r += twopi;
        return r;
    }

    void Sgp4Propagate(const ns3::Satellite::Sgp4Constants& c, double tsince, 
                       double sat_e, double sat_a, double sat_i, double sat_raan, double sat_w, double sat_M, double sat_n, double sat_bstar,
                       ns3::Vector3D& r_out, ns3::Vector3D& v_out) 
    {
        // Update for secular gravity and atmospheric drag
        double xmdf = sat_M + c.mds * tsince;
        double argpdf = sat_w + c.argpdot * tsince;
        double nodedf = sat_raan + c.nodedot * tsince;
        double argpm = argpdf;
        double mm = xmdf;
        double t2 = tsince * tsince;
        double nodem = nodedf + c.nodecf * t2;
        double tempa = 1.0 - c.c1 * tsince;
        double tempe = sat_bstar * c.c4 * tsince;
        double templ = c.t2cof * t2;

        if (c.method == 0) // Near Earth
        {
            double delomg = c.omgcof * tsince;
            double delm = c.xmcof * (std::pow(1.0 + c.eta * std::cos(xmdf), 3) - c.delmo);
            double temp = delomg + delm;
            mm = xmdf + temp;
            argpm = argpdf - temp;
            double t3 = t2 * tsince;
            double t4 = t3 * tsince;
            tempa = tempa - c.d2 * t2 - c.d3 * t3 - c.d4 * t4;
            tempe = tempe + sat_bstar * c.c5 * (std::sin(mm) - c.sinmao);
            templ = templ + c.t3cof * t3 + t4 * (c.t4cof + tsince * c.t5cof);
        }

        double nm = sat_n; 
        double em = sat_e - tempe;
        double am = sat_a * std::pow(tempa, 2.0); 
        if (am > 0) nm = xke / std::pow(am, 1.5);
        
        if (em >= 1.0) em = 1.0 - 1e-6;
        if (em < -0.001) em = -1e-6; 
        if (em < 1e-6 && em > -1e-6) em = 1e-6;
        
        mm = mm + sat_n * templ;
        xmdf = mm;
        mm = FMod2p(mm);

        // Solve Kepler's Equation
        double u = FMod2p(argpm + mm);
        double eo1 = mm;
        int tem_itr = 0;
        double sineo1 = 0, coseo1 = 1;
        
        while(tem_itr < 10) {
             sineo1 = std::sin(eo1);
             coseo1 = std::cos(eo1);
             double tem5 = 1.0 - em * coseo1;
             if(std::fabs(tem5) < 1e-12) tem5 = 1e-12; 
             double tem2 = (mm - eo1 + em * sineo1) / tem5;
             if(std::fabs(tem2) >= 0.95) {
                  eo1 = (tem2 > 0) ? eo1 + 0.95 : eo1 - 0.95;
             } else {
                 eo1 = eo1 + tem2;
             }
             if(std::fabs(tem2) < 1e-8) break; 
             tem_itr++;
        }
        
        double ecose = em * coseo1;
        double esine = em * sineo1;
        
        double pl = am * (1.0 - em * em);
        if (pl < 0) pl = 1e-6; 
        
        double r = am * (1.0 - ecose);
        double rdot = xke * std::sqrt(am) * esine / r;
        double rfdot = xke * std::sqrt(pl) / r;
        double temp = esine / (1.0 + std::sqrt(1.0 - em * em));
        double sinu = am / r * (sineo1 - temp * (1.0 - coseo1));
        double cosu = am / r * (coseo1 - ecose - temp * esine); 
        u = std::atan2(sinu, cosu);
        u += argpm;
        
        double su = std::sin(u);
        double cu = std::cos(u);
        double sin2u = 2.0 * su * cu;
        double cos2u = 2.0 * cu * cu - 1.0;
        
        // Short Periodics
        double temp1 = ck2 / pl;
        double temp2 = temp1 / pl;
        double betal = std::sqrt(1.0 - em * em);
        
        double rk = r * (1.0 - 1.5 * temp2 * betal * c.x1mth2 * cos2u) + 0.5 * temp1 * c.x1mth2 * cos2u;
        double uk = u - 0.25 * temp2 * c.x7thm1 * sin2u;
        double xnodek = nodem + 1.5 * temp2 * c.cosio * sin2u;
        double xinck = sat_i + 1.5 * temp2 * c.cosio * c.sinio * cos2u;
        
        double sinuk = std::sin(uk);
        double cosuk = std::cos(uk);
        double sinik = std::sin(xinck);
        double cosik = std::cos(xinck);
        double sinnok = std::sin(xnodek);
        double cosnok = std::cos(xnodek);
        
        double xmx = -sinnok * cosik;
        double xmy = cosnok * cosik;
        double ux = xmx * sinuk + cosnok * cosuk;
        double uy = xmy * sinuk + sinnok * cosuk;
        double uz = sinik * sinuk;
        double vx = xmx * cosuk - cosnok * sinuk;
        double vy = xmy * cosuk - sinnok * sinuk;
        double vz = sinik * cosuk;
        
        // Position
        double x = rk * ux * xkmper * 1000.0; // km to meters
        double y = rk * uy * xkmper * 1000.0;
        double z = rk * uz * xkmper * 1000.0;
        
        r_out = ns3::Vector3D(x, y, z);
        
        // Velocity 
        double rdotk = rdot - nm * temp1 * c.x1mth2 * sin2u;
        double rfdotk = rfdot + nm * temp1 * c.x1mth2 * cos2u; 
        
        double v_x = (rdotk * ux + rfdotk * vx) * xkmper * 1000.0 / 60.0; // m/s
        double v_y = (rdotk * uy + rfdotk * vy) * xkmper * 1000.0 / 60.0;
        double v_z = (rdotk * uz + rfdotk * vz) * xkmper * 1000.0 / 60.0;
        
        v_out = ns3::Vector3D(v_x, v_y, v_z);
    }
} 

namespace ns3
{
NS_LOG_COMPONENT_DEFINE("Satellite");
NS_OBJECT_ENSURE_REGISTERED(Satellite);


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

Satellite::Satellite(const std::string& name,
                     const std::string& line1,
                     const std::string& line2,
                     const Satellite_Cauculate_Model& sat_cau_model)
{
    SetName(name);
    SetTleInfo(line1, line2);
    SetSatelliteCauculateModel(sat_cau_model);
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
Satellite::GetPosition(const JulianDate& t)
{
    // if (m_SatCauModel != TwoBody)
    //     std::cout << m_SatCauModel << std::endl;
    switch (m_SatCauModel)
    {
    case TwoBody:
        return GetPosition_TwoBody(t);
        break;
    case SGP4:
        return GetPosition_SGP4(t);
        break;
    case TwoBody_interval_refresh:
        return GetPosition_TwoBody_interval_refresh(t);
        break;
    default:
        return GetPosition_TwoBody(t);
        break;
    }
}

Vector3D
Satellite::GetPosition_TwoBody(const JulianDate& t) const
{
    const double pi = 3.14159265358979323846;
    if (m_satNumber == -1)
    {
        return Vector3D();
    }

    const double mu = 3.986004418e14; // 地球引力常数，单位 m^3/s^2
    const double dt = (t - m_tleEpoch).GetSeconds();
    const double n = std::sqrt(mu / (m_a * m_a * m_a)); // 平均角速度，单位 rad/s

    double M = m_M + n * dt; // 平近点角，单位 rad
    M = std::fmod(M, 2.0 * pi);
    if (M < 0)
    {
        M += 2.0 * pi;
    }

    // 解开普勒方程：E - e*sin(E) = M
    double E = M;
    for (int i = 0; i < 20; ++i)
    {
        double f = E - m_e * std::sin(E) - M;
        double fp = 1.0 - m_e * std::cos(E);
        double dE = -f / fp;
        E += dE;
        if (std::fabs(dE) < 1e-10)
        {
            break;
        }
    }

    double sinE = std::sin(E);
    double cosE = std::cos(E);
    double r = m_a * (1.0 - m_e * cosE);
    double v = std::atan2(std::sqrt(1.0 - m_e * m_e) * sinE, cosE - m_e);

    // 轨道坐标系 (PQW)
    double x_p = r * std::cos(v);
    double y_p = r * std::sin(v);

    // PQW -> ECI
    double cosO = std::cos(m_raan);
    double sinO = std::sin(m_raan);
    double cosi = std::cos(m_i);
    double sini = std::sin(m_i);
    double cosw = std::cos(m_w);
    double sinw = std::sin(m_w);

    double x_eci = (cosO * cosw - sinO * sinw * cosi) * x_p +
                   (-cosO * sinw - sinO * cosw * cosi) * y_p;
    double y_eci = (sinO * cosw + cosO * sinw * cosi) * x_p +
                   (-sinO * sinw + cosO * cosw * cosi) * y_p;
    double z_eci = (sinw * sini) * x_p + (cosw * sini) * y_p;

    // ECI -> ECEF
    double theta = t.GetGmst();
    double cosT = std::cos(theta);
    double sinT = std::sin(theta);

    double x_ecef = cosT * x_eci + sinT * y_eci;
    double y_ecef = -sinT * x_eci + cosT * y_eci;
    double z_ecef = z_eci;

    return Vector3D(x_ecef, y_ecef, z_ecef);
}

Vector3D
Satellite::GetPosition_SGP4(const JulianDate& t) const
{
    Vector3D r, v;
    double t_minutes = (t - m_tleEpoch).GetMinutes();
    const double pi = 3.14159265358979323846;
    
    // Pass recovered aodp and xnodp for propagation
    Sgp4Propagate(m_sgp4Vars, t_minutes, m_e, m_sgp4Vars.aodp, m_i, m_raan, m_w, m_M, m_sgp4Vars.xnodp, m_bstar, r, v);
    
    // TEME to ECEF
    double gmst = t.GetGmst(); 
    double cosT = std::cos(gmst);
    double sinT = std::sin(gmst);

    double x_ecef = r.x * cosT + r.y * sinT;
    double y_ecef = -r.x * sinT + r.y * cosT;
    double z_ecef = r.z;

    return Vector3D(x_ecef, y_ecef, z_ecef);
}

Vector3D
Satellite::GetPosition_TwoBody_interval_refresh(const JulianDate& t)
{
    Time interval_max = Seconds(1);

    Time interval = t - t_temp;
    if (interval > interval_max)
    {
        Position_temp = GetPosition_TwoBody(t);
        t_temp = t;
        return Position_temp;
    }
    else
    {
        return Position_temp;
    }
}

Vector3D
Satellite::GetVelocity(const JulianDate& t) const
{
    switch (m_SatCauModel)
    {
    case TwoBody:
        return GetVelocity_TwoBody(t);
        break;
    case SGP4:
        return GetVelocity_SGP4(t);
        break;
    default:
        return GetVelocity_TwoBody(t);
        break;
    }
}

Vector3D
Satellite::GetVelocity_TwoBody(const JulianDate& t) const
{
    const double pi = 3.14159265358979323846;
    if (m_satNumber == -1)
    {
        // NS_LOG_ERROR("Satellite number is not initialized.");
        return Vector3D();
    }
    Time t_temp = t - m_tleEpoch;                   // 与TLE的epoch时间的差值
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
    double w_earth = 7.2921151467e-5; // 地球自转角速度，单位 rad/s
    double w_k =
        m_raan - w_earth * (tk + toe.GetSeconds()) - wk_offset_1992_0000; // 升交点赤经，单位 rad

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
    // double dot_xk = dot_xk_ * cos(w_k) + xk_ * w_earth * sin(w_k) - dot_yk_ * cos(m_i) * sin(w_k)
    // + yk_ * w_earth * cos(w_k) * cos(m_i); double dot_yk = dot_xk_ * sin(w_k) - xk_ * w_earth *
    // cos(w_k) + dot_yk_ * cos(m_i) * cos(w_k) - yk_ * w_earth * sin(w_k) * cos(m_i);
    double dot_zk = dot_yk_ * sin(m_i);

    return Vector3D(dot_xk, dot_yk, dot_zk);
}

Vector3D
Satellite::GetVelocity_SGP4(const JulianDate& t) const
{
    Vector3D r, v;
    double t_minutes = (t - m_tleEpoch).GetMinutes();
    const double pi = 3.14159265358979323846;
    
    // Use recovered aodp and xnodp for propagation
    Sgp4Propagate(m_sgp4Vars, t_minutes, m_e, m_sgp4Vars.aodp, m_i, m_raan, m_w, m_M, m_sgp4Vars.xnodp, m_bstar, r, v);
    
    // TEME to ECEF (Velocity)
    // v_ecef = v_teme - omega_earth x r_teme
    // But then rotate to ECEF frame.
    
    double gmst = t.GetGmst();
    double cosT = std::cos(gmst);
    double sinT = std::sin(gmst);
    double omega_e = 7.2921151467e-5; // rad/s
    
    // Rotation matrix R_z(gmst)
    // r_ecef = R * r_teme
    // v_ecef = d(R * r_teme)/dt = R * v_teme + R_dot * r_teme
    // R_dot = omega_e * [-sinT cosT 0; -cosT -sinT 0; 0 0 0]
    
    double vx_eci = v.x;
    double vy_eci = v.y;
    double vz_eci = v.z;
    
    double rx_eci = r.x;
    double ry_eci = r.y;
    double rz_eci = r.z;

    double vx_ecef = cosT * vx_eci + sinT * vy_eci + omega_e * (-sinT * rx_eci + cosT * ry_eci); // wait
    // Actually:
    // v_ecef_x = cosT * vx - sinT * vy + dot(cosT) * rx + dot(sinT) * ry
    //          = cosT * vx + sinT * vy - sinT * omega * rx + cosT * omega * ry
    // No, dot(cosT) = -sinT * omega
    //     dot(sinT) = cosT * omega
    
    vx_ecef = cosT * vx_eci + sinT * vy_eci + omega_e * (-sinT * rx_eci + cosT * ry_eci);
    double vy_ecef = -sinT * vx_eci + cosT * vy_eci + omega_e * (-cosT * rx_eci - sinT * ry_eci);
    double vz_ecef = vz_eci;

    return Vector3D(vx_ecef, vy_ecef, vz_ecef);
}

Vector3D
Satellite::GetGeographicPosition(const JulianDate& t)
{
    switch (m_SatCauModel)
    {
    case TwoBody:
        return GetGeographicPosition_TwoBody(t);
        break;
    case SGP4:
        return GetGeographicPosition_SGP4(t);
        break;
    default:
        return GetGeographicPosition_TwoBody(t);
        break;
    }
}

Vector3D
Satellite::GetGeographicPosition_TwoBody(const JulianDate& t)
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

Vector3D
Satellite::GetGeographicPosition_SGP4(const JulianDate& t) const
{
    const double pi = 3.14159265358979323846;
    double R = 6371000.0; 

    Vector3D posECEF = GetPosition_SGP4(t);
    Vector3D posGeo;
    double p = sqrt(posECEF.x * posECEF.x + posECEF.y * posECEF.y);
    posGeo.x = atan2(posECEF.z, p);         // Lat
    posGeo.y = atan2(posECEF.y, posECEF.x); // Lon
    posGeo.z = sqrt(posECEF.x * posECEF.x + posECEF.y * posECEF.y + posECEF.z * posECEF.z) - R; 

    posGeo.x = posGeo.x * 180 / pi;
    posGeo.y = posGeo.y * 180 / pi;
    return posGeo;
}

Satellite_Cauculate_Model
Satellite::GetSatelliteCauculateModel(void) const
{
    return m_SatCauModel;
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
    //    std::cout<<line1<<" "<<line2<<std::endl;
    // NS_ASSERT_MSG(line1.size() == TleSatInfoWidth && line2.size() == TleSatInfoWidth,
    //             "Two-Line Element info lines must be of length" << TleSatInfoWidth << "!");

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
    m_tleEpoch = JulianDate(date) + Seconds((day - 1.0) * 24 * 60 * 60);

    // Helpers for B* and nddot parsing
    auto parse_tle_exp = [](std::string s) -> double {
        if(s.empty()) return 0.0;
        // remove spaces
        s.erase(remove(s.begin(), s.end(), ' '), s.end());
        if(s.empty()) return 0.0;
        
        // Find split point for exponent
        size_t last_sign = s.find_last_of("+-");
        if (last_sign == 0 || last_sign == std::string::npos) {
             // Maybe no exponent sign? (e.g. 00000 0)
             // or just mantissa.
             // Standard TLE has sign.
             if (s.length() > 2) {
                 // heuristic: last char is exp digit, char before is sign?
                 char c = s[s.length()-2];
                 if (c == '+' || c == '-') last_sign = s.length()-2;
                 else last_sign = std::string::npos;
             }
        }
        
        double mantissa;
        int exponent;
        
        if (last_sign != std::string::npos && last_sign > 0) {
            std::string m_str = s.substr(0, last_sign);
            std::string e_str = s.substr(last_sign);
            double val = std::stod(m_str);
            // leading decimal point implied
            // if stripped string is "-12345", val is -12345.
            // we want -0.12345.
            size_t len = m_str.length();
            if (m_str[0] == '-' || m_str[0] == '+') len--;
            val *= std::pow(10.0, -static_cast<double>(len));
            mantissa = val;
            exponent = std::stoi(e_str);
        } else {
            // Assume 0 exponent?
            double val = std::stod(s);
            size_t len = s.length();
            if (s[0] == '-' || s[0] == '+') len--;
            val *= std::pow(10.0, -static_cast<double>(len));
            mantissa = val;
            exponent = 0;
        }
        return mantissa * std::pow(10.0, exponent);
    };

    // ndot: 33-42 (10 chars)
    // nddot: 44-51 (8 chars)
    // bstar: 53-60 (8 chars)
    if (m_tleLine1.size() >= 61) {
        m_ndot = std::stod(m_tleLine1.substr(33, 10));
        m_nddot = parse_tle_exp(m_tleLine1.substr(44, 8));
        m_bstar = parse_tle_exp(m_tleLine1.substr(53, 8));
    }

    m_i = std::stod(m_tleLine2.substr(8, 8)) * pi / 180;     // 轨道倾角，单位 rad
    m_raan = std::stod(m_tleLine2.substr(17, 8)) * pi / 180; // 升交点赤经，单位 rad
    m_e = std::stod("0." + m_tleLine2.substr(26, 7));        // 轨道偏心率
    m_w = std::stod(m_tleLine2.substr(34, 8)) * pi / 180;    // 近地点幅角，单位 rad
    m_M = std::stod(m_tleLine2.substr(43, 8)) * pi / 180;    // 平近点角，单位 rad
    m_n = std::stod(m_tleLine2.substr(52, 11)); // 平均运动(24h内卫星运动的轨道圈数)
    m_T = Seconds(24 * 60 * 60 / m_n);          // 轨道周期，单位 s

    double w = 2 * pi * m_n / 86400;  // 平均角速度，单位 rad/s
    const double GM = 3.986004418e14; // 地球引力常数，单位 m^3/s^2
    m_a = pow(GM / (w * w), 1.0 / 3); // 半长轴，单位 m

    InitSgp4();

    return (m_satNumber != -1 && m_tleLine1 == line1 && m_tleLine2 == line2);
}

void
Satellite::InitSgp4(void)
{
    // Constants
    const double pi = 3.14159265358979323846;
    const double ck2 = 5.413080e-4;
    const double ck4 = 6.209887e-7;
    const double xj3 = -0.00000253881;
    const double xke = 0.0743669161;
    const double xkmper = 6378.135;
    const double ae = 1.0;
    // const double s = 1.01222928; 
    const double tothrd = 2.0 / 3.0;

    m_sgp4Vars.method = 0; // Near earth default

    // Recover original mean motion (n'') and semi-major axis (a'')
    double a1 = std::pow(xke / (m_n * 2.0 * pi / 1440.0), tothrd);
    double cosio = std::cos(m_i);
    double theta2 = cosio * cosio;
    double x3thm1 = 3.0 * theta2 - 1.0;
    double eosq = m_e * m_e;
    double betao2 = 1.0 - eosq;
    double betao = std::sqrt(betao2);
    double del1 = 1.5 * ck2 * x3thm1 / (a1 * a1 * betao * betao2);
    double ao = a1 * (1.0 - del1 * (0.5 * tothrd * del1 + 1.0) - 1.5 * ck2 * x3thm1 / (a1 * a1 * betao * betao2));
    double delo = 1.5 * ck2 * x3thm1 / (ao * ao * betao * betao2);
    double xnodp = m_n * 2.0 * pi / 1440.0 / (1.0 + delo); // rad/min
    double aodp = ao / (1.0 - delo);

    m_sgp4Vars.aodp = aodp; 
    m_sgp4Vars.xnodp = xnodp;
    m_sgp4Vars.cosio = cosio;
    m_sgp4Vars.sinio = std::sin(m_i);
    
    // s* and qoms2t*
    double s4_ = 1.01222928;
    double qoms24_ = 1.88027916e-9;
    double perige = (aodp * (1.0 - m_e) - ae) * xkmper;
    
    if (perige < 156.0) {
        s4_ = perige - 78.0;
        if (perige < 98.0) s4_ = 20.0;
        qoms24_ = std::pow((120.0 - s4_) * ae / xkmper, 4);
        s4_ = s4_ / xkmper + ae;
    }

    double pinvsq = 1.0 / (aodp * aodp * betao2 * betao2);
    double tsi = 1.0 / (aodp - s4_);
    double eta = aodp * m_e * tsi;
    double etasq = eta * eta;
    double eeta = m_e * eta;
    double psisq = std::abs(1.0 - etasq);
    double coef = qoms24_ * std::pow(tsi, 4);
    double coef1 = coef / std::pow(psisq, 3.5);
    
    double c2 = coef1 * xnodp * (aodp * (1.0 + 1.5 * etasq + eeta * (4.0 + etasq)) + 0.75 * ck2 * tsi / psisq * x3thm1 * (8.0 + 3.0 * etasq * (8.0 + etasq)));
    m_sgp4Vars.c1 = m_bstar * c2; 
    
    m_sgp4Vars.c4 = 2.0 * xnodp * coef1 * aodp * betao2 * (eta * (2.0 + 0.5 * etasq) + m_e * (0.5 + 2.0 * etasq) - 2.0 * ck2 * tsi / (aodp * psisq) * (-3.0 * x3thm1 * (1.0 - 2.0 * eeta + etasq * (1.5 - 0.5 * eeta)) + 0.75 * x3thm1 * (2.0 * etasq - eeta * (1.0 + etasq)) * std::cos(2.0 * m_w)));
    
    m_sgp4Vars.c5 = 2.0 * coef1 * aodp * betao2 * (1.0 + 2.75 * (etasq + eeta) + eeta * etasq);
    
    double theta4 = theta2 * theta2;
    double temp1 = 1.5 * ck2 * pinvsq * xnodp;
    double temp2 = 0.5 * temp1 * xj3 * pinvsq;
    double temp3 = -0.46875 * ck4 * pinvsq * pinvsq * xnodp;
    
    double xmdot = xnodp + 0.5 * temp1 * betao * x3thm1 + 0.0625 * temp2 * betao * (13.0 - 78.0 * theta2 + 137.0 * theta4);
    double x1m5th = 1.0 - 5.0 * theta2;
    double omgdot = -0.5 * temp1 * x1m5th + 0.0625 * temp2 * (7.0 - 114.0 * theta2 + 395.0 * theta4) + temp3 * (3.0 - 36.0 * theta2 + 49.0 * theta4);
    double xhdot1 = -temp1 * cosio + 0.5 * temp2 * (4.0 - 19.0 * theta2) + 2.0 * temp3 * (3.0 - 7.0 * theta2) * cosio;
   
    m_sgp4Vars.nodedot = xhdot1;
    m_sgp4Vars.argpdot = omgdot;
    m_sgp4Vars.mds = xmdot;
    
    m_sgp4Vars.xmcof = 0;
    if (m_e > 1e-4) m_sgp4Vars.xmcof = -tothrd * coef * m_bstar / eeta;

    m_sgp4Vars.nodecf = 3.5 * betao2 * xhdot1 * m_sgp4Vars.c1;
    m_sgp4Vars.t2cof = 1.5 * m_sgp4Vars.c1;
    
    double a3ovk2 = -xj3 / ck2 * std::pow(ae, 3);
    m_sgp4Vars.xlcof = 0.125 * a3ovk2 * m_sgp4Vars.sinio * (3.0 + 5.0 * cosio) / (1.0 + cosio);
    
    m_sgp4Vars.aycof = 0.25 * a3ovk2 * m_sgp4Vars.sinio; 
    
    m_sgp4Vars.delmo = std::pow(1.0 + eta * std::cos(m_M), 3); 
    m_sgp4Vars.sinmao = std::sin(m_M);
    m_sgp4Vars.x7thm1 = 7.0 * theta2 - 1.0;
    
    m_sgp4Vars.d2 = 4.0 * aodp * tsi * m_sgp4Vars.c1 * m_sgp4Vars.c1;
    m_sgp4Vars.d3 = m_sgp4Vars.d2 * tsi * m_sgp4Vars.c1 / 3.0;
    m_sgp4Vars.d4 = m_sgp4Vars.d3 * tsi * m_sgp4Vars.c1 * 1.5;
    
    m_sgp4Vars.t3cof = m_sgp4Vars.d2 + 2.0 * m_sgp4Vars.c1 * m_sgp4Vars.c1; 
    m_sgp4Vars.t4cof = 0.25 * (3.0 * m_sgp4Vars.d3 + m_sgp4Vars.c1 * (12.0 * m_sgp4Vars.c1 * m_sgp4Vars.c1 + 10.0 * m_sgp4Vars.d2));
    m_sgp4Vars.t5cof = 0.2 * (3.0 * m_sgp4Vars.d4 + 12.0 * m_sgp4Vars.c1 * m_sgp4Vars.d3 + 6.0 * m_sgp4Vars.d2 * m_sgp4Vars.d2 + 15.0 * m_sgp4Vars.c1 * m_sgp4Vars.c1 * (2.0 * m_sgp4Vars.c1 * m_sgp4Vars.c1 * m_sgp4Vars.c1 + 3.0 * m_sgp4Vars.d2));
    
    // Correct calculation of omgcof using c3
    double c3 = 0.0;
    if (m_e > 1e-4) {
        c3 = coef * tsi * a3ovk2 * xnodp * ae * m_sgp4Vars.sinio / m_e;
    }
    m_sgp4Vars.omgcof = m_bstar * c3 * std::cos(m_w); 
    
    m_sgp4Vars.x1mth2 = 1.0 - theta2;
    m_sgp4Vars.eta = eta;
}


void
Satellite::SetSatelliteCauculateModel(const Satellite_Cauculate_Model& sat_cau_model)
{
    m_SatCauModel = sat_cau_model;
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