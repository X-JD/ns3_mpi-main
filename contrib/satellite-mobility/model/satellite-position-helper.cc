#include "satellite-position-helper.h"

#include "ns3/nstime.h"
#include "ns3/simulator.h"

// #define Default_StartTime "2025-03-29 04:00:00.000"
#define Default_StartTime "2026-01-21 00:04:00.000"

namespace ns3
{
ATTRIBUTE_HELPER_CPP(SatellitePositionHelper);

SatellitePositionHelper::SatellitePositionHelper(void)
{
    SetStartTime(JulianDate());
}
SatellitePositionHelper::~SatellitePositionHelper(void) {}

SatellitePositionHelper::SatellitePositionHelper(Ptr<Satellite> sat)
{
    SetSatellite(sat);
    SetStartTime(JulianDate(Default_StartTime));
    //SetStartTime(sat->GetTleEpoch());
}

SatellitePositionHelper::SatellitePositionHelper(Ptr<Satellite> sat, const JulianDate& t)
{
    SetSatellite(sat);
    SetStartTime(t);
}

void
SatellitePositionHelper::SetSatellite(Ptr<Satellite> sat)
{
    m_satellite = sat;
}
void
SatellitePositionHelper::SetStartTime(const JulianDate& t)
{
    m_startTime = t;
}

bool
SatellitePositionHelper::IsInitialized(void) const
{
    return m_satellite != nullptr;
}

Vector3D
SatellitePositionHelper::GetPosition(void) const
{
    if (!IsInitialized())
        return Vector3D(0, 0, 0);
    //std::cout << "GetPosition: " << m_satellite->GetPosition(m_startTime + Simulator::Now()) << std::endl;  
    return m_satellite->GetPosition(m_startTime + Simulator::Now());
}

Vector3D
SatellitePositionHelper::GetVelocity(void) const
{
    if (!IsInitialized())
        return Vector3D(0, 0, 0);
    return m_satellite->GetVelocity(m_startTime + Simulator::Now());
}

Ptr<Satellite>
SatellitePositionHelper::GetSatellite(void) const
{
    return m_satellite;
}

JulianDate
SatellitePositionHelper::GetStartTime(void) const
{
    return m_startTime;
}

std::ostream&
operator<<(std::ostream& os, const SatellitePositionHelper& satellitePositionHelper)
{
    if (satellitePositionHelper.IsInitialized())
    {
        os << satellitePositionHelper.GetSatellite()->GetTleInfo().first << "|"
           << satellitePositionHelper.GetSatellite()->GetTleInfo().second << "|"
           << satellitePositionHelper.GetStartTime().ToString();
    }
    else
    {
        os << "satellite not yet initialized";
    }
    return os;
}

std::istream&
operator>>(std::istream& is, SatellitePositionHelper& satellitePositionHelper)
{
    std::string str;
    is >> str;
    std::istringstream tokenStream(str);
    std::vector<std::string> tokens;
    std::string token;
    while (std::getline(tokenStream, token, '|'))
        tokens.push_back(token);

    std::string tle1, tle2, time;
    time = tokens.back();
    tokens.pop_back();
    tle2 = tokens.back();
    tokens.pop_back();
    tle1 = tokens.back();
    tokens.pop_back();

    Ptr<Satellite> satellite = CreateObject<Satellite>();
    satellite->SetTleInfo(tle1, tle2);
    satellitePositionHelper.SetSatellite(satellite);

    JulianDate startTime = JulianDate();
    startTime.SetDate(time, DateTime::TimeSystem::UTC);
    satellitePositionHelper.SetStartTime(startTime);

    return is;
}
} // namespace ns3
