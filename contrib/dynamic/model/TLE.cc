//
// Created by kuxia on 24-11-14.
//
#include "TLE.h"
NodeContainer
TLE_read(std::string filename)
{
    NodeContainer Satellites;
    int count = 0;

    std::ifstream TLE_file(filename);
    if (!TLE_file)
    {
        std::cerr << "Failed to open file." << std::endl;
        return Satellites;
    }

    std::string line1, line2;
    while (std::getline(TLE_file, line1) && std::getline(TLE_file, line2))
        count++;

    TLE_file.clear();
    TLE_file.seekg(0L, std::ios::beg);
    Satellites.Create(count);
    MobilityHelper mobility;

    count = 0;
    while (std::getline(TLE_file, line1) && std::getline(TLE_file, line2))
    {
        Ptr<Satellite> satellite = CreateObject<Satellite>();
        satellite->SetTleInfo(line1, line2);
        mobility.SetMobilityModel("ns3::SatellitePositionMobilityModel",
                                  "SatellitePositionHelper",
                                  SatellitePositionHelperValue(SatellitePositionHelper(satellite)));
        mobility.Install(Satellites.Get(count));
        count++;
    }

    TLE_file.close();

    return Satellites;
}