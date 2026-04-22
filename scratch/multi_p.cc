#include "ns3/algorithm-data-structs.h"
#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/dynamic-module.h"
#include "ns3/internet-module.h"
#include "ns3/manager-module.h"
#include "ns3/mpi-interface.h"
#include "ns3/network-module.h"
#include "ns3/nrm-module.h"
#include "ns3/satellite-network-module.h"
#include "ns3/simulator-parameter-module.h"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <mpi.h>
#include <numeric>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

using namespace ns3;

uint32_t BusinessCount = 0;
UserManagerHelper userMgr;
NoccManagerHelper noccMgr;
std::vector<std::pair<uint32_t, uint32_t>> sgw_connections;
AlgorithmInputData inputdata;

void UpdateStatistics_NoneZero(StatisticsCollector& collector,
                               BusinessManagerHelper& bm,
                               std::vector<uint32_t>& droppacketcount);
void printtime();
void UpdateState(NoccManagerHelper* noccMgr,
                 AlgorithmInputData* inputdata,
                 NodeContainer* allNodes,
                 std::vector<NodeContainer>* allNodes_vector,
                 std::vector<ConstellationConfig>* constellations);

int
main(int argc, char* argv[])
{
    auto start_time = std::chrono::high_resolution_clock::now();
    MpiInterface::Enable(&argc, &argv);
    uint32_t tsn_rank = 1;
    uint32_t xw_rank = 2;
    uint32_t dgm_rank = 2;
    uint32_t usr_rank = 2;

    GlobalValue::Bind("SimulatorImplementationType",
                          StringValue("ns3::DistributedSimulatorImpl"));

    uint32_t systemId = MpiInterface::GetSystemId();
    uint32_t systemCount = MpiInterface::GetSize();

    uint32_t totalRanks = tsn_rank + xw_rank + dgm_rank + usr_rank;
    if (systemCount != totalRanks)
    {
        if (systemId == 0)
        {
            std::cerr << "MPI size mismatch: totalRanks=" << totalRanks
                      << " (tsn=" << tsn_rank << ", xw=" << xw_rank
                      << ", dgm=" << dgm_rank << ", user=" << usr_rank
                      << ") but launched=" << systemCount << std::endl;
        }
        MpiInterface::Disable();
        return 1;
    }

    std::cout << "Starting simulation" << std::endl;
    std::cout << "MPI Rank: " << systemId << " / Total MPI processes: " << systemCount << std::endl;

    uint32_t simulate_end = 80;

    // 1. 参数设置
    // TSN星座参数
    ConstellationConfig TSN;
    TSN.domainName = "TSN";
    TSN.tle = "TSN_TLE.txt";
    TSN.commParams.minElevation = 25.0;
    TSN.commParams.beamCount = 4;
    TSN.commParams.islRate = 1000000000;     // 1Gbps
    TSN.commParams.beamCapacity = 500000000; // 500Mbps
    TSN.orbitNum = 8;                        // 轨道数
    TSN.orbitSat = 1;                        // 每轨卫星数
    TSN.phaseFactor = 0;                     // 轨道相位参数
    TSN.crossGateway.positions = {0, 1, 2, 3, 4, 5, 6, 7};
    TSN.crossGateway.bandwidths = {1000000000,
                                   1000000000,
                                   1000000000,
                                   1000000000,
                                   1000000000,
                                   1000000000,
                                   1000000000,
                                   1000000000};
    TSN.ISL_Inner_Orbit = true;
    TSN.ISL_Inter_Orbit = true;

    // XW星座参数
    ConstellationConfig XW;
    XW.domainName = "XW";
    XW.tle = "TLE_XW108.txt";
    XW.commParams.minElevation = 25.0;
    XW.commParams.beamCount = 4;
    XW.commParams.islRate = 5000000000;                                 // 1Gbps
    XW.commParams.beamCapacity = 500000000;                             // 500Mbps
    XW.orbitNum = 12;                                                   // 轨道数
    XW.orbitSat = 9;                                                    // 每轨卫星数
    XW.phaseFactor = 0;                                                 // 轨道相位参数
    XW.crossGateway.positions = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}; // 待修改
    XW.crossGateway.bandwidths = {1000000000,
                                  1000000000,
                                  1000000000,
                                  1000000000,
                                  1000000000,
                                  1000000000,
                                  1000000000,
                                  1000000000,
                                  1000000000,
                                  1000000000,
                                  1000000000,
                                  1000000000};
    XW.ISL_Inner_Orbit = true;
    XW.ISL_Inter_Orbit = true;

    // DGM星座参数
    ConstellationConfig DGM;
    DGM.domainName = "DGM";
    DGM.tle = "TLE_DGM150.txt";
    DGM.commParams.minElevation = 25.0;
    DGM.commParams.beamCount = 4;
    DGM.commParams.islRate = 1000000000;     // 1Gbps
    DGM.commParams.beamCapacity = 500000000; // 500Mbps
    DGM.orbitNum = 15;                       // 轨道数
    DGM.orbitSat = 10;                       // 每轨卫星数
    DGM.phaseFactor = 0;                     // 轨道相位参数
    std::vector<int> positions(150);
    std::iota(positions.begin(), positions.end(), 0);
    DGM.crossGateway.positions = positions;
    std::vector<int> bandwidths(150, 1000000000);
    DGM.crossGateway.bandwidths = bandwidths;
    DGM.ISL_Inner_Orbit = true;
    DGM.ISL_Inter_Orbit = false;

    // 将星座参数添加到vector中
    std::vector<ConstellationConfig> constellations;
    constellations.push_back(TSN);
    constellations.push_back(XW);
    constellations.push_back(DGM);

    // 用户参数
    UserConfig user;
    user.communication.uplink = 500000000;   // 500Mbps
    user.communication.downlink = 500000000; // 500Mbps
    user.communication.minElevation = 10.0;
    user.communication.maxElevation = 90.0;
    user.communication.interferenceGEO = 0.0;
    user.distribution.rangeMin = 0;
    user.distribution.rangeMax = 100;
    user.distribution.minLongitude = -180.0;
    user.distribution.maxLongitude = 180.0;
    user.distribution.minLatitude = -60.0;
    user.distribution.maxLatitude = 60.0;
    user.LoadUserLocations("users_for_DGM.txt");

    // 信关站参数
    GatewayConfig gateway;
    gateway.uplink = 4000000000;   // 4.0Gbps
    gateway.downlink = 4000000000; // 4.0Gbps
    gateway.minElevation = 10.0;
    gateway.maxElevation = 90.0;
    std::vector<Coordinate3D> gatewayCoords = {
        {109.5, 19.5, 100},   // 信关站1
        {76.0, 39.5, 1289.5}, // 信关站2
        {94.66, 40.41, 1543}, // 信关站3
        {119.42, 30.88, 113}, // 信关站4
        {130.32, 46.80, 83}   // 信关站5
    };
    // 转换为PosList格式
    PosList gatewayPosList;
    for (const auto& coord : gatewayCoords)
    {
        gatewayPosList.emplace_back(coord.lon, coord.lat, coord.height);
    }

    // NOCC参数
    Vector nocc_location(121, 31, 2.1); // NOCC经纬高

    // 业务参数
    BusinessConfig business;
    business.type = 0;
    business.ratio = 0.2;
    business.qos.maxDelay = 100;
    business.qos.maxJitter = 20;
    business.qos.lossRate = 0.01;
    uint32_t numBusinesses = 100; // 生成的业务总数

    // 生成卫星节点
    SatelliteManagerHelper satMgr_TSN;
    NodeContainer satellites_TSN = satMgr_TSN.GenerateSat(TSN.tle);

    SatelliteManagerHelper satMgr_XW;
    NodeContainer satellites_XW = satMgr_XW.GenerateSat(XW.tle);

    SatelliteManagerHelper satMgr_DGM;
    NodeContainer satellites_DGM = satMgr_DGM.GenerateSat(DGM.tle);

    uint32_t tsn_offset = 0;
    uint32_t xw_offset = tsn_offset + tsn_rank;
    uint32_t dgm_offset = xw_offset + xw_rank;
    uint32_t user_offset = dgm_offset + dgm_rank;

    satMgr_TSN.AssignSystemId(satellites_TSN, TSN.orbitNum, TSN.orbitSat, tsn_rank, tsn_offset);
    satMgr_XW.AssignSystemId(satellites_XW, XW.orbitNum, XW.orbitSat, xw_rank, xw_offset);
    satMgr_DGM.AssignSystemId(satellites_DGM, DGM.orbitNum, DGM.orbitSat, dgm_rank, dgm_offset);

    NodeContainer satellites;
    satellites.Add(satellites_TSN);
    satellites.Add(satellites_XW);
    satellites.Add(satellites_DGM);

    // 生成用户、信关站、NOCC节点
    userMgr.SetUserDistribution(user.totalUser, uniform);
    userMgr.SetUserPosList(user.userPositions);
    userMgr.SetGate(5, gatewayPosList);
    userMgr.SetGatewayBps(DataRate("4Gbps"), DataRate("4Gbps"));
    userMgr.SetUserLinkRate(DataRate("500Mbps"));
    NodeContainer users = userMgr.GenerateUser();

    uint32_t usersPerRank = users.GetN() / usr_rank;
    uint32_t remainder = users.GetN() % usr_rank;
    uint32_t userIndex = 0;
    for (uint32_t rank = 0; rank < usr_rank; rank++)
    {
        uint32_t countForThisRank = usersPerRank + (rank < remainder ? 1 : 0);
        uint32_t systemIdForUser = user_offset + rank;
        for (uint32_t j = 0; j < countForThisRank; j++)
        {
            users.Get(userIndex++)->SetAttribute("SystemId", UintegerValue(systemIdForUser));
        }
    }

    NodeContainer gateways = userMgr.GenerateGateway();
    for (uint32_t i = 0; i < gateways.GetN(); i++)
    {
        gateways.Get(i)->SetAttribute("SystemId", UintegerValue(user_offset));
    }
    NodeContainer nocc = userMgr.GenerateNOCC(nocc_location.x, nocc_location.y, nocc_location.z);
    for (uint32_t i = 0; i < nocc.GetN(); i++)
    {
        nocc.Get(i)->SetAttribute("SystemId", UintegerValue(user_offset));
    }

    // 将所有节点添加到allNodes容器中
    NodeContainer allNodes;
    allNodes.Add(satellites_TSN);
    allNodes.Add(satellites_XW);
    allNodes.Add(satellites_DGM);
    allNodes.Add(users);
    allNodes.Add(gateways);
    allNodes.Add(nocc);

    // 4. 创建仿真链路并分配IP
    NetDeviceContainer gsl = userMgr.GenerateGSLLink(satellites, users, gateways);
    NetDeviceContainer gnl = userMgr.GenerateGNLink(gateways, nocc);
    NetDeviceContainer isl_TSN = satMgr_TSN.GenerateLink(satellites_TSN, TSN);
    NetDeviceContainer isl_XW = satMgr_XW.GenerateLink(satellites_XW, XW);
    NetDeviceContainer isl_DGM = satMgr_DGM.GenerateLink(satellites_DGM, DGM);
    std::vector<std::map<Direction, uint32_t>> portMaps_TSN = satMgr_TSN.GetPortMaps();
    std::vector<std::map<Direction, uint32_t>> portMaps_XW = satMgr_XW.GetPortMaps();
    std::vector<std::map<Direction, uint32_t>> portMaps_DGM = satMgr_DGM.GetPortMaps();

    // 合并三个星座的portMaps（按全局节点ID对齐）
    std::vector<std::map<Direction, uint32_t>> mergedPortMaps;
    mergedPortMaps.resize(satellites.GetN());

    auto mergePortMaps = [&](const std::vector<std::map<Direction, uint32_t>>& src) {
        size_t limit = std::min(src.size(), mergedPortMaps.size());
        for (size_t nodeId = 0; nodeId < limit; ++nodeId)
        {
            if (!src[nodeId].empty())
            {
                mergedPortMaps[nodeId] = src[nodeId];
            }
        }
    };

    mergePortMaps(portMaps_TSN);
    mergePortMaps(portMaps_XW);
    mergePortMaps(portMaps_DGM);

    if (systemId == 0)
    {
        // 打印三个星座的portMaps到一个文件
        std::ofstream portMapsFile("portMaps.txt");
        portMapsFile << "Merged PortMaps (TSN + XW + DGM):" << std::endl;
        for (size_t nodeId = 0; nodeId < mergedPortMaps.size(); ++nodeId)
        {
            const auto& portMap = mergedPortMaps[nodeId];
            portMapsFile << "Node " << nodeId << " PortMaps: ";
            for (const auto& [direction, port] : portMap)
            {
                portMapsFile << direction << ":" << port << " ";
            }
            portMapsFile << std::endl;
        }
        portMapsFile.close();
    }

    NetDeviceContainer isl;
    isl.Add(isl_TSN);
    isl.Add(isl_XW);
    isl.Add(isl_DGM);

    const int sgw_line_index = 4;

    // 读取连接关系文件
    std::ifstream connection_file("matching_result_scenario.txt");
    if (connection_file.is_open())
    {
        std::string line;
        while (std::getline(connection_file, line))
        {
            // 解析格式: "11 <-> 50: 权重=263"
            std::istringstream iss(line);
            uint32_t sat1_id, sat2_id;
            std::string arrow, weight_part;

            if (iss >> sat1_id >> arrow >> sat2_id >> weight_part)
            {
                if (arrow == "<->")
                {
                    sgw_connections.push_back(std::make_pair(sat1_id, sat2_id));
                    if (systemId == 0)
                    {
                        std::cout << "读取连接关系: 卫星 " << sat1_id << " <-> 卫星 " << sat2_id
                                  << std::endl;
                    }
                }
            }
        }
        connection_file.close();
        if (systemId == 0)
        {
            std::cout << "成功读取 " << sgw_connections.size() << " 个连接关系" << std::endl;
        }
    }
    else if (systemId == 0)
    {
        std::cerr << "无法打开连接关系文件: matching_result_scenario-3.txt" << std::endl;
    }

    // 过滤连接关系：只保留在 sgw_id.txt 中的卫星
    std::unordered_set<uint32_t> sgw_nodes;
    {
        std::ifstream sgw_file("sgw_id.txt");
        if (sgw_file.is_open())
        {
            std::string line;
            int line_idx = 0;
            while (std::getline(sgw_file, line))
            {
                if (line_idx == sgw_line_index)
                {
                    std::istringstream iss(line);
                    uint32_t node_id;
                    while (iss >> node_id)
                    {
                        sgw_nodes.insert(node_id);
                    }
                    break;
                }
                line_idx++;
            }
        }
        else if (systemId == 0)
        {
            std::cerr << "无法打开 sgw_id.txt，跳过连接关系过滤" << std::endl;
        }
    }
    if (!sgw_nodes.empty())
    {
        std::vector<std::pair<uint32_t, uint32_t>> filtered_connections;
        filtered_connections.reserve(sgw_connections.size());
        for (const auto& conn : sgw_connections)
        {
            if (sgw_nodes.count(conn.first) && sgw_nodes.count(conn.second))
            {
                filtered_connections.push_back(conn);
            }
        }
        sgw_connections.swap(filtered_connections);
        if (systemId == 0)
        {
            std::cout << "过滤后连接关系数量: " << sgw_connections.size() << std::endl;
        }
    }

    // 使用新的GenerateSGWFromFile函数，包含连接关系
    NetDeviceContainer sgw_with_connections =
        satMgr_DGM.GenerateSGWFromFile(satellites, "sgw_id.txt", sgw_line_index, sgw_connections);

    Ipv4AddressHelper address;
    address.SetBase("10.1.0.0", "255.255.0.0");
    Ipv4InterfaceContainer gslIf = userMgr.AssignGSLIp(gsl, address);
    address.SetBase("10.2.0.0", "255.255.0.0");
    Ipv4InterfaceContainer gnlIf = userMgr.AssignGNLIp(gnl, address);
    address.SetBase("192.1.0.0", "255.255.0.0");
    Ipv4InterfaceContainer islIf_TSN = satMgr_TSN.AssignISLIP(isl_TSN, address);
    address.SetBase("192.2.0.0", "255.255.0.0");
    Ipv4InterfaceContainer islIf_XW = satMgr_XW.AssignISLIP(isl_XW, address);
    address.SetBase("200.1.0.0", "255.255.0.0");
    Ipv4InterfaceContainer islIf_DGM = satMgr_DGM.AssignISLIP(isl_DGM, address);
    address.SetBase("200.2.0.0", "255.255.0.0");
    Ipv4InterfaceContainer sgwIf = satMgr_DGM.AssignISLIP(sgw_with_connections, address);

    std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac = userMgr.PopulateArpCaches(allNodes);

    // 5. 初始化NOCC控制器
    noccMgr.SetMembers(constellations, ip2mac, 20000, 2);
    noccMgr.SetNumbers(satellites.GetN(), users.GetN());
    noccMgr.SetportMaps(&mergedPortMaps);
    noccMgr.SetUseMultiConstellation(true);

    // 合并邻居端口映射
    std::vector<std::unordered_map<uint32_t, uint32_t>> mergedNeighborPortMaps;
    mergedNeighborPortMaps.resize(satellites.GetN());
    auto mergeNeighborPortMaps =
        [&](const std::vector<std::unordered_map<uint32_t, uint32_t>>& src) {
            size_t limit = std::min(src.size(), mergedNeighborPortMaps.size());
            for (size_t nodeId = 0; nodeId < limit; ++nodeId)
            {
                if (!src[nodeId].empty())
                {
                    auto& dst = mergedNeighborPortMaps[nodeId];
                    for (const auto& kv : src[nodeId])
                    {
                        dst[kv.first] = kv.second;
                    }
                }
            }
        };
    mergeNeighborPortMaps(satMgr_TSN.GetNeighborPortMaps());
    mergeNeighborPortMaps(satMgr_XW.GetNeighborPortMaps());
    mergeNeighborPortMaps(satMgr_DGM.GetNeighborPortMaps());
    noccMgr.SetNeighborPortMaps(&mergedNeighborPortMaps);
    noccMgr.m_droppacketcount.resize(10000);
    NetDeviceContainer switches =
        noccMgr.InitializeSwitch(gsl, isl, gnl, satellites, users, gateways, nocc);
    noccMgr.SetRoutingProtocol(satellites, users, gateways, nocc);
    noccMgr.SetAllNodes(allNodes);

    // 6. 生成业务
    if (systemId == 0)
    {
        std::cout << "开始生成业务" << std::endl;
    }
    BusinessManagerHelper bm;
    bm.SetBusinessRatios(0.0, 1.0, 0.0); // 高优先级、QoS保障、尽力而为

    std::map<QoSBusinessSubtype, double> subtypeRatios = {{Command, 0.0},
                                                          {File, 1.0},
                                                          {Streaming, 0.0},
                                                          {Interactive, 0.0},
                                                          {RemoteControl, 0.0}};
    bm.SetQoSDefaultBandwidth(Command, 0.0);
    bm.SetQoSDefaultBandwidth(File, 20);
    bm.SetQoSDefaultBandwidth(Streaming, 0.0);
    bm.SetQoSDefaultBandwidth(Interactive, 0.0);
    bm.SetQoSDefaultBandwidth(RemoteControl, 0.0);
    bm.SetQoSSubtypeRatios(subtypeRatios);

    auto businessesExt = bm.GenerateBusinesses(numBusinesses,
                                               satellites.GetN(),
                                               users.GetN(),
                                               gateways.GetN(),
                                               0.0,
                                               1.0,
                                               0.0);
    noccMgr.SetAllBusinesses(businessesExt);
    BusinessCount = businessesExt.size();

    std::map<uint32_t, uint32_t> dropbusiness_map;
    // 初始化为全0
    for (uint32_t i = 0; i < BusinessCount; i++)
    {
        dropbusiness_map.insert({i, 0});
    }
    noccMgr.m_dropbusiness_map = &dropbusiness_map;

    if (systemId == 0)
    {
        // 创建业务数据文件
        std::ofstream businessFile("businesses_generated.txt");
        if (!businessFile.is_open())
        {
            std::cerr << "无法创建业务数据文件 businesses_generated.txt" << std::endl;
            MpiInterface::Disable();
            return 1;
        }

        // 写入业务数据文件头
        businessFile << "# 生成的业务数据" << std::endl;
        businessFile << "# 格式: 流ID 业务ID 源节点ID 目标节点ID 业务类型 主要类型 QoS子类型 优先级 "
                        "带宽需求 权重 上行比例 下行比例 配对ID"
                     << std::endl;
        businessFile << "# 业务类型: 1=U2U, 2=U2G, 3=G2U" << std::endl;
        businessFile << "# 主要类型: 1=高优先级, 2=QoS保障, 3=尽力而为" << std::endl;
        businessFile << "# QoS子类型: 1=Command, 2=File, 3=Streaming, 4=Interactive, 5=RemoteControl"
                     << std::endl;
        businessFile << std::endl;

        // 写入业务数据
        for (const auto& business : businessesExt)
        {
            businessFile << business.FlowID << " " << business.BusinessID << " "
                         << business.SourceUserID << " " << business.DestinationUserID << " "
                         << business.Type << " " << business.MajorType << " " << business.Subtype
                         << " " << business.QoSLevel << " " << business.RequiredBandwidth << " "
                         << business.Weight << " " << business.UplinkRatio << " "
                         << business.DownlinkRatio << " " << business.PairID << std::endl;
        }

        businessFile.close();
        std::cout << "业务数据已保存到 businesses_generated.txt" << std::endl;
    }

    inputdata.Businesses = ConvertBusinessExtToSimple(businessesExt);

    if (systemId == 0)
    {
        noccMgr.ReceiveFromPythonMultiConstellation(9001, 0.0, simulate_end);
    }

    // 读取onoff数据到std::vector<std::vector<uint32_t>> businessSchedules
    std::vector<std::vector<uint32_t>> data;
    std::ifstream infile("onofftime0.txt");
    std::string line;

    while (std::getline(infile, line))
    {
        std::istringstream iss(line);
        std::vector<uint32_t> row;
        uint32_t num;
        while (iss >> num)
        {
            row.push_back(num);
        }
        data.push_back(row);
    }
    infile.close();
    bm.CreateApplicationsWithSchedule(businessesExt, data, allNodes, 9);
    auto serverApps = bm.GetServerApps();
    auto clientApps = bm.GetClientApps();
    for (uint32_t i = 0; i < clientApps.GetN(); i++)
    {
        DynamicCast<MyUdpClient>(clientApps.Get(i))->m_dropbusiness_map = &dropbusiness_map;
    }

    std::vector<NodeContainer> allNodes_vector;
    allNodes_vector.push_back(satellites_TSN);
    allNodes_vector.push_back(satellites_XW);
    allNodes_vector.push_back(satellites_DGM);
    allNodes_vector.push_back(users);
    allNodes_vector.push_back(gateways);
    allNodes_vector.push_back(nocc);

    printtime();
    Simulator::Schedule(Seconds(1.0),
                        &UpdateState,
                        &noccMgr,
                        &inputdata,
                        &allNodes,
                        &allNodes_vector,
                        &constellations);

    // 创建统计收集器
    StatisticsCollector collector = StatisticsCollector(uint32_t(0),
                                                        std::string("874_v1_multi"),
                                                        &businessesExt,
                                                        allNodes,
                                                        satellites,
                                                        bm.GetClientApps(),
                                                        serverApps);
    collector.m_droppacketcount = &noccMgr.m_droppacketcount;
    collector.businessCount = BusinessCount;
    collector.ClearStatistics();
    Simulator::Schedule(Seconds(1.0),
                        &UpdateStatistics_NoneZero,
                        collector,
                        bm,
                        noccMgr.m_droppacketcount);

    // 7. 运行仿真
    Simulator::Stop(Seconds(simulate_end));
    Simulator::Run();
    Simulator::Destroy();

    uint64_t localReceived = 0;
    for (uint32_t i = 0; i < serverApps.GetN(); i++)
    {
        localReceived += DynamicCast<MyUdpServer>(serverApps.Get(i))->GetReceived();
    }
    uint64_t localDrop = 0;
    for (uint32_t i = 0; i < noccMgr.m_droppacketcount.size(); i++)
    {
        localDrop += noccMgr.m_droppacketcount[i];
    }
    uint64_t localSent = 0;
    for (uint32_t i = 0; i < clientApps.GetN(); i++)
    {
        localSent += DynamicCast<MyUdpClient>(clientApps.Get(i))->GetSent();
    }

    uint64_t totalReceived = localReceived;
    uint64_t totalDrop = localDrop;
    uint64_t totalSent = localSent;
    if (MpiInterface::IsEnabled())
    {
        MPI_Reduce(&localReceived,
                   &totalReceived,
                   1,
                   MPI_UNSIGNED_LONG_LONG,
                   MPI_SUM,
                   0,
                   MpiInterface::GetCommunicator());
        MPI_Reduce(&localDrop,
                   &totalDrop,
                   1,
                   MPI_UNSIGNED_LONG_LONG,
                   MPI_SUM,
                   0,
                   MpiInterface::GetCommunicator());
        MPI_Reduce(&localSent,
                   &totalSent,
                   1,
                   MPI_UNSIGNED_LONG_LONG,
                   MPI_SUM,
                   0,
                   MpiInterface::GetCommunicator());
    }

    if (systemId == 0)
    {
        std::cout << "仿真结束" << std::endl;
        std::cout << "totalSent: " << totalSent << std::endl;
        std::cout << "totalReceived: " << totalReceived << std::endl;
        std::cout << "totalDrop: " << totalDrop << std::endl;
        if (totalSent > 0)
        {
            std::cout << "totalDropRate: "
                      << 1 - double(totalDrop + totalReceived) / double(totalSent) << std::endl;
        }
        else
        {
            std::cout << "totalDropRate: N/A (totalSent=0)" << std::endl;
        }
    }

    MpiInterface::Disable();
    auto end_time = std::chrono::high_resolution_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::seconds>(end_time - start_time);
    if (systemId == 0)
    {
        std::cout << "仿真时间: " << duration.count() << "秒" << std::endl;
    }
    return 0;
}

void
UpdateState(NoccManagerHelper* noccMgr,
            AlgorithmInputData* inputdata,
            NodeContainer* allNodes,
            std::vector<NodeContainer>* allNodes_vector,
            std::vector<ConstellationConfig>* constellations)
{
    uint32_t systemId = MpiInterface::GetSystemId();
    if (systemId == 0)
    {
        std::cout << "UpdateState: 当前仿真时间: " << Simulator::Now().GetSeconds() << " 秒"
                  << std::endl;
        std::cout << "UpdateState: 发送数据到Python服务器" << std::endl;

        Graph graph_TSN =
            GenerateConstellationGraphWithUsers(allNodes_vector->at(0),
                                                allNodes_vector->at(3),
                                                allNodes_vector->at(4),
                                                constellations->at(0));
        std::cout << "TSN星座图构建完成，包含 " << allNodes_vector->at(0).GetN() << " 颗卫星"
                  << std::endl;

        Graph graph_XW =
            GenerateConstellationGraphWithUsers(allNodes_vector->at(1),
                                                allNodes_vector->at(3),
                                                allNodes_vector->at(4),
                                                constellations->at(1));
        std::cout << "XW星座图构建完成，包含 " << allNodes_vector->at(1).GetN() << " 颗卫星"
                  << std::endl;

        Graph graph_DGM = GenerateGraphDGM(allNodes_vector->at(2),
                                           allNodes_vector->at(3),
                                           allNodes_vector->at(4),
                                           allNodes_vector->at(5),
                                           constellations->at(2));
        std::cout << "DGM星座图构建完成，包含 " << allNodes_vector->at(2).GetN() << " 颗卫星"
                  << std::endl;

        std::vector<Graph> constellationGraphs = {graph_TSN, graph_XW, graph_DGM};
        std::vector<int> nodeOffsets = {0, 0, 0};
        Graph mergedConstellationGraph = MergeConstellationGraphs(constellationGraphs, nodeOffsets);
        Graph graph_with_sgw = SetSGW(mergedConstellationGraph, sgw_connections, *allNodes);

        inputdata->Graph = ConvertGraphToMap(graph_with_sgw);
        inputdata->CurrentTime = static_cast<int>(Simulator::Now().GetSeconds());
        std::cout << "inputdata.Graph.size(): " << inputdata->Graph.size() << std::endl;
        noccMgr->SendToPython(*inputdata);

        std::cout << "UpdateState: 开始等待Python服务器响应..." << std::endl;
        noccMgr->WaitForDataReceived();
        std::cout << "UpdateState: Python服务器响应完成，继续执行" << std::endl;
    }
    else
    {
        std::cout << "UpdateState: 非主进程 " << systemId << " 等待主进程广播路由数据..."
                  << std::endl;
        noccMgr->WaitForDataReceived();
        std::cout << "UpdateState: 非主进程 " << systemId << " 收到广播数据，继续执行"
                  << std::endl;
    }

    Simulator::Schedule(Seconds(10.0),
                        &UpdateState,
                        noccMgr,
                        inputdata,
                        allNodes,
                        allNodes_vector,
                        constellations);
}

void
printtime()
{
    std::cout << "Time " << Simulator::Now().GetSeconds() << std::endl;
    Simulator::Schedule(Seconds(1), &printtime);
}

void
UpdateStatistics_NoneZero(StatisticsCollector& collector,
                          BusinessManagerHelper& bm,
                          std::vector<uint32_t>& droppacketcount)
{
    collector.CollectAndOutputStatistics_NoneZero();
    Simulator::Schedule(Seconds(10.0), &UpdateStatistics_NoneZero, collector, bm, droppacketcount);
}
