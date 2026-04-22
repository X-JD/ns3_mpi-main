#include "ns3/core-module.h"
#include"ns3/topology-parameter.h"

using namespace ns3;
// TypeID 注册
TypeId
ConstellationConfig::GetTypeId()
{
    static TypeId tid = TypeId("ns3::ConstellationConfig")
        .SetParent<Object>()
        .SetGroupName("Satellite")
        .AddConstructor<ConstellationConfig>()

        .AddAttribute("DomainName",
                      "Name of the satellite constellation domain",
                      StringValue("leo"),
                      MakeStringAccessor(&ConstellationConfig::GetDomainName, &ConstellationConfig::SetDomainName),
                      MakeStringChecker())

        .AddAttribute("TleFile",
                      "TLE file name (path)",
                      StringValue("tle.txt"),
                      MakeStringAccessor(&ConstellationConfig::GetTleFile, &ConstellationConfig::SetTleFile),
                      MakeStringChecker())

        .AddAttribute("MinElevation",
                      "Minimum elevation angle (degrees)",
                      DoubleValue(25.0),
                      MakeDoubleAccessor(&ConstellationConfig::GetMinElevation, &ConstellationConfig::SetMinElevation),
                      MakeDoubleChecker<double>(0.0, 90.0))

        .AddAttribute("BeamCount",
                      "Number of beams per satellite",
                      IntegerValue(4),
                      MakeIntegerAccessor(&ConstellationConfig::GetBeamCount, &ConstellationConfig::SetBeamCount),
                      MakeIntegerChecker<int>())

        .AddAttribute("IslRate",
                      "Inter-satellite link rate (bps)",
                      IntegerValue(10000000),
                      MakeIntegerAccessor(&ConstellationConfig::GetIslRate, &ConstellationConfig::SetIslRate),
                      MakeIntegerChecker<int>())

        .AddAttribute("BeamCapacity",
                      "Beam link capacity (bps)",
                      IntegerValue(5000000),
                      MakeIntegerAccessor(&ConstellationConfig::GetBeamCapacity, &ConstellationConfig::SetBeamCapacity),
                      MakeIntegerChecker<int>())

        .AddAttribute("OrbitNum",
                      "Number of orbits",
                      UintegerValue(8),
                      MakeUintegerAccessor(&ConstellationConfig::GetOrbitNum, &ConstellationConfig::SetOrbitNum),
                      MakeUintegerChecker<uint32_t>())

        .AddAttribute("OrbitSat",
                      "Number of satellites per orbit",
                      UintegerValue(1),
                      MakeUintegerAccessor(&ConstellationConfig::GetOrbitSat, &ConstellationConfig::SetOrbitSat),
                      MakeUintegerChecker<uint32_t>())

        .AddAttribute("PhaseFactor",
                      "Orbit phase factor",
                      UintegerValue(0),
                      MakeUintegerAccessor(&ConstellationConfig::GetPhaseFactor, &ConstellationConfig::SetPhaseFactor),
                      MakeUintegerChecker<uint32_t>());

    return tid;
}