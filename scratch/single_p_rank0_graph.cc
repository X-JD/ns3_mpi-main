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
#include "ns3/parameter-config.h"
#include "ns3/mobility-module.h"
#include "ns3/julian-date.h"

#include <iostream>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <mpi.h>
#include <nlohmann/json.hpp>

using namespace ns3;

static const uint32_t SYSTEM_ID_OFFSET = 1;
static const char* DEFAULT_START_TIME_STR = "2026-01-21 00:04:00.000";

std::unordered_map<int, int> GatewayToSatelliteMap;
std::unordered_map<int, int> UserToSatelliteMap;
AlgorithmInputData inputdata;
std::string algo_type;
std::string algo_type_internal;
uint32_t numBusinesses = 0;
int orbitNum = 0;
int orbitSat = 0;

// 供 BuildGraphOnRank0 与 UpdateState 使用的全局配置（在 main 中设置）
static ConstellationConfig g_XW;
static UserConfig g_user;
static std::vector<Coordinate3D> g_gatewayCoords;
static Vector g_nocc_location;
static GatewayConfig g_gateway;
static double g_stop_time = 0.0;

// 前向声明
void UpdateState(NoccManagerHelper* noccMgr,
                 AlgorithmInputData inputdata,
                 BusinessManagerHelper& bm,
                 NodeContainer& allNodes,
                 UserManagerHelper& userMgr,
                 std::vector<NodeContainer>& allNodes_vector);

void UpdateStatistics(StatisticsCollector& collector, BusinessManagerHelper& bm);
void UpdateStatistics_NoneZero(StatisticsCollector& collector,
                               BusinessManagerHelper& bm,
                               std::vector<uint32_t>& droppacketcount);

void printtime();
uint32_t BusinessCount = 0;
static bool firstFlowTableWrite = true;

// BuildGraphOnRank0：在 Rank 0 根据 TLE、用户/信关/NOCC 的 LLA 建图，调用 GenerateGraph 的 Vector3D 重载
static Graph
BuildGraphOnRank0(Time atTime)
{
    std::vector<Vector3D> satellitePositions;
    std::ifstream tleFile(g_XW.tle);
    if (!tleFile)
    {
        std::cerr << "BuildGraphOnRank0: 无法打开 TLE 文件 " << g_XW.tle << std::endl;
        return Graph(0);
    }
    std::string line1, line2;
    while (std::getline(tleFile, line1) && std::getline(tleFile, line2))
    {
        Ptr<Satellite> sat = CreateObject<Satellite>();
        sat->SetTleInfo(line1, line2);
        JulianDate jd = JulianDate(DEFAULT_START_TIME_STR) + atTime;
        Vector3D pos = sat->GetPosition(jd);
        satellitePositions.push_back(pos);
    }
    tleFile.close();

    std::vector<Vector3D> groundUserPositions;
    std::vector<double> groundUserVisibleAngles;
    double uAngle = (90.0 - g_user.communication.minElevation) * M_PI / 180.0;
    for (const auto& u : g_user.userPositions)
    {
        if (u.size() < 3) continue;
        Pos ecef = LLAToECEF(u[0], u[1], u[2]);
        groundUserPositions.push_back(Vector3D(ecef.x, ecef.y, ecef.z));
        groundUserVisibleAngles.push_back(uAngle);
    }

    std::vector<Vector3D> gatewayPositions;
    double gwAngle = (90.0 - g_gateway.minElevation) * M_PI / 180.0;
    std::vector<double> gatewayVisibleAngles;
    for (const auto& c : g_gatewayCoords)
    {
        Pos ecef = LLAToECEF(c.lon, c.lat, c.height);
        gatewayPositions.push_back(Vector3D(ecef.x, ecef.y, ecef.z));
        gatewayVisibleAngles.push_back(gwAngle);
    }

    Pos noccEcef = LLAToECEF(g_nocc_location.x, g_nocc_location.y, g_nocc_location.z);
    Vector3D noccPos(noccEcef.x, noccEcef.y, noccEcef.z);

    return GenerateGraph(satellitePositions,
                         groundUserPositions,
                         gatewayPositions,
                         noccPos,
                         g_XW.orbitNum,
                         g_XW.orbitSat,
                         g_XW.phaseFactor,
                         groundUserVisibleAngles,
                         gatewayVisibleAngles);
}

int
main(int argc, char* argv[])
{
    auto start_time = std::chrono::high_resolution_clock::now();
    MpiInterface::Enable(&argc, &argv);
    GlobalValue::Bind("SimulatorImplementationType",
                      StringValue("ns3::DistributedSimulatorImpl"));

    {
    uint32_t systemId = MpiInterface::GetSystemId();
    uint32_t systemCount = MpiInterface::GetSize();
    std::cout << "Starting simulation (single_p_rank0_graph)" << std::endl;
    std::cout << "MPI Rank: " << systemId << " / Total MPI processes: " << systemCount << std::endl;

    ConstellationConfig XW;
    UserConfig user;
    GatewayConfig gateway;
    std::vector<Coordinate3D> gatewayCoords;
    Vector nocc_location;
    BusinessConfig business;
    uint32_t slot_duration = 0;
    uint32_t slot_time = 0;
    double simulate_end = 0;

    uint32_t sat_rank = 3;
    uint32_t usr_rank = 2;

    LoadConfigFromFile("scratch/config.json",
                       XW, user, gateway, gatewayCoords,
                       nocc_location, business, numBusinesses,
                       slot_duration, slot_time, simulate_end, algo_type,
                       orbitNum, orbitSat);
    g_stop_time = simulate_end + 10.0;

    // nocc_location 在 LoadConfigFromFile 中为按值传递，此处从 config 再读一次
    {
        std::ifstream cfg("scratch/config.json");
        if (cfg)
        {
            nlohmann::json j;
            cfg >> j;
            nocc_location.x = j["nocc"][0].get<double>();
            nocc_location.y = j["nocc"][1].get<double>();
            nocc_location.z = j["nocc"][2].get<double>();
        }
    }

    g_XW = XW;
    g_user = user;
    g_gatewayCoords = gatewayCoords;
    g_nocc_location = nocc_location;
    g_gateway = gateway;

    algo_type_internal = (algo_type == "FlowTrace") ? std::string("LBBD") : algo_type;

    // ========== MainNonRank0：创建卫星、用户、信关、NOCC、链路、IP、业务；不建图，仅 WaitForDataReceived ==========
    PosList gatewayPosList;
    for (const auto& c : gatewayCoords)
        gatewayPosList.emplace_back(c.lon, c.lat, c.height);

    SatelliteManagerHelper satMgr;
    NodeContainer satellites_XW = satMgr.GenerateSat(XW.tle);
    satMgr.AssignSystemId(satellites_XW, XW.orbitNum, XW.orbitSat, sat_rank);

    NodeContainer satellites_have_gsl;
    satellites_have_gsl.Add(satellites_XW);
    NodeContainer satellites;
    satellites.Add(satellites_XW);

    UserManagerHelper userMgr;
    NoccManagerHelper noccMgr;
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
        uint32_t sid = sat_rank + rank;
        for (uint32_t j = 0; j < countForThisRank; j++)
            users.Get(userIndex++)->SetAttribute("SystemId", UintegerValue(sid));
    }
    NodeContainer gateways = userMgr.GenerateGateway();
    for (uint32_t i = 0; i < gateways.GetN(); i++)
        gateways.Get(i)->SetAttribute("SystemId", UintegerValue(sat_rank));
    NodeContainer nocc = userMgr.GenerateNOCC(nocc_location.x, nocc_location.y, nocc_location.z);
    for (uint32_t i = 0; i < nocc.GetN(); i++)
        nocc.Get(i)->SetAttribute("SystemId", UintegerValue(sat_rank));

    NodeContainer allNodes;
    allNodes.Add(satellites_XW);
    allNodes.Add(users);
    allNodes.Add(gateways);
    allNodes.Add(nocc);

    if (systemId == 0)
    {
        // ========== MainRank0：不创建节点，只建图、与 Python 交互、接收后 MPI 广播 ==========
        NoccManagerHelper noccMgr;
        std::vector<ConstellationConfig> constellations;
        constellations.push_back(XW);
        std::vector<std::pair<Ipv4Address, Mac48Address>> ip2macEmpty;
        noccMgr.SetMembers(constellations, ip2macEmpty, slot_duration, slot_time);
        noccMgr.SetMembers(XW.orbitNum, XW.orbitSat, XW.phaseFactor, ip2macEmpty, slot_duration, slot_time);
        noccMgr.SetAllBusinesses(std::vector<BusinessExt>{});
        noccMgr.SetNumbers(XW.orbitNum * XW.orbitSat, user.totalUser);
        std::vector<std::map<Direction, uint32_t>> portMapsEmpty;
        std::vector<std::unordered_map<uint32_t, uint32_t>> neighborPortMapsEmpty;
        noccMgr.SetportMaps(&portMapsEmpty);
        noccMgr.SetNeighborPortMaps(&neighborPortMapsEmpty);
        NodeContainer allNodesEmpty;
        noccMgr.SetAllNodes(allNodesEmpty);

        std::string algoForFile = (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
        std::string dataDir = "Statistics_874/data-" + std::to_string(numBusinesses);
        std::string interactionFile = dataDir + "/simulation_algorithm_interaction_" +
                                      std::to_string(orbitNum) + "_" + std::to_string(orbitSat) +
                                      "_" + algoForFile + "_" + std::to_string(numBusinesses) + ".txt";
        noccMgr.SetInteractionOutputFile(interactionFile);

        noccMgr.ReceiveFromPython(9091, 0.0, simulate_end + 10.0);

         // 建图`

        BusinessManagerHelper bmDummy;
        bmDummy.SetBusinessRatios(1, 0);
        std::map<QoSBusinessSubtype, double> subtypeRatios = {{File, 0.4}, {Streaming, 0.2}, {Command, 0.2}, {Interactive, 0.1}, {RemoteControl, 0.1}};
        bmDummy.SetHighPriorityBandwidth(40.0, 40.0);
        bmDummy.SetQoSDefaultBandwidth(File, 60.0);
        bmDummy.SetQoSDefaultBandwidth(Streaming, 15.0);
        bmDummy.SetQoSDefaultBandwidth(Command, 15.0);
        bmDummy.SetQoSDefaultBandwidthBidirectional(Interactive, 5.0, 5.0);
        bmDummy.SetQoSDefaultBandwidthBidirectional(RemoteControl, 0.01, 0.1);
        bmDummy.SetQoSSubtypeRatios(subtypeRatios);
        bmDummy.SetBusinessWeights(20.0, 1.0, 2.0, 3.0, 4.0, 5.0);

        auto businessesExt = bmDummy.GenerateBusinesses(numBusinesses, XW.orbitNum * XW.orbitSat, user.totalUser, gatewayCoords.size(), 1.0, 0.0, 0.0);
        noccMgr.SetAllBusinesses(businessesExt);
        BusinessCount = businessesExt.size();

        // std::map<uint32_t, uint32_t> dropbusiness_map;
        // for (uint32_t i = 0; i < BusinessCount; i++)
        //     dropbusiness_map.insert({i, 0});
        // noccMgr.m_dropbusiness_map = &dropbusiness_map;

        inputdata.Businesses = ConvertBusinessExtToSimple(businessesExt);
        inputdata.CurrentTime = static_cast<int>(Simulator::Now().GetSeconds());

        NodeContainer allNodesDummy;
        UserManagerHelper userMgrDummy;
        std::vector<NodeContainer> allNodes_vectorDummy(4);

        Simulator::Schedule(Seconds(1),
                            &UpdateState,
                            &noccMgr,
                            inputdata,
                            bmDummy,
                            allNodesDummy,
                            userMgrDummy,
                            allNodes_vectorDummy);

        Simulator::Stop(Seconds(g_stop_time));
        Simulator::Run();
        std::cout << "Rank 0 仿真结束" << std::endl;
        // Simulator::Destroy();
    }
    else
    {


        // 对 allNodes 做 SystemId += SYSTEM_ID_OFFSET，使物理节点从 1 开始，Rank 0 不挂节点
        for (uint32_t i = 0; i < allNodes.GetN(); i++)
        {
            uint32_t sid = allNodes.Get(i)->GetSystemId();
            allNodes.Get(i)->SetAttribute("SystemId", UintegerValue(sid + SYSTEM_ID_OFFSET));
        }

        Graph graph_XW = GenerateConstellationGraph(satellites_XW, XW);
        std::cout << "XW 星座图构建完成，包含 " << satellites_XW.GetN() << " 颗卫星" << std::endl;

        NetDeviceContainer gsl = userMgr.GenerateGSLLink(satellites_have_gsl, users, gateways);
        NetDeviceContainer gnl = userMgr.GenerateGNLink(gateways, nocc);
        NetDeviceContainer isl_XW = satMgr.GenerateLink(satellites_XW, XW);
        std::vector<std::map<Direction, uint32_t>> portMaps = satMgr.GetPortMaps();
        std::vector<std::unordered_map<uint32_t, uint32_t>> neighborPortMaps = satMgr.GetNeighborPortMaps();
        NetDeviceContainer isl;
        isl.Add(isl_XW);
        NetDeviceContainer sgw_XW = satMgr.GenerateSGW(satellites_XW, XW.crossGateway);
        NetDeviceContainer sgw;
        sgw.Add(sgw_XW);

        Ipv4AddressHelper address;
        address.SetBase("10.1.0.0", "255.255.0.0");
        Ipv4InterfaceContainer gslIf = userMgr.AssignGSLIp(gsl, address);
        address.SetBase("100.1.0.0", "255.255.0.0");
        Ipv4InterfaceContainer gnlIf = userMgr.AssignGNLIp(gnl, address);
        address.SetBase("192.2.0.0", "255.255.0.0");
        Ipv4InterfaceContainer islIf_XW = satMgr.AssignISLIP(isl_XW, address);
        address.SetBase("200.1.0.0", "255.255.0.0");
        Ipv4InterfaceContainer sgwIf = satMgr.AssignISLIP(sgw, address);

        std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac = userMgr.PopulateArpCaches(allNodes);

        std::vector<ConstellationConfig> constellations;
        constellations.push_back(XW);
        noccMgr.SetMembers(constellations, ip2mac, slot_duration, slot_time);
        noccMgr.SetMembers(XW.orbitNum, XW.orbitSat, XW.phaseFactor, ip2mac, slot_duration, slot_time);

        std::string algoForFile = (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
        std::string dataDir = "Statistics_874/data-" + std::to_string(numBusinesses);
        std::string interactionFile = dataDir + "/simulation_algorithm_interaction_" +
                                      std::to_string(orbitNum) + "_" + std::to_string(orbitSat) +
                                      "_" + algoForFile + "_" + std::to_string(numBusinesses) + ".txt";
        noccMgr.SetInteractionOutputFile(interactionFile);
        noccMgr.SetNumbers(satellites.GetN(), users.GetN());
        noccMgr.SetportMaps(&portMaps);
        noccMgr.SetNeighborPortMaps(&neighborPortMaps);
        noccMgr.m_droppacketcount.resize(10000);
        NetDeviceContainer switches = noccMgr.InitializeSwitch(gsl, isl, gnl, satellites, users, gateways, nocc);
        noccMgr.SetRoutingProtocol(satellites, users, gateways, nocc);
        noccMgr.SetAllNodes(allNodes);

        BusinessManagerHelper bm;
        bm.SetBusinessRatios(1, 0);
        std::map<QoSBusinessSubtype, double> subtypeRatios = {{File, 0.4}, {Streaming, 0.2}, {Command, 0.2}, {Interactive, 0.1}, {RemoteControl, 0.1}};
        bm.SetHighPriorityBandwidth(40.0, 40.0);
        bm.SetQoSDefaultBandwidth(File, 60.0);
        bm.SetQoSDefaultBandwidth(Streaming, 15.0);
        bm.SetQoSDefaultBandwidth(Command, 15.0);
        bm.SetQoSDefaultBandwidthBidirectional(Interactive, 5.0, 5.0);
        bm.SetQoSDefaultBandwidthBidirectional(RemoteControl, 0.01, 0.1);
        bm.SetQoSSubtypeRatios(subtypeRatios);
        bm.SetBusinessWeights(20.0, 1.0, 2.0, 3.0, 4.0, 5.0);
        bm.ExtractUserPositionsFromNodes(users);

        auto businessesExt = bm.GenerateBusinesses(numBusinesses, satellites.GetN(), users.GetN(), gateways.GetN(), 1.0, 0.0, 0.0);
        noccMgr.SetAllBusinesses(businessesExt);
        BusinessCount = businessesExt.size();

        std::map<uint32_t, uint32_t> dropbusiness_map;
        for (uint32_t i = 0; i < BusinessCount; i++)
            dropbusiness_map.insert({i, 0});
        noccMgr.m_dropbusiness_map = &dropbusiness_map;

        inputdata.Businesses = ConvertBusinessExtToSimple(businessesExt);
        inputdata.CurrentTime = static_cast<int>(Simulator::Now().GetSeconds());

        // onofftime2：单一路径 "onofftime2.txt"，不 tryPaths，不打印应用创建结果，不 totalSent
        std::vector<std::vector<uint32_t>> data;
        std::ifstream infile("onofftime2.txt");
        std::string line;
        while (std::getline(infile, line))
        {
            std::istringstream iss(line);
            std::vector<uint32_t> row;
            uint32_t num;
            while (iss >> num) row.push_back(num);
            data.push_back(row);
        }
        infile.close();
        bm.CreateApplicationsWithSchedule(businessesExt, data, allNodes, 9);
        auto serverApps = bm.GetServerApps();
        auto clientApps = bm.GetClientApps();
        for (uint32_t i = 0; i < clientApps.GetN(); i++)
            DynamicCast<MyUdpClient>(clientApps.Get(i))->m_dropbusiness_map = &dropbusiness_map;

        std::vector<NodeContainer> allNodes_vector;
        allNodes_vector.push_back(satellites);
        allNodes_vector.push_back(users);
        allNodes_vector.push_back(gateways);
        allNodes_vector.push_back(nocc);

        Simulator::Schedule(Seconds(1), &UpdateState, &noccMgr, inputdata, bm, allNodes, userMgr, allNodes_vector);

        StatisticsCollector collector = StatisticsCollector(uint32_t(0), std::string("874_v4_NoneZero"),
                                                           &businessesExt, allNodes, satellites,
                                                           bm.GetClientApps(), serverApps);
        collector.m_droppacketcount = &noccMgr.m_droppacketcount;
        collector.businessCount = BusinessCount;
        Simulator::Schedule(Seconds(10.0), &UpdateStatistics, collector, bm);
        Simulator::Schedule(Seconds(1.1), &UpdateStatistics_NoneZero, collector, bm, noccMgr.m_droppacketcount);

        printtime();
     
        Simulator::Schedule(Seconds(simulate_end), []() { std::cout << "结束发包" << std::endl; });
        Simulator::Stop(Seconds(g_stop_time));
        Simulator::Run();
        // 结尾只打印 totalReceived、totalDrop（与 single_p 一致）
        uint64_t totalReceived = 0;
        for (uint32_t i = 0; i < serverApps.GetN(); i++)
            totalReceived += DynamicCast<MyUdpServer>(serverApps.Get(i))->GetReceived();
        uint64_t totalDrop = 0;
        for (size_t i = 0; i < noccMgr.m_droppacketcount.size(); i++)
            totalDrop += noccMgr.m_droppacketcount[i];
        uint64_t totalSent = 0;
        for (uint32_t i = 0; i < clientApps.GetN(); i++)
            totalSent += DynamicCast<MyUdpClient>(clientApps.Get(i))->GetSent();
        std::cout << "总发包数: " << totalSent << std::endl;
        std::cout << "总接收包数: " << totalReceived << std::endl;
        std::cout << "总丢包数: " << totalDrop << std::endl;
        std::cout << "仿真结束" << std::endl;
        // Simulator::Destroy();
    }
    
    }
    MpiInterface::Disable();
    auto end_time = std::chrono::high_resolution_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::seconds>(end_time - start_time);
    std::cout << "仿真时间: " << duration.count() << " 秒" << std::endl;
    return 0;
}

void
UpdateState(NoccManagerHelper* noccMgr,
            AlgorithmInputData inputdata,
            BusinessManagerHelper& bm,
            NodeContainer& allNodes,
            UserManagerHelper& userMgr,
            std::vector<NodeContainer>& allNodes_vector)
{
    uint32_t systemId = MpiInterface::GetSystemId();
    std::cout << "MPI进程 " << systemId << " 进入 UpdateState, 时间: "
              << Simulator::Now().GetSeconds() << " 秒" << std::endl;

    auto postUpdate = [&]() {
        // 流表写出：仅当 systemId != 0 且 allNodes_vector[0].GetN() > 0
        try
        {
            if (systemId != 0 && allNodes_vector.size() > 0 && allNodes_vector[0].GetN() > 0)
            {
                std::filesystem::create_directories("Statistics_874/output");
                std::string algoForFile =
                    (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
                std::string flowtablePath = "Statistics_874/output/sat0_flowtable_" + algoForFile +
                                            "_" + std::to_string(numBusinesses) + ".txt";
                for (uint32_t i = 0; i < allNodes_vector[0].GetN(); i++)
                {
                    Ptr<Node> sat = allNodes_vector[0].Get(i);
                    if(systemId == 1)
                    {
                        Ptr<NetDevice> satDev;
                        for (uint32_t d = 0; d < sat->GetNDevices(); ++d)
                        {
                            Ptr<NetDevice> dev = sat->GetDevice(d);
                            if (DynamicCast<satelliteNetDevice>(dev))
                            {
                                satDev = dev;
                                break;
                            }
                        }
                        if (satDev)
                        {
                            std::ios_base::openmode mode =
                                firstFlowTableWrite ? std::ios::trunc : std::ios::app;
                            std::ofstream ofs(flowtablePath, mode);
                            if (ofs.is_open())
                            {
                            
                                ofs << "=== 时间 " << Simulator::Now().GetSeconds()
                                    << "s 的0号卫星流表 ===\n";
                                std::streambuf* oldBuf = std::cout.rdbuf(ofs.rdbuf());
                                DynamicCast<satelliteNetDevice>(satDev)->GetFlowtable();
                                std::cout.rdbuf(oldBuf);
                                ofs << "=== 结束 ===\n";
                                ofs.close();
                                firstFlowTableWrite = false;
                            }
                        }
                    }
                }
                // Ptr<Node> sat0 = allNodes_vector[0].Get(0);
                // Ptr<NetDevice> satDev;
                // for (uint32_t d = 0; d < sat0->GetNDevices(); ++d)
                // {
                //     Ptr<NetDevice> dev = sat0->GetDevice(d);
                //     if (DynamicCast<satelliteNetDevice>(dev))
                //     {
                //         satDev = dev;
                //         break;
                //     }
                // }
                // if (satDev)
                // {
                //     std::ios_base::openmode mode =
                //         firstFlowTableWrite ? std::ios::trunc : std::ios::app;
                //     std::ofstream ofs(flowtablePath, mode);
                //     if (ofs.is_open())
                //     {
                    
                //         ofs << "=== 时间 " << Simulator::Now().GetSeconds()
                //             << "s 的0号卫星流表 ===\n";
                //         std::streambuf* oldBuf = std::cout.rdbuf(ofs.rdbuf());
                //         DynamicCast<satelliteNetDevice>(satDev)->GetFlowtable();
                //         std::cout.rdbuf(oldBuf);
                //         ofs << "=== 结束 ===\n";
                //         ofs.close();
                //         firstFlowTableWrite = false;
                //     }
                // }
            }
        }
        catch (const std::exception&)
        {
        }

        if (Simulator::Now() + Seconds(10.0) <= Seconds(g_stop_time))
        {
            Simulator::Schedule(Seconds(10.0),
                                &UpdateState,
                                noccMgr,
                                inputdata,
                                bm,
                                allNodes,
                                userMgr,
                                allNodes_vector);
        }
    };

    if (systemId == 0)
    {
        // Rank 0：BuildGraphOnRank0 -> ConvertGraphToMap -> GetAllBusinessesExt（空）-> ConvertToLBBDInputData -> SendToPythonLBBD -> WaitForDataReceived
        Graph graph = BuildGraphOnRank0(Simulator::Now());
        inputdata.Graph = ConvertGraphToMap(graph);
        const auto& allBusinessesExt = noccMgr->GetAllBusinessesExt();
        std::vector<BusinessExt> businessesExt;
        for (const auto& [id, b] : allBusinessesExt)
            businessesExt.push_back(b);
        int currentTime = static_cast<int>(Simulator::Now().GetSeconds());
        AlgorithmInputDataLBBD lbbdInputData = ConvertToLBBDInputData(
            inputdata.Graph, businessesExt, currentTime, algo_type_internal, orbitNum, orbitSat);
        noccMgr->SendToPythonLBBD(lbbdInputData);
        noccMgr->WaitForDataReceived();
    }
    else
    {
        // 非 0：只 WaitForDataReceived
        noccMgr->WaitForDataReceived();
    }

    postUpdate();
    std::cout << "MPI进程 " << systemId << " 退出 UpdateState, 时间: "
              << Simulator::Now().GetSeconds() << " 秒" << std::endl;
}

void
UpdateStatistics(StatisticsCollector& collector, BusinessManagerHelper& bm)
{
    ApplicationContainer serverApps = bm.GetServerApps();
    ApplicationContainer clientApps = bm.GetClientApps();
    collector.SetServers(serverApps);
    collector.SetClients(clientApps);
    collector.CollectAndOutputStatistics();
    if (Simulator::Now() + Seconds(10.0) <= Seconds(g_stop_time))
    {
        Simulator::Schedule(Seconds(10.0), &UpdateStatistics, collector, bm);
    }
}

void
UpdateStatistics_NoneZero(StatisticsCollector& collector,
                           BusinessManagerHelper& bm,
                           std::vector<uint32_t>& droppacketcount)
{
    collector.CollectAndOutputStatistics_NoneZero();
    if (Simulator::Now() + Seconds(10.0) <= Seconds(g_stop_time))
    {
        Simulator::Schedule(Seconds(10.0), &UpdateStatistics_NoneZero, collector, bm, droppacketcount);
    }
}

void
printtime()
{
    std::cout << "Time " << Simulator::Now().GetSeconds() << std::endl;
    if (Simulator::Now() + Seconds(1.0) <= Seconds(g_stop_time))
    {
        Simulator::Schedule(Seconds(1), &printtime);
    }
}
