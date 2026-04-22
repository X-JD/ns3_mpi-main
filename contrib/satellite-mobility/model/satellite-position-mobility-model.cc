#include "satellite-position-mobility-model.h"

#include "satellite.h"

#include "ns3/log.h"
#include "ns3/mobility-model.h"
#include "ns3/ptr.h"
#include "ns3/type-id.h"

namespace ns3
{
NS_LOG_COMPONENT_DEFINE("SatellitePositionMobilityModel");
NS_OBJECT_ENSURE_REGISTERED(SatellitePositionMobilityModel);

TypeId
SatellitePositionMobilityModel::GetTypeId(void)
{
    static TypeId tid =
        TypeId("ns3::SatellitePositionMobilityModel")
            .SetParent<MobilityModel>()
            .SetGroupName("Mobility")
            .AddConstructor<SatellitePositionMobilityModel>()
            .AddAttribute(
                "SatellitePositionHelper",
                "The satellite position helper that holds the satellite reference of this node",
                SatellitePositionHelperValue(SatellitePositionHelper()),
                MakeSatellitePositionHelperAccessor(&SatellitePositionMobilityModel::m_helper),
                MakeSatellitePositionHelperChecker());

    return tid;
}

SatellitePositionMobilityModel::SatellitePositionMobilityModel(void)
{
}

SatellitePositionMobilityModel::~SatellitePositionMobilityModel(void)
{
}

bool
SatellitePositionMobilityModel::IsInitialized(void) const
{
    return m_helper.IsInitialized();
}

Ptr<Satellite>
SatellitePositionMobilityModel::GetSatellite(void) const
{
    return m_helper.GetSatellite();
}

JulianDate
SatellitePositionMobilityModel::GetStartTime(void) const
{
    return m_helper.GetStartTime();
}

void
SatellitePositionMobilityModel::SetSatellite(Ptr<Satellite> sat)
{
    m_helper.SetSatellite(sat);
}

void
SatellitePositionMobilityModel::SetStartTime(const JulianDate& t)
{
    m_helper.SetStartTime(t);
}

Vector3D
SatellitePositionMobilityModel::DoGetPosition(void) const
{
    return m_helper.GetPosition();
}

void
SatellitePositionMobilityModel::DoSetPosition(const Vector3D& position)
{
    // position is not settable
}

Vector3D
SatellitePositionMobilityModel::DoGetVelocity(void) const
{
    return m_helper.GetVelocity();
}

std::string
SatellitePositionMobilityModel::GetSatelliteName(void) const
{
    if (!IsInitialized())
        return std::string();
    return m_helper.GetSatellite()->GetName();
}

std::pair<std::string, std::string>
SatellitePositionMobilityModel::GetSatelliteTleInfo(void) const
{
    if (!IsInitialized())
        return std::pair<std::string, std::string>();
    return m_helper.GetSatellite()->GetTleInfo();
}

int32_t
SatellitePositionMobilityModel::GetSatelliteNumber(void) const
{
    if (!IsInitialized())
        return -1;
    return m_helper.GetSatellite()->GetSatelliteNumber();
}

JulianDate
SatellitePositionMobilityModel::GetSatelliteTleEpoch(void) const
{
    if (!IsInitialized())
        return JulianDate(); // 可自行定义缺省值
    return m_helper.GetSatellite()->GetTleEpoch();
}

double
SatellitePositionMobilityModel::GetSatelliteInclination(void) const
{
    if (!IsInitialized())
        return 0.0;
    return m_helper.GetSatellite()->GetInclination();
}

double
SatellitePositionMobilityModel::GetSatelliteRAAN(void) const
{
    if (!IsInitialized())
        return 0.0;
    return m_helper.GetSatellite()->GetRAAN();
}

double
SatellitePositionMobilityModel::GetSatelliteEccentricity(void) const
{
    if (!IsInitialized())
        return 0.0;
    return m_helper.GetSatellite()->GetEccentricity();
}

double
SatellitePositionMobilityModel::GetSatelliteArgumentOfPerigee(void) const
{
    if (!IsInitialized())
        return 0.0;
    return m_helper.GetSatellite()->GetArgumentOfPerigee();
}

double
SatellitePositionMobilityModel::GetSatelliteMeanAnomaly(void) const
{
    if (!IsInitialized())
        return 0.0;
    return m_helper.GetSatellite()->GetMeanAnomaly();
}

double
SatellitePositionMobilityModel::GetSatelliteMeanMotion(void) const
{
    if (!IsInitialized())
        return 0.0;
    return m_helper.GetSatellite()->GetMeanMotion();
}

Time
SatellitePositionMobilityModel::GetSatelliteOrbitPeriod(void) const
{
    if (!IsInitialized())
        return Time();
    return m_helper.GetSatellite()->GetOrbitalPeriod();
}

double
SatellitePositionMobilityModel::GetSatelliteSemiMajorAxis(void) const
{
    if (!IsInitialized())
        return 0.0;
    return m_helper.GetSatellite()->GetSemiMajorAxis();
}

} // namespace ns3