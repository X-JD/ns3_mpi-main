#include "graph.h"

#include "ground-station.h"
#include "visible.h"

#include "ns3/satellite-position-mobility-model.h"
#include "ns3/simulator.h"
#include "ns3/vector-extensions.h"
#include "ns3/vector.h"
#include "ns3/geographic-positions.h"

#include <algorithm>
#include <iostream>
#include <fstream>
#include <limits>
#include <queue>
#include <unordered_map>
#include <vector>

using namespace ns3;

const double ISL_max_length = 1000000000.0;
const double sat_visible_angle = M_PI/ 3.0;
// const double GS_visible_angle = 0.35
const bool kWriteAdjacencyList = false; // Set true to dump adjacency lists.

namespace {

std::vector<int>
BuildInterOrbitSelectedOffsets(int numOrbitSatellites, int interOrbitLinkCount)
{
    std::vector<int> selectedOffsets;
    if (numOrbitSatellites <= 0)
    {
        return selectedOffsets;
    }

    int targetCount = std::max(1, interOrbitLinkCount);
    targetCount = std::min(targetCount, numOrbitSatellites);
    selectedOffsets.reserve(targetCount);

    if (targetCount == numOrbitSatellites)
    {
        for (int i = 0; i < numOrbitSatellites; ++i)
        {
            selectedOffsets.push_back(i);
        }
        return selectedOffsets;
    }

    for (int i = 0; i < targetCount; ++i)
    {
        int offset = (i * numOrbitSatellites) / targetCount;
        if (selectedOffsets.empty() || selectedOffsets.back() != offset)
        {
            selectedOffsets.push_back(offset);
        }
    }

    return selectedOffsets;
}

} // namespace

// 给定卫星位置、地面用户位置、信关站位置、地面用户可视角度、信关站可视角度，生成图
Graph
GenerateGraph(const std::vector<Vector3D>& satellites,
              const std::vector<Vector3D>& GroundUsers,
              const std::vector<Vector3D>& Gateways,
              const Vector3D& NOCC,
              const int num_orbits,
              const int num_orbit_satellites,
              const int phase_factor,
              const std::vector<double>& GroundUser_visible_angles,
              const std::vector<double>& Gateway_visible_angles)
{
    int numSatellites = satellites.size();
    int numGroundUsers = GroundUsers.size();
    int numGateways = Gateways.size();
    if (numSatellites != num_orbits * num_orbit_satellites)
    {
        std::cerr << "The number of satellites is not equal to the number of orbits times the "
                     "number of orbit satellites."
                  << std::endl;
        return Graph(0);
    }
    if (numSatellites == 0 || numGroundUsers == 0 || numGateways == 0)
    {
        if (numSatellites == 0)
            std::cerr << "The number of satellites is 0." << std::endl;
        if (numGroundUsers == 0)
            std::cerr << "The number of ground users is 0." << std::endl;
        if (numGateways == 0)
            std::cerr << "The number of gateways is 0." << std::endl;
        return Graph(0);
    }
    Graph graph(numSatellites + numGroundUsers + numGateways + 1);

    // 卫星之间连接(每颗卫星连接：相邻轨道面对应位置的两颗卫星，以及同轨道面的相邻两颗卫星)
    if (num_orbits > 1) // 相邻轨道面对应位置的两颗卫星
        for (int i = 0; i < numSatellites; i++)
        {
            int temp = num_orbit_satellites * (num_orbits - 1);
            int sat_1 =
                (i < num_orbit_satellites) // 第一个轨道面上的卫星
                    ? ((i + num_orbit_satellites - phase_factor) % num_orbit_satellites + temp)
                    : (i - num_orbit_satellites);
            int sat_2 = (i >= temp) // 最后一个轨道面上的卫星
                            ? ((i % num_orbit_satellites + phase_factor) % num_orbit_satellites)
                            : (i + num_orbit_satellites);
            double distance_3 = Magnitude(satellites[i] - satellites[sat_1]);
            if (Sat_Sat_Visible(satellites[i], satellites[sat_1], ISL_max_length))
            {
                graph.addEdge(i, sat_1, distance_3);
                graph.addSatEdge(i, sat_1, distance_3);
            }
            double distance_4 = Magnitude(satellites[i] - satellites[sat_2]);
            if (Sat_Sat_Visible(satellites[i], satellites[sat_2], ISL_max_length))
            {
                graph.addEdge(i, sat_2, distance_4);
                graph.addSatEdge(i, sat_2, distance_4);
            }
        }
    if (num_orbit_satellites > 1) // 同轨道面的相邻两颗卫星
        for (int i = 0; i < numSatellites; i++)
        {
            int sat_3 = ((i % num_orbit_satellites) == 0) // 轨道面上编号最小的卫星
                            ? (i - 1 + num_orbit_satellites)
                            : (i - 1);
            int sat_4 =
                ((i % num_orbit_satellites) == num_orbit_satellites - 1) // 轨道面上编号最大的卫星
                    ? (i + 1 - num_orbit_satellites)
                    : (i + 1);
            double distance_1 = Magnitude(satellites[i] - satellites[sat_3]);
            if (Sat_Sat_Visible(satellites[i], satellites[sat_3], ISL_max_length))
            {
                graph.addEdge(i, sat_3, distance_1);
                graph.addSatEdge(i, sat_3, distance_1);
            }
            double distance_2 = Magnitude(satellites[i] - satellites[sat_4]);
            if (Sat_Sat_Visible(satellites[i], satellites[sat_4], ISL_max_length))
            {
                graph.addEdge(i, sat_4, distance_2);
                graph.addSatEdge(i, sat_4, distance_2);
            }

            //     double distance_3 = std::numeric_limits<double>::infinity();
            //     double distance_4 = std::numeric_limits<double>::infinity();
            //     int orbit_index = i / num_orbit_satellites;
            //     int temp3_left = (orbit_index == 0) ? (numSatellites - num_orbit_satellites) :
            //     ((orbit_index - 1) * num_orbit_satellites); int temp3_right =
            //         (orbit_index == 0) ? (numSatellites - 1) : (orbit_index *
            //         num_orbit_satellites - 1);
            //     for (int temp3 = temp3_left; temp3 <= temp3_right; temp3++)
            //     {
            //         double temp_dist = Magnitude(satellites[i] - satellites[temp3]);
            //         if (temp_dist < distance_3)
            //         {
            //             distance_3 = temp_dist;
            //             sat_1 = temp3;
            //         }
            //     }
            //     int temp4_left =
            //         (orbit_index == num_orbits - 1) ? 0 : ((orbit_index + 1) *
            //         num_orbit_satellites);
            //     int temp4_right = (orbit_index == num_orbits - 1) ? (num_orbit_satellites - 1) :
            //     ((orbit_index + 2) * num_orbit_satellites - 1); for (int temp4 = temp4_left;
            //     temp4 <= temp4_right; temp4++)
            //     {
            //         double temp_dist = Magnitude(satellites[i] - satellites[temp4]);
            //         if (temp_dist < distance_4)
            //         {
            //             distance_4 = temp_dist;
            //             sat_2 = temp4;
            //         }
            //     }
            //     if (Sat_Sat_Visible(satellites[i], satellites[sat_1], ISL_max_length))
            //     graph.addEdge(i, sat_1, distance_3); if (Sat_Sat_Visible(satellites[i],
            //     satellites[sat_2], ISL_max_length)) graph.addEdge(i, sat_2, distance_4);
        }
    // 地面用户连接最近的可见卫星
    for (int i = 0; i < numGroundUsers; i++)
    {
        int groundIndex = numSatellites + i;
        double distance = std::numeric_limits<double>::infinity();
        int satIndex = -1;
        for (int j = 0; j < numSatellites; j++)
        {
            double temp_distance = Magnitude(satellites[j] - GroundUsers[i]);
            if (temp_distance < distance && Sat_GS_Visible(satellites[j],
                                                           GroundUsers[i],
                                                           sat_visible_angle,
                                                           GroundUser_visible_angles[i]))
            {
                distance = temp_distance;
                satIndex = j;
            }
        }
        if (satIndex != -1)
        {
            graph.addEdge(satIndex, groundIndex, distance);
            graph.addEdge(groundIndex, satIndex, distance);

            // 将地面用户与卫星的连接关系存储到 userToSatelliteMap
            graph.UserToSatelliteMap[groundIndex - numSatellites] = satIndex;
        }
    }
    // 信关站和卫星相连（每颗卫星连接至多两个相邻的信关站，每个信关站至多连接一个卫星）
    std::vector<int> sat_flag(numSatellites,0);
    for (int i = 0; i < numGateways; i++)
    {
        double distance_min = std::numeric_limits<double>::infinity(); // 卫星到最近的信关站的距离
        int sat_index = -1;                                            // 最近的卫星
        for (int j = 0; j < numSatellites; j++)
        {
            double temp_distance = Magnitude(satellites[j] - Gateways[i]);
            if (temp_distance < distance_min && sat_flag[j] <= 1)
            {
                distance_min = temp_distance;
                sat_index = j;
            }
        }
        if (sat_index != -1)
        {
            graph.addEdge(sat_index, numSatellites + numGroundUsers + i, distance_min);
            graph.addEdge(numSatellites + numGroundUsers + i, sat_index, distance_min);
            graph.addSatEdge(sat_index, numSatellites + numGroundUsers + i, distance_min);
            graph.addSatEdge(numSatellites + numGroundUsers + i, sat_index, distance_min);
            sat_flag[sat_index]++;

            graph.GatewayToSatelliteMap[i] = sat_index;
        }
    }
    // NOCC连接所有信关站
    for (int i = 0; i < numGateways; i++)
    {
        double distance = Magnitude(NOCC - Gateways[i]) + 50000000.0;
        graph.addEdge(numSatellites + numGroundUsers + numGateways,
                      numSatellites + numGroundUsers + i,
                      distance);
        graph.addEdge(numSatellites + numGroundUsers + i,
                      numSatellites + numGroundUsers + numGateways,
                      distance);
    }
    Time now = Simulator::Now();
    // if(static_cast<int>(now.GetSeconds() - 10) % 600 == 0)
    if (kWriteAdjacencyList)
    {
        // 打印邻接表到文件
        std::ofstream outFile;
        {
            // 使用 NS3 的仿真时间生成唯一文件名
            std::string filename = "graph_adjacency_list_" + std::to_string(now.GetSeconds()) + "s.txt";
            outFile.open(filename);
            if (outFile.is_open())
            {
                outFile << "Graph Adjacency List:" << std::endl;
                outFile << "Node positions (Latitude, Longitude, Altitude):" << std::endl;
                
                // 打印卫星节点位置
                for (int i = 0; i < numSatellites; i++)
                {
                    Vector pos(satellites[i].x, satellites[i].y, satellites[i].z);
                    // Vector geo = GeographicPositions::CartesianToGeographicCoordinates(pos, GeographicPositions::WGS84);
                    outFile << "Satellite " << i << ": x = " << pos.x << ", y = " << pos.y << ", z = " << pos.z << std::endl;
                }
                
                // // 打印地面用户位置
                // for (int i = 0; i < numGroundUsers; i++)
                // {
                //     Vector pos(GroundUsers[i].x, GroundUsers[i].y, GroundUsers[i].z);
                //     // Vector geo = GeographicPositions::CartesianToGeographicCoordinates(pos, GeographicPositions::WGS84);
                //     // outFile << "Ground User " << i << ": Lat=" << geo.x << "°, Lon=" << geo.y << "°, Alt=" << geo.z << "m" << std::endl;
                // }
                
                // // 打印信关站位置
                // for (int i = 0; i < numGateways; i++)
                // {
                //     Vector pos(Gateways[i].x, Gateways[i].y, Gateways[i].z);
                //     Vector geo = GeographicPositions::CartesianToGeographicCoordinates(pos, GeographicPositions::WGS84);
                //     outFile << "Gateway " << i << ": Lat=" << geo.x << "°, Lon=" << geo.y << "°, Alt=" << geo.z << "m" << std::endl;
                // }
                
                // // 打印NOCC位置
                // Vector noccPos(NOCC.x, NOCC.y, NOCC.z);
                // Vector noccGeo = GeographicPositions::CartesianToGeographicCoordinates(noccPos, GeographicPositions::WGS84);
                // outFile << "NOCC: Lat=" << noccGeo.x << "°, Lon=" << noccGeo.y << "°, Alt=" << noccGeo.z << "m" << std::endl;
                
                outFile << std::endl << "Adjacency List:" << std::endl;
                for (int i = 0; i < graph.size(); ++i) // 使用 graph.size() 获取节点数量
                {
                    outFile << "Node " << i << ":";
                    for (const auto& neighbor : graph.getNeighbors(i)) // 使用 graph.getNeighbors(i) 获取邻居
                    {
                        outFile << " -> (Node " << neighbor.first << ", Weight " << neighbor.second << ")";
                        // neighbor.first 是目标节点，neighbor.second 是边的权重
                    }
                    outFile << std::endl;
                }
                outFile.close();
                // std::cout << "Adjacency list written to file: " << filename << std::endl;
            }
            else
            {
                std::cerr << "Failed to open file for writing adjacency list." << std::endl;
            }
        }
    }


    return graph;
}

// 给定卫星节点、地面用户节点、信关站节点，自行获取位置和可视角度，生成图
Graph
GenerateGraph(const NodeContainer& satellites,
              const NodeContainer& GroundUsers,
              const NodeContainer& Gateways,
              const NodeContainer& NOCC,
              const int num_orbits,
              const int num_orbit_satellites,
              const int phase_factor)
{
    std::vector<Vector3D> satellitePositions;
    for (uint32_t i = 0; i < satellites.GetN(); i++)
        satellitePositions.push_back(
            satellites.Get(i)->GetObject<SatellitePositionMobilityModel>()->GetPosition());

    std::vector<Vector3D> GroundUserPositions;
    std::vector<double> GroundUser_visible_angles;
    for (uint32_t i = 0; i < GroundUsers.GetN(); i++)
    {
        GroundUserPositions.push_back(
            GroundUsers.Get(i)->GetObject<MobilityModel>()->GetPosition());
        GroundUser_visible_angles.push_back(
            (90.0 - GroundUsers.Get(i)->GetObject<GroundStation>()->GetMinElevationAngle()) * M_PI /
            180.0);
    }

    std::vector<Vector3D> GatewayPositions;
    std::vector<double> Gateway_visible_angles;
    for (uint32_t i = 0; i < Gateways.GetN(); i++)
    {
        GatewayPositions.push_back(Gateways.Get(i)->GetObject<MobilityModel>()->GetPosition());
        Gateway_visible_angles.push_back(
            (90.0 - Gateways.Get(i)->GetObject<GroundStation>()->GetMinElevationAngle()) * M_PI /
            180.0);
    }

    Vector3D NOCCPosition = NOCC.Get(0)->GetObject<MobilityModel>()->GetPosition();

    return GenerateGraph(satellitePositions,
                         GroundUserPositions,
                         GatewayPositions,
                         NOCCPosition,
                         num_orbits,
                         num_orbit_satellites,
                         phase_factor,
                         GroundUser_visible_angles,
                         Gateway_visible_angles);
}

// 给定卫星节点、地面用户节点、信关站节点、儒略时间，自行获取给定时间的位置，生成图
Graph
GenerateGraph(const NodeContainer& satellites,
              const NodeContainer& GroundUsers,
              const NodeContainer& Gateways,
              const NodeContainer& NOCC,
              const int num_orbits,
              const int num_orbit_satellites,
              const int phase_factor,
              const JulianDate& JulianTime)
{
    std::vector<Vector3D> satellitePositions;
    for (uint32_t i = 0; i < satellites.GetN(); i++)
        satellitePositions.push_back(satellites.Get(i)
                                         ->GetObject<SatellitePositionMobilityModel>()
                                         ->GetSatellite()
                                         ->GetPosition(JulianTime));

    std::vector<Vector3D> GroundUserPositions;
    std::vector<double> GroundUser_visible_angles;
    for (uint32_t i = 0; i < GroundUsers.GetN(); i++)
    {
        GroundUserPositions.push_back(
            GroundUsers.Get(i)->GetObject<MobilityModel>()->GetPosition());
        GroundUser_visible_angles.push_back(
            (90.0 - GroundUsers.Get(i)->GetObject<GroundStation>()->GetMinElevationAngle()) * M_PI /
            180.0);
    }

    std::vector<Vector3D> GatewayPositions;
    std::vector<double> Gateway_visible_angles;
    for (uint32_t i = 0; i < Gateways.GetN(); i++)
    {
        GatewayPositions.push_back(Gateways.Get(i)->GetObject<MobilityModel>()->GetPosition());
        Gateway_visible_angles.push_back(
            (90.0 - Gateways.Get(i)->GetObject<GroundStation>()->GetMinElevationAngle()) * M_PI /
            180.0);
    }

    Vector3D NOCCPosition = NOCC.Get(0)->GetObject<MobilityModel>()->GetPosition();

    return GenerateGraph(satellitePositions,
                         GroundUserPositions,
                         GatewayPositions,
                         NOCCPosition,
                         num_orbits,
                         num_orbit_satellites,
                         phase_factor,
                         GroundUser_visible_angles,
                         Gateway_visible_angles);
}

// 给定卫星节点、地面用户节点、信关站节点、距仿真开始的时间，自行获取给定时间的位置，生成图
Graph
GenerateGraph(const NodeContainer& satellites,
              const NodeContainer& GroundUsers,
              const NodeContainer& Gateways,
              const NodeContainer& NOCC,
              const int num_orbits,
              const int num_orbit_satellites,
              const int phase_factor,
              const Time& time = Simulator::Now())
{
    JulianDate JulianTime =
        satellites.Get(0)->GetObject<SatellitePositionMobilityModel>()->GetStartTime() + time;

    return GenerateGraph(satellites,
                         GroundUsers,
                         Gateways,
                         NOCC,
                         num_orbits,
                         num_orbit_satellites,
                         phase_factor,
                         JulianTime);
}

// 根据星座配置生成仅包含卫星的图（不连接用户和信关站）
Graph
GenerateConstellationGraph(const NodeContainer& satellites,
                           const ConstellationConfig& constellation)
{
    int numSatellites = satellites.GetN();
    int num_orbits = constellation.orbitNum;
    int num_orbit_satellites = constellation.orbitSat;
    int phase_factor = constellation.phaseFactor;
    
    if (numSatellites != num_orbits * num_orbit_satellites)
    {
        std::cerr << "The number of satellites is not equal to the number of orbits times the "
                     "number of orbit satellites."
                  << std::endl;
        return Graph(0);
    }
    
    if (numSatellites == 0)
    {
        std::cerr << "The number of satellites is 0." << std::endl;
        return Graph(0);
    }
    
    // 获取所有卫星节点的实际ID
    std::vector<uint32_t> satelliteIds;
    for (uint32_t i = 0; i < satellites.GetN(); i++)
    {
        satelliteIds.push_back(satellites.Get(i)->GetId());
    }
    
    // 找到最大节点ID，用于确定图的大小
    uint32_t maxNodeId = 0;
    for (uint32_t id : satelliteIds)
    {
        if (id > maxNodeId) maxNodeId = id;
    }
    
    // 创建图，大小为最大节点ID + 1
    Graph graph(maxNodeId + 1);
    
    // 获取卫星位置信息
    std::vector<Vector3D> satellitePositions;
    for (uint32_t i = 0; i < satellites.GetN(); i++)
    {
        satellitePositions.push_back(
            satellites.Get(i)->GetObject<SatellitePositionMobilityModel>()->GetPosition());
    }
    
    // 卫星之间连接(每颗卫星连接：相邻轨道面对应位置的两颗卫星，以及同轨道面的相邻两颗卫星)
    if (num_orbits > 1) // 相邻轨道面对应位置的两颗卫星
    {
        for (int i = 0; i < numSatellites; i++)
        {
            int temp = num_orbit_satellites * (num_orbits - 1);
            int sat_1 =
                (i < num_orbit_satellites) // 第一个轨道面上的卫星
                    ? ((i + num_orbit_satellites - phase_factor) % num_orbit_satellites + temp)
                    : (i - num_orbit_satellites);
            int sat_2 = (i >= temp) // 最后一个轨道面上的卫星
                            ? ((i % num_orbit_satellites + phase_factor) % num_orbit_satellites)
                            : (i + num_orbit_satellites);
            
            // 使用实际节点ID
            uint32_t nodeId1 = satelliteIds[i];
            uint32_t nodeId2 = satelliteIds[sat_1];
            uint32_t nodeId3 = satelliteIds[sat_2];
            
            double distance_3 = Magnitude(satellitePositions[i] - satellitePositions[sat_1]);
            if (Sat_Sat_Visible(satellitePositions[i], satellitePositions[sat_1], ISL_max_length))
            {
                graph.addEdge(nodeId1, nodeId2, distance_3);
                graph.addSatEdge(nodeId1, nodeId2, distance_3);
            }
            double distance_4 = Magnitude(satellitePositions[i] - satellitePositions[sat_2]);
            if (Sat_Sat_Visible(satellitePositions[i], satellitePositions[sat_2], ISL_max_length))
            {
                graph.addEdge(nodeId1, nodeId3, distance_4);
                graph.addSatEdge(nodeId1, nodeId3, distance_4);
            }
        }
    }
    
    if (num_orbit_satellites > 1) // 同轨道面的相邻两颗卫星
    {
        for (int i = 0; i < numSatellites; i++)
        {
            int sat_3 = ((i % num_orbit_satellites) == 0) // 轨道面上编号最小的卫星
                            ? (i - 1 + num_orbit_satellites)
                            : (i - 1);
            int sat_4 =
                ((i % num_orbit_satellites) == num_orbit_satellites - 1) // 轨道面上编号最大的卫星
                    ? (i + 1 - num_orbit_satellites)
                    : (i + 1);
            
            // 使用实际节点ID
            uint32_t nodeId1 = satelliteIds[i];
            uint32_t nodeId3 = satelliteIds[sat_3];
            uint32_t nodeId4 = satelliteIds[sat_4];
            
            double distance_1 = Magnitude(satellitePositions[i] - satellitePositions[sat_3]);
            if (Sat_Sat_Visible(satellitePositions[i], satellitePositions[sat_3], ISL_max_length))
            {
                graph.addEdge(nodeId1, nodeId3, distance_1);
                graph.addSatEdge(nodeId1, nodeId3, distance_1);
            }
            double distance_2 = Magnitude(satellitePositions[i] - satellitePositions[sat_4]);
            if (Sat_Sat_Visible(satellitePositions[i], satellitePositions[sat_4], ISL_max_length))
            {
                graph.addEdge(nodeId1, nodeId4, distance_2);
                graph.addSatEdge(nodeId1, nodeId4, distance_2);
            }
        }
    }
    
    Time now = Simulator::Now();
    if (kWriteAdjacencyList)
    {
        // 打印邻接表到文件
        std::ofstream outFile;
        {
            // 使用 NS3 的仿真时间和星座名称生成唯一文件名
            std::string filename = "constellation_graph_" + constellation.domainName + "_" + 
                                 std::to_string(now.GetSeconds()) + "s.txt";
            outFile.open(filename);
            if (outFile.is_open())
            {
                outFile << "Constellation Graph Adjacency List (" << constellation.domainName << "):" << std::endl;
                outFile << "Using actual Node IDs (not array indices)" << std::endl;
                for (uint32_t nodeId : satelliteIds)
                {
                    const auto& neighbors = graph.getNeighbors(nodeId);
                    if (!neighbors.empty())
                    {
                        outFile << "Satellite Node " << nodeId << ":";
                        for (const auto& neighbor : neighbors)
                        {
                            outFile << " -> (Satellite Node " << neighbor.first << ", Distance " << neighbor.second << "m)";
                        }
                        outFile << std::endl;
                    }
                }
                outFile.close();
            }
            else
            {
                std::cerr << "Failed to open file for writing constellation adjacency list." << std::endl;
            }
        }
    }
    
    return graph;
}

// 根据星座配置生成仅包含卫星和信关站的图
Graph
GenerateConstellationGraph(const NodeContainer& satellites,
                           const NodeContainer& Gateways,
                           const ConstellationConfig& constellation)
{
    int numSatellites = satellites.GetN();
    int num_orbits = constellation.orbitNum;
    int num_orbit_satellites = constellation.orbitSat;
    int phase_factor = constellation.phaseFactor;

    if (numSatellites != num_orbits * num_orbit_satellites)
    {
        std::cerr << "The number of satellites is not equal to the number of orbits times the "
                     "number of orbit satellites."
                  << std::endl;
        return Graph(0);
    }

    if (numSatellites == 0)
    {
        std::cerr << "The number of satellites is 0." << std::endl;
        return Graph(0);
    }

    std::vector<uint32_t> satelliteIds;
    for (uint32_t i = 0; i < satellites.GetN(); i++)
    {
        satelliteIds.push_back(satellites.Get(i)->GetId());
    }
    std::vector<uint32_t> gatewayIds;
    for (uint32_t i = 0; i < Gateways.GetN(); i++)
    {
        gatewayIds.push_back(Gateways.Get(i)->GetId());
    }

    uint32_t maxNodeId = 0;
    for (uint32_t id : satelliteIds)
    {
        if (id > maxNodeId) maxNodeId = id;
    }
    for (uint32_t id : gatewayIds)
    {
        if (id > maxNodeId) maxNodeId = id;
    }

    Graph graph(maxNodeId + 1);

    std::vector<Vector3D> satellitePositions;
    for (uint32_t i = 0; i < satellites.GetN(); i++)
    {
        satellitePositions.push_back(
            satellites.Get(i)->GetObject<SatellitePositionMobilityModel>()->GetPosition());
    }

    if (num_orbits > 1 && constellation.ISL_Inter_Orbit)
    {
        for (int i = 0; i < numSatellites; i++)
        {
            int temp = num_orbit_satellites * (num_orbits - 1);
            int sat_1 =
                (i < num_orbit_satellites)
                    ? ((i + num_orbit_satellites - phase_factor) % num_orbit_satellites + temp)
                    : (i - num_orbit_satellites);
            int sat_2 = (i >= temp)
                            ? ((i % num_orbit_satellites + phase_factor) % num_orbit_satellites)
                            : (i + num_orbit_satellites);

            uint32_t nodeId1 = satelliteIds[i];
            uint32_t nodeId2 = satelliteIds[sat_1];
            uint32_t nodeId3 = satelliteIds[sat_2];

            double distance_3 = Magnitude(satellitePositions[i] - satellitePositions[sat_1]);
            if (Sat_Sat_Visible(satellitePositions[i], satellitePositions[sat_1], ISL_max_length))
            {
                graph.addEdge(nodeId1, nodeId2, distance_3);
                graph.addSatEdge(nodeId1, nodeId2, distance_3);
            }
            double distance_4 = Magnitude(satellitePositions[i] - satellitePositions[sat_2]);
            if (Sat_Sat_Visible(satellitePositions[i], satellitePositions[sat_2], ISL_max_length))
            {
                graph.addEdge(nodeId1, nodeId3, distance_4);
                graph.addSatEdge(nodeId1, nodeId3, distance_4);
            }
        }
    }

    if (num_orbit_satellites > 1 && constellation.ISL_Inner_Orbit)
    {
        for (int i = 0; i < numSatellites; i++)
        {
            int sat_3 = ((i % num_orbit_satellites) == 0)
                            ? (i - 1 + num_orbit_satellites)
                            : (i - 1);
            int sat_4 =
                ((i % num_orbit_satellites) == num_orbit_satellites - 1)
                    ? (i + 1 - num_orbit_satellites)
                    : (i + 1);

            uint32_t nodeId1 = satelliteIds[i];
            uint32_t nodeId3 = satelliteIds[sat_3];
            uint32_t nodeId4 = satelliteIds[sat_4];

            double distance_1 = Magnitude(satellitePositions[i] - satellitePositions[sat_3]);
            if (Sat_Sat_Visible(satellitePositions[i], satellitePositions[sat_3], ISL_max_length))
            {
                graph.addEdge(nodeId1, nodeId3, distance_1);
                graph.addSatEdge(nodeId1, nodeId3, distance_1);
            }
            double distance_2 = Magnitude(satellitePositions[i] - satellitePositions[sat_4]);
            if (Sat_Sat_Visible(satellitePositions[i], satellitePositions[sat_4], ISL_max_length))
            {
                graph.addEdge(nodeId1, nodeId4, distance_2);
                graph.addSatEdge(nodeId1, nodeId4, distance_2);
            }
        }
    }

    std::vector<int> sat_flag(numSatellites, 0);
    for (uint32_t i = 0; i < Gateways.GetN(); i++)
    {
        uint32_t gatewayId = gatewayIds[i];
        double distance_min = std::numeric_limits<double>::infinity();
        int sat_index = -1;
        for (int j = 0; j < numSatellites; j++)
        {
            double temp_distance = Magnitude(satellitePositions[j] -
                                             Gateways.Get(i)->GetObject<MobilityModel>()->GetPosition());
            if (temp_distance < distance_min && sat_flag[j] <= 1)
            {
                distance_min = temp_distance;
                sat_index = j;
            }
        }
        if (sat_index != -1)
        {
            uint32_t satelliteId = satelliteIds[sat_index];
            graph.addEdge(satelliteId, gatewayId, distance_min);
            graph.addEdge(gatewayId, satelliteId, distance_min);
            graph.addSatEdge(satelliteId, gatewayId, distance_min);
            graph.addSatEdge(gatewayId, satelliteId, distance_min);
            sat_flag[sat_index]++;

            graph.GatewayToSatelliteMap[gatewayId] = satelliteId;
        }
    }

    if (kWriteAdjacencyList)
    {
        std::ofstream outFile;
        std::string filename = "constellation_graph_" + constellation.domainName + "_" +
                               std::to_string(Simulator::Now().GetSeconds()) + "s.txt";
        outFile.open(filename);
        if (outFile.is_open())
        {
            outFile << "Constellation Graph Adjacency List (" << constellation.domainName << "):"
                    << std::endl;
            outFile << "Using actual Node IDs (not array indices)" << std::endl;
            for (int i = 0; i < graph.size(); ++i)
            {
                const auto& neighbors = graph.getNeighbors(i);
                if (!neighbors.empty())
                {
                    outFile << "Node " << i << ":";
                    for (const auto& neighbor : neighbors)
                    {
                        outFile << " -> (Node " << neighbor.first << ", Weight "
                                << neighbor.second << ")";
                    }
                    outFile << std::endl;
                }
            }
            outFile.close();
        }
        else
        {
            std::cerr << "Failed to open file for writing constellation adjacency list."
                      << std::endl;
        }
    }

    return graph;
}

// 根据星座配置生成卫星+用户+信关站的图
Graph
GenerateConstellationGraphWithUsers(const NodeContainer& satellites,
                                    const NodeContainer& GroundUsers,
                                    const NodeContainer& Gateways,
                                    const ConstellationConfig& constellation)
{
    int numSatellites = satellites.GetN();
    int num_orbits = constellation.orbitNum;
    int num_orbit_satellites = constellation.orbitSat;
    int phase_factor = constellation.phaseFactor;

    if (numSatellites != num_orbits * num_orbit_satellites)
    {
        std::cerr << "The number of satellites is not equal to the number of orbits times the "
                     "number of orbit satellites."
                  << std::endl;
        return Graph(0);
    }
    if (numSatellites == 0)
    {
        std::cerr << "The number of satellites is 0." << std::endl;
        return Graph(0);
    }

    std::vector<uint32_t> satelliteIds;
    for (uint32_t i = 0; i < satellites.GetN(); i++)
    {
        satelliteIds.push_back(satellites.Get(i)->GetId());
    }
    std::vector<uint32_t> userIds;
    for (uint32_t i = 0; i < GroundUsers.GetN(); i++)
    {
        userIds.push_back(GroundUsers.Get(i)->GetId());
    }
    std::vector<uint32_t> gatewayIds;
    for (uint32_t i = 0; i < Gateways.GetN(); i++)
    {
        gatewayIds.push_back(Gateways.Get(i)->GetId());
    }

    uint32_t maxNodeId = 0;
    for (uint32_t id : satelliteIds)
    {
        if (id > maxNodeId) maxNodeId = id;
    }
    for (uint32_t id : userIds)
    {
        if (id > maxNodeId) maxNodeId = id;
    }
    for (uint32_t id : gatewayIds)
    {
        if (id > maxNodeId) maxNodeId = id;
    }

    Graph graph(maxNodeId + 1);

    std::vector<Vector3D> satellitePositions;
    for (uint32_t i = 0; i < satellites.GetN(); i++)
    {
        satellitePositions.push_back(
            satellites.Get(i)->GetObject<SatellitePositionMobilityModel>()->GetPosition());
    }

    if (num_orbits > 1 && constellation.ISL_Inter_Orbit)
    {
        for (int i = 0; i < numSatellites; i++)
        {
            int temp = num_orbit_satellites * (num_orbits - 1);
            int sat_1 =
                (i < num_orbit_satellites)
                    ? ((i + num_orbit_satellites - phase_factor) % num_orbit_satellites + temp)
                    : (i - num_orbit_satellites);
            int sat_2 = (i >= temp)
                            ? ((i % num_orbit_satellites + phase_factor) % num_orbit_satellites)
                            : (i + num_orbit_satellites);

            uint32_t nodeId1 = satelliteIds[i];
            uint32_t nodeId2 = satelliteIds[sat_1];
            uint32_t nodeId3 = satelliteIds[sat_2];

            double distance_3 = Magnitude(satellitePositions[i] - satellitePositions[sat_1]);
            if (Sat_Sat_Visible(satellitePositions[i], satellitePositions[sat_1], ISL_max_length))
            {
                graph.addEdge(nodeId1, nodeId2, distance_3);
                graph.addSatEdge(nodeId1, nodeId2, distance_3);
            }
            double distance_4 = Magnitude(satellitePositions[i] - satellitePositions[sat_2]);
            if (Sat_Sat_Visible(satellitePositions[i], satellitePositions[sat_2], ISL_max_length))
            {
                graph.addEdge(nodeId1, nodeId3, distance_4);
                graph.addSatEdge(nodeId1, nodeId3, distance_4);
            }
        }
    }

    if (num_orbit_satellites > 1 && constellation.ISL_Inner_Orbit)
    {
        for (int i = 0; i < numSatellites; i++)
        {
            int sat_3 = ((i % num_orbit_satellites) == 0)
                            ? (i - 1 + num_orbit_satellites)
                            : (i - 1);
            int sat_4 =
                ((i % num_orbit_satellites) == num_orbit_satellites - 1)
                    ? (i + 1 - num_orbit_satellites)
                    : (i + 1);

            uint32_t nodeId1 = satelliteIds[i];
            uint32_t nodeId3 = satelliteIds[sat_3];
            uint32_t nodeId4 = satelliteIds[sat_4];

            double distance_1 = Magnitude(satellitePositions[i] - satellitePositions[sat_3]);
            if (Sat_Sat_Visible(satellitePositions[i], satellitePositions[sat_3], ISL_max_length))
            {
                graph.addEdge(nodeId1, nodeId3, distance_1);
                graph.addSatEdge(nodeId1, nodeId3, distance_1);
            }
            double distance_2 = Magnitude(satellitePositions[i] - satellitePositions[sat_4]);
            if (Sat_Sat_Visible(satellitePositions[i], satellitePositions[sat_4], ISL_max_length))
            {
                graph.addEdge(nodeId1, nodeId4, distance_2);
                graph.addSatEdge(nodeId1, nodeId4, distance_2);
            }
        }
    }

    std::vector<Vector3D> groundPositions;
    std::vector<double> groundVisibleAngles;
    for (uint32_t i = 0; i < GroundUsers.GetN(); i++)
    {
        groundPositions.push_back(
            GroundUsers.Get(i)->GetObject<MobilityModel>()->GetPosition());
        groundVisibleAngles.push_back(
            (90.0 - GroundUsers.Get(i)->GetObject<GroundStation>()->GetMinElevationAngle()) * M_PI /
            180.0);
    }

    for (uint32_t i = 0; i < GroundUsers.GetN(); i++)
    {
        uint32_t userId = userIds[i];
        double distance = std::numeric_limits<double>::infinity();
        int satIndex = -1;
        for (int j = 0; j < numSatellites; j++)
        {
            double temp_distance = Magnitude(satellitePositions[j] - groundPositions[i]);
            if (temp_distance < distance && Sat_GS_Visible(satellitePositions[j],
                                                          groundPositions[i],
                                                          sat_visible_angle,
                                                          groundVisibleAngles[i]))
            {
                distance = temp_distance;
                satIndex = j;
            }
        }
        if (satIndex != -1)
        {
            uint32_t satelliteId = satelliteIds[satIndex];
            graph.addEdge(satelliteId, userId, distance);
            graph.addEdge(userId, satelliteId, distance);
            graph.UserToSatelliteMap[userId] = satelliteId;
        }
    }

    std::vector<int> sat_flag(numSatellites, 0);
    for (uint32_t i = 0; i < Gateways.GetN(); i++)
    {
        uint32_t gatewayId = gatewayIds[i];
        double distance_min = std::numeric_limits<double>::infinity();
        int sat_index = -1;
        for (int j = 0; j < numSatellites; j++)
        {
            double temp_distance = Magnitude(satellitePositions[j] -
                                             Gateways.Get(i)->GetObject<MobilityModel>()->GetPosition());
            if (temp_distance < distance_min && sat_flag[j] <= 1)
            {
                distance_min = temp_distance;
                sat_index = j;
            }
        }
        if (sat_index != -1)
        {
            uint32_t satelliteId = satelliteIds[sat_index];
            graph.addEdge(satelliteId, gatewayId, distance_min);
            graph.addEdge(gatewayId, satelliteId, distance_min);
            graph.addSatEdge(satelliteId, gatewayId, distance_min);
            graph.addSatEdge(gatewayId, satelliteId, distance_min);
            sat_flag[sat_index]++;

            graph.GatewayToSatelliteMap[gatewayId] = satelliteId;
        }
    }

    return graph;
}

// 合并多个星座图
Graph
MergeConstellationGraphs(const std::vector<Graph>& graphs,
                         const std::vector<int>& nodeOffsets)
{
    if (graphs.size() != nodeOffsets.size())
    {
        std::cerr << "Number of graphs and node offsets must be equal." << std::endl;
        return Graph(0);
    }
    
    // 找到所有图中的最大节点ID
    int maxNodeId = 0;
    for (const auto& graph : graphs)
    {
        if (graph.size() > maxNodeId) maxNodeId = graph.size() - 1;
    }
    
    // 创建合并后的图，大小为最大节点ID + 1
    Graph mergedGraph(maxNodeId + 1);
    
    // 合并每个图的边，由于使用实际节点ID，不需要偏移
    for (size_t i = 0; i < graphs.size(); i++)
    {
        const Graph& graph = graphs[i];
        
        // 遍历图中的所有节点
        for (int node = 0; node < graph.size(); node++)
        {
            const auto& neighbors = graph.getNeighbors(node);
            for (const auto& neighbor : neighbors)
            {
                uint32_t srcNode = node;
                uint32_t dstNode = neighbor.first;
                double weight = neighbor.second;
                
                // 添加边到合并后的图
                mergedGraph.addEdge(srcNode, dstNode, weight);
                mergedGraph.addSatEdge(srcNode, dstNode, weight);
            }
        }
    }
    
    Time now = Simulator::Now();
    if (kWriteAdjacencyList)
    {
        // 打印合并后的邻接表到文件
        std::ofstream outFile;
        {
            std::string filename = "merged_constellation_graph_" + std::to_string(now.GetSeconds()) + "s.txt";
            outFile.open(filename);
            if (outFile.is_open())
            {
                outFile << "Merged Constellation Graph Adjacency List:" << std::endl;
                outFile << "Using actual Node IDs (no offset needed)" << std::endl;
                for (int i = 0; i < mergedGraph.size(); ++i)
                {
                    const auto& neighbors = mergedGraph.getNeighbors(i);
                    if (!neighbors.empty())
                    {
                        outFile << "Node " << i << ":";
                        for (const auto& neighbor : neighbors)
                        {
                            outFile << " -> (Node " << neighbor.first << ", Distance " << neighbor.second << "m)";
                        }
                        outFile << std::endl;
                    }
                }
                outFile.close();
            }
            else
            {
                std::cerr << "Failed to open file for writing merged constellation adjacency list." << std::endl;
            }
        }
    }
    
    return mergedGraph;
}

Graph
GenerateGraphDGM(const std::vector<Vector3D>& satellites,
                 const std::vector<Vector3D>& GroundUsers,
                 const std::vector<Vector3D>& Gateways,
                 const Vector3D& NOCC,
                 const ConstellationConfig& constellation)
{
    return GenerateGraphDGM(satellites,
                            GroundUsers,
                            Gateways,
                            NOCC,
                            static_cast<int>(constellation.orbitNum),
                            static_cast<int>(constellation.orbitSat),
                            static_cast<int>(constellation.phaseFactor),
                            static_cast<int>(constellation.interOrbitLinkCount));
}

Graph
GenerateGraphDGM(const std::vector<Vector3D>& satellites,
                 const std::vector<Vector3D>& GroundUsers,
                 const std::vector<Vector3D>& Gateways,
                 const Vector3D& NOCC,
                 const int num_orbits,
                 const int num_orbit_satellites,
                 const int phase_factor,
                 const int inter_orbit_link_count)
{
    (void)NOCC;
    (void)phase_factor;
    int numSatellites = satellites.size();
    int numGroundUsers = GroundUsers.size();
    int numGateways = Gateways.size();
    if (numSatellites != num_orbits * num_orbit_satellites)
    {
        std::cerr << "The number of satellites is not equal to the number of orbits times the "
                     "number of orbit satellites."
                  << std::endl;
        return Graph(0);
    }
    if (numSatellites == 0 || numGroundUsers == 0 || numGateways == 0)
    {
        if (numSatellites == 0)
            std::cerr << "The number of satellites is 0." << std::endl;
        if (numGroundUsers == 0)
            std::cerr << "The number of ground users is 0." << std::endl;
        if (numGateways == 0)
            std::cerr << "The number of gateways is 0." << std::endl;
        return Graph(0);
    }
    Graph graph(numSatellites + numGroundUsers + numGateways + 1);

    if (num_orbits > 1 && num_orbit_satellites > 0)
    {
        std::vector<int> selectedOffsets =
            BuildInterOrbitSelectedOffsets(num_orbit_satellites, inter_orbit_link_count);

        for (int orbit = 0; orbit < num_orbits; ++orbit)
        {
            int prevOrbit = (orbit == 0) ? (num_orbits - 1) : (orbit - 1);
            int nextOrbit = (orbit == num_orbits - 1) ? 0 : (orbit + 1);

            for (int offset : selectedOffsets)
            {
                int sat = orbit * num_orbit_satellites + offset;
                int satPrev = prevOrbit * num_orbit_satellites + offset;
                int satNext = nextOrbit * num_orbit_satellites + offset;

                double distancePrev = Magnitude(satellites[sat] - satellites[satPrev]);
                if (Sat_Sat_Visible(satellites[sat], satellites[satPrev], ISL_max_length))
                {
                    graph.addEdge(sat, satPrev, distancePrev);
                    graph.addSatEdge(sat, satPrev, distancePrev);
                }

                double distanceNext = Magnitude(satellites[sat] - satellites[satNext]);
                if (Sat_Sat_Visible(satellites[sat], satellites[satNext], ISL_max_length))
                {
                    graph.addEdge(sat, satNext, distanceNext);
                    graph.addSatEdge(sat, satNext, distanceNext);
                }
            }
        }
    }

    if (num_orbit_satellites > 1)
    {
        for (int i = 0; i < numSatellites; i++)
        {
            int sat_3 = ((i % num_orbit_satellites) == 0)
                            ? (i - 1 + num_orbit_satellites)
                            : (i - 1);
            int sat_4 =
                ((i % num_orbit_satellites) == num_orbit_satellites - 1)
                    ? (i + 1 - num_orbit_satellites)
                    : (i + 1);
            double distance_1 = Magnitude(satellites[i] - satellites[sat_3]);
            if (Sat_Sat_Visible(satellites[i], satellites[sat_3], ISL_max_length))
            {
                graph.addEdge(i, sat_3, distance_1);
                graph.addSatEdge(i, sat_3, distance_1);
            }
            double distance_2 = Magnitude(satellites[i] - satellites[sat_4]);
            if (Sat_Sat_Visible(satellites[i], satellites[sat_4], ISL_max_length))
            {
                graph.addEdge(i, sat_4, distance_2);
                graph.addSatEdge(i, sat_4, distance_2);
            }
        }
    }
    std::vector<double> GroundUser_visible_angles(numGroundUsers, 0.0);
    for (int i = 0; i < numGroundUsers; i++)
    {
        int groundIndex = numSatellites + i;
        double distance = std::numeric_limits<double>::infinity();
        int satIndex = -1;
        for (int j = 0; j < numSatellites; j++)
        {
            double temp_distance = Magnitude(satellites[j] - GroundUsers[i]);
            if (temp_distance < distance && Sat_GS_Visible(satellites[j],
                                                          GroundUsers[i],
                                                          sat_visible_angle,
                                                          GroundUser_visible_angles[i]))
            {
                distance = temp_distance;
                satIndex = j;
            }
        }
        if (satIndex != -1)
        {
            graph.addEdge(satIndex, groundIndex, distance);
            graph.addEdge(groundIndex, satIndex, distance);
            graph.UserToSatelliteMap[groundIndex - numSatellites] = satIndex;
        }
    }

    for (int i = 0; i < numGateways; i++)
    {
        double distance_min_1 = std::numeric_limits<double>::infinity();
        double distance_min_2 = std::numeric_limits<double>::infinity();
        int sat_index_1 = -1;
        int sat_index_2 = -1;
        for (int j = 0; j < numSatellites; j++)
        {
            double temp_distance = Magnitude(satellites[j] - Gateways[i]);
            if (temp_distance < distance_min_1)
            {
                distance_min_2 = distance_min_1;
                sat_index_2 = sat_index_1;
                distance_min_1 = temp_distance;
                sat_index_1 = j;
            }
            else if (j != sat_index_1 && temp_distance < distance_min_2)
            {
                distance_min_2 = temp_distance;
                sat_index_2 = j;
            }
        }
        if (sat_index_1 != -1)
        {
            graph.addEdge(sat_index_1, numSatellites + numGroundUsers + i, distance_min_1);
            graph.addEdge(numSatellites + numGroundUsers + i, sat_index_1, distance_min_1);
            graph.addSatEdge(sat_index_1, numSatellites + numGroundUsers + i, distance_min_1);
            graph.addSatEdge(numSatellites + numGroundUsers + i, sat_index_1, distance_min_1);
            graph.GatewayToSatelliteMap[i] = sat_index_1;
        }
        if (sat_index_2 != -1)
        {
            graph.addEdge(sat_index_2, numSatellites + numGroundUsers + i, distance_min_2);
            graph.addEdge(numSatellites + numGroundUsers + i, sat_index_2, distance_min_2);
            graph.addSatEdge(sat_index_2, numSatellites + numGroundUsers + i, distance_min_2);
            graph.addSatEdge(numSatellites + numGroundUsers + i, sat_index_2, distance_min_2);
        }
    }

    if (kWriteAdjacencyList)
    {
        std::ofstream outFile;
        std::string filename = "graph_DGM_" + std::to_string(Simulator::Now().GetSeconds()) +
                               "s.txt";
        outFile.open(filename);
        if (outFile.is_open())
        {
            outFile << "Graph Adjacency List:" << std::endl;
            for (int i = 0; i < graph.size(); ++i)
            {
                outFile << "Node " << i << ":";
                for (const auto& neighbor : graph.getNeighbors(i))
                {
                    outFile << " -> (Node " << neighbor.first << ", Weight " << neighbor.second
                            << ")";
                }
                outFile << std::endl;
            }
            outFile.close();
        }
        else
        {
            std::cerr << "Failed to open file for writing adjacency list." << std::endl;
        }
    }

    return graph;
}

Graph
GenerateGraphDGM(const NodeContainer& satellites,
                 const NodeContainer& GroundUsers,
                 const NodeContainer& Gateways,
                 const NodeContainer& NOCC,
                 const ConstellationConfig& constellation)
{
    return GenerateGraphDGM(satellites,
                            GroundUsers,
                            Gateways,
                            NOCC,
                            static_cast<int>(constellation.orbitNum),
                            static_cast<int>(constellation.orbitSat),
                            static_cast<int>(constellation.phaseFactor),
                            static_cast<int>(constellation.interOrbitLinkCount));
}

Graph
GenerateGraphDGM(const NodeContainer& satellites,
                 const NodeContainer& GroundUsers,
                 const NodeContainer& Gateways,
                 const NodeContainer& NOCC,
                 const int num_orbits,
                 const int num_orbit_satellites,
                 const int phase_factor,
                 const int inter_orbit_link_count)
{
    std::vector<Vector3D> satellitePositions;
    std::vector<uint32_t> satelliteIds;
    for (uint32_t i = 0; i < satellites.GetN(); i++)
    {
        satellitePositions.push_back(
            satellites.Get(i)->GetObject<SatellitePositionMobilityModel>()->GetPosition());
        satelliteIds.push_back(satellites.Get(i)->GetId());
    }

    std::vector<Vector3D> GroundUserPositions;
    std::vector<double> GroundUser_visible_angles;
    std::vector<uint32_t> groundUserIds;
    for (uint32_t i = 0; i < GroundUsers.GetN(); i++)
    {
        GroundUserPositions.push_back(
            GroundUsers.Get(i)->GetObject<MobilityModel>()->GetPosition());
        GroundUser_visible_angles.push_back(
            (90.0 - GroundUsers.Get(i)->GetObject<GroundStation>()->GetMinElevationAngle()) *
            M_PI / 180.0);
        groundUserIds.push_back(GroundUsers.Get(i)->GetId());
    }

    std::vector<Vector3D> GatewayPositions;
    std::vector<double> Gateway_visible_angles;
    std::vector<uint32_t> gatewayIds;
    for (uint32_t i = 0; i < Gateways.GetN(); i++)
    {
        GatewayPositions.push_back(Gateways.Get(i)->GetObject<MobilityModel>()->GetPosition());
        Gateway_visible_angles.push_back(
            (90.0 - Gateways.Get(i)->GetObject<GroundStation>()->GetMinElevationAngle()) *
            M_PI / 180.0);
        gatewayIds.push_back(Gateways.Get(i)->GetId());
    }

    (void)NOCC;

    int numSatellites = satellitePositions.size();
    int numGroundUsers = GroundUserPositions.size();
    int numGateways = GatewayPositions.size();
    if (numSatellites != num_orbits * num_orbit_satellites)
    {
        std::cerr << "The number of satellites is not equal to the number of orbits times the "
                     "number of orbit satellites."
                  << std::endl;
        return Graph(0);
    }
    if (numSatellites == 0 || numGroundUsers == 0 || numGateways == 0)
    {
        if (numSatellites == 0)
            std::cerr << "The number of satellites is 0." << std::endl;
        if (numGroundUsers == 0)
            std::cerr << "The number of ground users is 0." << std::endl;
        if (numGateways == 0)
            std::cerr << "The number of gateways is 0." << std::endl;
        return Graph(0);
    }

    uint32_t maxNodeId = 0;
    for (uint32_t id : satelliteIds)
    {
        if (id > maxNodeId) maxNodeId = id;
    }
    for (uint32_t id : groundUserIds)
    {
        if (id > maxNodeId) maxNodeId = id;
    }
    for (uint32_t id : gatewayIds)
    {
        if (id > maxNodeId) maxNodeId = id;
    }
    Graph graph(maxNodeId + 1);

    if (num_orbits > 1 && num_orbit_satellites > 0)
    {
        std::vector<int> selectedOffsets =
            BuildInterOrbitSelectedOffsets(num_orbit_satellites, inter_orbit_link_count);

        for (int orbit = 0; orbit < num_orbits; ++orbit)
        {
            int prevOrbit = (orbit == 0) ? (num_orbits - 1) : (orbit - 1);
            int nextOrbit = (orbit == num_orbits - 1) ? 0 : (orbit + 1);

            for (int offset : selectedOffsets)
            {
                int sat = orbit * num_orbit_satellites + offset;
                int satPrev = prevOrbit * num_orbit_satellites + offset;
                int satNext = nextOrbit * num_orbit_satellites + offset;

                uint32_t nodeId = satelliteIds[sat];
                uint32_t nodeIdPrev = satelliteIds[satPrev];
                uint32_t nodeIdNext = satelliteIds[satNext];

                double distancePrev =
                    Magnitude(satellitePositions[sat] - satellitePositions[satPrev]);
                if (Sat_Sat_Visible(satellitePositions[sat],
                                    satellitePositions[satPrev],
                                    ISL_max_length))
                {
                    graph.addEdge(nodeId, nodeIdPrev, distancePrev);
                    graph.addSatEdge(nodeId, nodeIdPrev, distancePrev);
                }

                double distanceNext =
                    Magnitude(satellitePositions[sat] - satellitePositions[satNext]);
                if (Sat_Sat_Visible(satellitePositions[sat],
                                    satellitePositions[satNext],
                                    ISL_max_length))
                {
                    graph.addEdge(nodeId, nodeIdNext, distanceNext);
                    graph.addSatEdge(nodeId, nodeIdNext, distanceNext);
                }
            }
        }
    }

    if (num_orbit_satellites > 1)
    {
        for (int i = 0; i < numSatellites; i++)
        {
            int sat_3 = ((i % num_orbit_satellites) == 0)
                            ? (i - 1 + num_orbit_satellites)
                            : (i - 1);
            int sat_4 =
                ((i % num_orbit_satellites) == num_orbit_satellites - 1)
                    ? (i + 1 - num_orbit_satellites)
                    : (i + 1);

            uint32_t nodeId1 = satelliteIds[i];
            uint32_t nodeId3 = satelliteIds[sat_3];
            uint32_t nodeId4 = satelliteIds[sat_4];

            double distance_1 = Magnitude(satellitePositions[i] - satellitePositions[sat_3]);
            if (Sat_Sat_Visible(satellitePositions[i], satellitePositions[sat_3], ISL_max_length))
            {
                graph.addEdge(nodeId1, nodeId3, distance_1);
                graph.addSatEdge(nodeId1, nodeId3, distance_1);
            }
            double distance_2 = Magnitude(satellitePositions[i] - satellitePositions[sat_4]);
            if (Sat_Sat_Visible(satellitePositions[i], satellitePositions[sat_4], ISL_max_length))
            {
                graph.addEdge(nodeId1, nodeId4, distance_2);
                graph.addSatEdge(nodeId1, nodeId4, distance_2);
            }
        }
    }

    for (int i = 0; i < numGroundUsers; i++)
    {
        uint32_t groundUserId = groundUserIds[i];
        double distance = std::numeric_limits<double>::infinity();
        int satIndex = -1;
        for (int j = 0; j < numSatellites; j++)
        {
            double temp_distance = Magnitude(satellitePositions[j] - GroundUserPositions[i]);
            if (temp_distance < distance && Sat_GS_Visible(satellitePositions[j],
                                                          GroundUserPositions[i],
                                                          sat_visible_angle,
                                                          GroundUser_visible_angles[i]))
            {
                distance = temp_distance;
                satIndex = j;
            }
        }
        if (satIndex != -1)
        {
            uint32_t satelliteId = satelliteIds[satIndex];
            graph.addEdge(satelliteId, groundUserId, distance);
            graph.addEdge(groundUserId, satelliteId, distance);
            graph.UserToSatelliteMap[groundUserId] = satelliteId;
        }
    }

    for (int i = 0; i < numGateways; i++)
    {
        uint32_t gatewayId = gatewayIds[i];
        double distance_min_1 = std::numeric_limits<double>::infinity();
        double distance_min_2 = std::numeric_limits<double>::infinity();
        int sat_index_1 = -1;
        int sat_index_2 = -1;
        for (int j = 0; j < numSatellites; j++)
        {
            double temp_distance = Magnitude(satellitePositions[j] - GatewayPositions[i]);
            if (temp_distance < distance_min_1)
            {
                distance_min_2 = distance_min_1;
                sat_index_2 = sat_index_1;
                distance_min_1 = temp_distance;
                sat_index_1 = j;
            }
            else if (j != sat_index_1 && temp_distance < distance_min_2)
            {
                distance_min_2 = temp_distance;
                sat_index_2 = j;
            }
        }
        if (sat_index_1 != -1)
        {
            uint32_t satelliteId = satelliteIds[sat_index_1];
            graph.addEdge(satelliteId, gatewayId, distance_min_1);
            graph.addEdge(gatewayId, satelliteId, distance_min_1);
            graph.addSatEdge(satelliteId, gatewayId, distance_min_1);
            graph.addSatEdge(gatewayId, satelliteId, distance_min_1);
            graph.GatewayToSatelliteMap[gatewayId] = satelliteId;
        }
        if (sat_index_2 != -1)
        {
            uint32_t satelliteId = satelliteIds[sat_index_2];
            graph.addEdge(satelliteId, gatewayId, distance_min_2);
            graph.addEdge(gatewayId, satelliteId, distance_min_2);
            graph.addSatEdge(satelliteId, gatewayId, distance_min_2);
            graph.addSatEdge(gatewayId, satelliteId, distance_min_2);
        }
    }

    if (kWriteAdjacencyList)
    {
        std::ofstream outFile;
        std::string filename = "graph_DGM_" + std::to_string(Simulator::Now().GetSeconds()) +
                               "s.txt";
        outFile.open(filename);
        if (outFile.is_open())
        {
            outFile << "Graph Adjacency List (DGM):" << std::endl;
            outFile << "Using actual Node IDs (not array indices)" << std::endl;
            for (int i = 0; i < graph.size(); ++i)
            {
                const auto& neighbors = graph.getNeighbors(i);
                if (!neighbors.empty())
                {
                    outFile << "Node " << i << ":";
                    for (const auto& neighbor : neighbors)
                    {
                        outFile << " -> (Node " << neighbor.first << ", Weight "
                                << neighbor.second << ")";
                    }
                    outFile << std::endl;
                }
            }
            outFile.close();
        }
        else
        {
            std::cerr << "Failed to open file for writing adjacency list." << std::endl;
        }
    }

    return graph;
}

Graph
SetSGW(Graph mergedGraph,
       std::vector<std::pair<uint32_t, uint32_t>>& sgwList,
       NodeContainer& AllNodes)
{
    Graph graph_with_sgw = mergedGraph;
    for (const auto& sgw : sgwList)
    {
        Ptr<Node> node1 = AllNodes.Get(sgw.first);
        Ptr<Node> node2 = AllNodes.Get(sgw.second);
        Vector3D node1Position = node1->GetObject<SatellitePositionMobilityModel>()->GetPosition();
        Vector3D node2Position = node2->GetObject<SatellitePositionMobilityModel>()->GetPosition();
        double distance = Magnitude(node1Position - node2Position);

        graph_with_sgw.addEdge(node1->GetId(), node2->GetId(), distance);
        graph_with_sgw.addEdge(node2->GetId(), node1->GetId(), distance);
        graph_with_sgw.addSatEdge(node1->GetId(), node2->GetId(), distance);
        graph_with_sgw.addSatEdge(node2->GetId(), node1->GetId(), distance);
    }

    if (kWriteAdjacencyList)
    {
        std::ofstream outFile;
        std::string filename = "graph_with_SGW.txt";
        outFile.open(filename);
        if (outFile.is_open())
        {
            outFile << "Graph Adjacency List (SWG):" << std::endl;
            outFile << "Using actual Node IDs (not array indices)" << std::endl;
            for (int i = 0; i < graph_with_sgw.size(); ++i)
            {
                const auto& neighbors = graph_with_sgw.getNeighbors(i);
                outFile << "Node " << i << ":";
                for (const auto& neighbor : neighbors)
                {
                    outFile << " -> (Node " << neighbor.first << ", Weight " << neighbor.second
                            << ")";
                }
                outFile << std::endl;
            }
            outFile.close();
        }
        else
        {
            std::cerr << "Failed to open file for writing adjacency list." << std::endl;
        }
    }

    return graph_with_sgw;
}
