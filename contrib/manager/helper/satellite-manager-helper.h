//
// Created by kuxia on 24-11-7.
//

#ifndef NS3_SATELLITE_MANAGER_HELPER_H
#define NS3_SATELLITE_MANAGER_HELPER_H

#include "ns3/core-module.h"
#include "ns3/dynamic-module.h"
#include "ns3/internet-module.h"
#include "ns3/mobility-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/satellite-network-module.h"
#include "ns3/satellite-position-helper.h"
#include "ns3/satellite-position-mobility-model.h"
#include <ns3/satellite-module.h>
#include"fstream"
#include "ns3/topology-parameter.h"
#include"ns3/simulator-parameter-module.h"
#include "ns3/graph.h"
#include <unordered_map>

namespace ns3{
class SatelliteManagerHelper{
  public:
    SatelliteManagerHelper();
    virtual ~SatelliteManagerHelper();

    //根据文件生成卫星节点
    NodeContainer GenerateSat(std::string TLE);
    //建立链路(卫星节点、轨道数、轨道内卫星数)
    NetDeviceContainer GenerateLink(NodeContainer sat,uint32_t orbitNum,uint32_t satNum,uint32_t F);
    NetDeviceContainer GenerateLink(NodeContainer sat,ConstellationConfig& constellation);
    Ipv4InterfaceContainer AssignISLIP(NetDeviceContainer isl, Ipv4AddressHelper address);
    NetDeviceContainer Generate8Link(NodeContainer sat, uint32_t orbitNum, uint32_t satNum);
    NetDeviceContainer GenerateSGW(NodeContainer sat, CrossDomainGateway crossGateway);
    NetDeviceContainer GenerateSGWFromFile(NodeContainer sat, std::string sgw_file, int line_index);
    NetDeviceContainer GenerateSGWFromFile(NodeContainer sat,
                                           std::string sgw_file,
                                           int line_index,
                                           const std::vector<std::pair<uint32_t, uint32_t>>& connections);
    std::vector<std::map<Direction, uint32_t>> GetPortMaps();
    std::vector<std::unordered_map<uint32_t, uint32_t>> GetNeighborPortMaps();


    void AssignSystemId(NodeContainer sat,uint32_t orbitnum,uint32_t satnum_per_orbit,uint32_t systemnum,uint32_t system_id_offset=0);

    void GenerateSGWLink(NodeContainer sat, Graph graph);

    private:
    uint32_t next_system_id;
    std::vector<std::map<Direction, uint32_t>> m_portMaps;
    std::vector<std::unordered_map<uint32_t, uint32_t>> m_neighborPortMaps;
    void EnsurePortMapsSize(uint32_t nodeId);
    void EnsureNeighborPortMapsSize(uint32_t nodeId);
};
}

#endif // NS3_SATELLITE_MANAGER_HELPER_H
