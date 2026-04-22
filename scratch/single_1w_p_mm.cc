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
#include "ns3/ground-station.h"
#include "ns3/visible.h"
#include "ns3/vector-extensions.h"

#include <iostream>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <algorithm>
#include <limits>
#include <cmath>
#include <mpi.h>
using namespace ns3;
static const uint32_t SYSTEM_ID_OFFSET = 0;
std::unordered_map<int, int> GatewayToSatelliteMap;
std::unordered_map<int, int> UserToSatelliteMap;
AlgorithmInputData inputdata;
std::string algo_type;
std::string algo_type_internal; // FlowTrace 归一化为 LBBD 的内部算法标识
uint32_t numBusinesses = 0;
int orbitNum = 0;
int orbitSat = 0;
static std::vector<ConstellationConfig> g_constellations;
static std::vector<NodeContainer> g_constellation_sats;
static std::vector<NodeContainer> g_constellation_users;
static std::vector<NodeContainer> g_constellation_gateways;
static std::vector<NodeContainer> g_constellation_noccs;
static uint32_t g_total_satellites = 0;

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
std::vector<uint32_t> p2p_drop_count;
static bool firstFlowTableWrite = true; // 用于标记是否是第一次写入流表文件
static bool firstSatPosWrite = true; // 用于标记是否第一次写入卫星位置

static void
AssignSystemIds(NodeContainer& nodes, uint32_t baseSystemId, uint32_t systemCount)
{
    if (systemCount == 0 || nodes.GetN() == 0)
    {
        return;
    }

    uint32_t nodesPerRank = nodes.GetN() / systemCount;
    uint32_t remainder = nodes.GetN() % systemCount;
    uint32_t index = 0;

    for (uint32_t rank = 0; rank < systemCount; ++rank)
    {
        uint32_t count = nodesPerRank + (rank < remainder ? 1 : 0);
        for (uint32_t i = 0; i < count && index < nodes.GetN(); ++i)
        {
            nodes.Get(index++)->SetAttribute(
                "SystemId",
                UintegerValue(baseSystemId + rank + SYSTEM_ID_OFFSET));
        }
    }
}

static bool
GetNodePosition(const Ptr<Node>& node, Vector& pos)
{
    Ptr<MobilityModel> mob = node->GetObject<MobilityModel>();
    if (!mob)
    {
        return false;
    }
    pos = mob->GetPosition();
    return true;
}

// 每5秒打印0号卫星位置
void PrintSat0Position(NodeContainer& satellites)
{
    try
    {
        std::filesystem::create_directories("Statistics_874/output");
        std::string algoForFile = (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
        std::string posFile = "Statistics_874/output/sat0_position_" + algoForFile + "_" + std::to_string(numBusinesses) + ".txt";

        if (satellites.GetN() > 0)
        {
            Ptr<Node> sat0 = satellites.Get(0);
            Ptr<MobilityModel> mob = sat0->GetObject<MobilityModel>();
            if (mob)
            {
                Vector p = mob->GetPosition();
                std::ios_base::openmode mode = firstSatPosWrite ? std::ios::trunc : std::ios::app;
                std::ofstream ofs(posFile, mode);
                if (ofs.is_open())
                {
                    ofs << "time " << Simulator::Now().GetSeconds() << "s: "
                        << "x=" << p.x << ", y=" << p.y << ", z=" << p.z << "\n";
                    ofs.close();
                    firstSatPosWrite = false;
                }
            }
        }
    }
    catch (const std::exception&)
    {
    }
    Simulator::Schedule(Seconds(5.0), &PrintSat0Position, satellites);
}

static void
PrintSatNeighbors(NodeContainer satellites,
                  const ConstellationConfig& cfg,
                  uint32_t planeIndex,
                  uint32_t satIndex)
{
    if (cfg.orbitNum == 0 || cfg.orbitSat == 0)
    {
        std::cout << "卫星参数无效，无法打印邻居位置。" << std::endl;
        return;
    }
    if (planeIndex >= cfg.orbitNum || satIndex >= cfg.orbitSat)
    {
        std::cout << "卫星索引超出范围: plane=" << planeIndex << ", sat=" << satIndex
                  << std::endl;
        return;
    }

    uint32_t centerIndex = planeIndex * cfg.orbitSat + satIndex;
    Ptr<Node> center = satellites.Get(centerIndex);
    Vector centerPos;
    if (!GetNodePosition(center, centerPos))
    {
        std::cout << "中心卫星缺少MobilityModel，nodeId=" << center->GetId() << std::endl;
        return;
    }

    std::cout << "邻居位置调试 @t=" << Simulator::Now().GetSeconds() << "s"
              << " (constellation=" << cfg.domainName << ")\n";
    std::cout << "Center plane=" << planeIndex << " sat=" << satIndex
              << " nodeId=" << center->GetId()
              << " pos=(" << centerPos.x << "," << centerPos.y << "," << centerPos.z << ")"
              << std::endl;

    auto printNeighbor = [&](const char* label, uint32_t p, uint32_t s) {
        uint32_t idx = p * cfg.orbitSat + s;
        Ptr<Node> node = satellites.Get(idx);
        Vector pos;
        if (!GetNodePosition(node, pos))
        {
            std::cout << label << " plane=" << p << " sat=" << s
                      << " nodeId=" << node->GetId() << " missing mobility" << std::endl;
            return;
        }
        double distance = CalculateDistance(centerPos, pos);
        std::cout << label << " plane=" << p << " sat=" << s
                  << " nodeId=" << node->GetId()
                  << " pos=(" << pos.x << "," << pos.y << "," << pos.z << ")"
                  << " distance=" << distance << " m" << std::endl;
    };

    printNeighbor("DOWN", planeIndex, (satIndex + 1) % cfg.orbitSat);
    printNeighbor("UP", planeIndex, (satIndex + cfg.orbitSat - 1) % cfg.orbitSat);
    printNeighbor("RIGHT", (planeIndex + 1) % cfg.orbitNum, satIndex);
    printNeighbor("LEFT", (planeIndex + cfg.orbitNum - 1) % cfg.orbitNum, satIndex);
}

static uint32_t
GetMaxNodeId(const NodeContainer& nodes)
{
    uint32_t maxId = 0;
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        maxId = std::max(maxId, nodes.Get(i)->GetId());
    }
    return maxId;
}

static void
AppendGraphEdges(const Graph& source, Graph& target)
{
    for (int node = 0; node < source.size(); ++node)
    {
        const auto& neighbors = source.getNeighbors(node);
        for (const auto& neighbor : neighbors)
        {
            target.addEdge(node, neighbor.first, neighbor.second);
            target.addSatEdge(node, neighbor.first, neighbor.second);
        }
    }
}

static Graph
BuildMultiConstellationGraph(const std::vector<NodeContainer>& constellationSats,
                             const std::vector<ConstellationConfig>& constellations,
                             const std::vector<NodeContainer>& constellationUsers,
                             const std::vector<NodeContainer>& constellationGateways,
                             const std::vector<NodeContainer>& constellationNoccs)
{
    const double satVisibleAngle = M_PI / 3.0;
    uint32_t maxNodeId = 0;
    for (const auto& satSet : constellationSats)
    {
        maxNodeId = std::max(maxNodeId, GetMaxNodeId(satSet));
    }
    for (const auto& userSet : constellationUsers)
    {
        maxNodeId = std::max(maxNodeId, GetMaxNodeId(userSet));
    }
    for (const auto& gatewaySet : constellationGateways)
    {
        maxNodeId = std::max(maxNodeId, GetMaxNodeId(gatewaySet));
    }
    for (const auto& noccSet : constellationNoccs)
    {
        maxNodeId = std::max(maxNodeId, GetMaxNodeId(noccSet));
    }

    Graph graph(static_cast<int>(maxNodeId + 1));
    std::vector<Graph> graphs;
    graphs.reserve(constellations.size());
    for (size_t i = 0; i < constellations.size(); ++i)
    {
        graphs.push_back(GenerateConstellationGraph(constellationSats[i], constellations[i]));
    }
    for (const auto& subGraph : graphs)
    {
        AppendGraphEdges(subGraph, graph);
    }

    uint32_t userOffset = 0;
    uint32_t gatewayOffset = 0;
    uint32_t satOffset = 0;

    for (size_t idx = 0; idx < constellations.size(); ++idx)
    {
        const NodeContainer& sats = constellationSats[idx];
        const NodeContainer& users = constellationUsers[idx];
        const NodeContainer& gateways = constellationGateways[idx];
        const NodeContainer& nocc = constellationNoccs[idx];

        std::vector<uint32_t> satNodeIds;
        std::vector<Vector3D> satPositions;
        satNodeIds.reserve(sats.GetN());
        satPositions.reserve(sats.GetN());
        for (uint32_t i = 0; i < sats.GetN(); ++i)
        {
            Ptr<Node> sat = sats.Get(i);
            satNodeIds.push_back(sat->GetId());
            satPositions.push_back(
                sat->GetObject<SatellitePositionMobilityModel>()->GetPosition());
        }

        for (uint32_t i = 0; i < users.GetN(); ++i)
        {
            Ptr<Node> userNode = users.Get(i);
            Vector3D userPos = userNode->GetObject<MobilityModel>()->GetPosition();
            double userVisibleAngle =
                (90.0 - userNode->GetObject<GroundStation>()->GetMinElevationAngle()) * M_PI /
                180.0;

            double bestDistance = std::numeric_limits<double>::infinity();
            int bestSatIndex = -1;
            for (size_t s = 0; s < satPositions.size(); ++s)
            {
                double distance = Magnitude(satPositions[s] - userPos);
                if (distance < bestDistance &&
                    Sat_GS_Visible(satPositions[s], userPos, satVisibleAngle, userVisibleAngle))
                {
                    bestDistance = distance;
                    bestSatIndex = static_cast<int>(s);
                }
            }
            if (bestSatIndex != -1)
            {
                uint32_t userNodeId = userNode->GetId();
                uint32_t satNodeId = satNodeIds[bestSatIndex];
                graph.addEdge(satNodeId, userNodeId, bestDistance);
                graph.addEdge(userNodeId, satNodeId, bestDistance);
                graph.UserToSatelliteMap[static_cast<int>(userOffset + i)] =
                    static_cast<int>(satOffset + bestSatIndex);
            }
        }

        std::vector<int> satFlag(satNodeIds.size(), 0);
        for (uint32_t i = 0; i < gateways.GetN(); ++i)
        {
            Ptr<Node> gatewayNode = gateways.Get(i);
            Vector3D gatewayPos = gatewayNode->GetObject<MobilityModel>()->GetPosition();
            double bestDistance = std::numeric_limits<double>::infinity();
            int bestSatIndex = -1;
            for (size_t s = 0; s < satPositions.size(); ++s)
            {
                double distance = Magnitude(satPositions[s] - gatewayPos);
                if (distance < bestDistance && satFlag[s] <= 1)
                {
                    bestDistance = distance;
                    bestSatIndex = static_cast<int>(s);
                }
            }
            if (bestSatIndex != -1)
            {
                uint32_t gatewayNodeId = gatewayNode->GetId();
                uint32_t satNodeId = satNodeIds[bestSatIndex];
                graph.addEdge(satNodeId, gatewayNodeId, bestDistance);
                graph.addEdge(gatewayNodeId, satNodeId, bestDistance);
                graph.addSatEdge(satNodeId, gatewayNodeId, bestDistance);
                graph.addSatEdge(gatewayNodeId, satNodeId, bestDistance);
                satFlag[bestSatIndex]++;
                graph.GatewayToSatelliteMap[static_cast<int>(gatewayOffset + i)] =
                    static_cast<int>(satOffset + bestSatIndex);
            }
        }

        if (nocc.GetN() > 0)
        {
            Vector3D noccPos = nocc.Get(0)->GetObject<MobilityModel>()->GetPosition();
            uint32_t noccNodeId = nocc.Get(0)->GetId();
            for (uint32_t i = 0; i < gateways.GetN(); ++i)
            {
                Ptr<Node> gatewayNode = gateways.Get(i);
                Vector3D gatewayPos = gatewayNode->GetObject<MobilityModel>()->GetPosition();
                double distance = Magnitude(noccPos - gatewayPos) + 50000000.0;
                uint32_t gatewayNodeId = gatewayNode->GetId();
                graph.addEdge(noccNodeId, gatewayNodeId, distance);
                graph.addEdge(gatewayNodeId, noccNodeId, distance);
            }
        }

        satOffset += sats.GetN();
        userOffset += users.GetN();
        gatewayOffset += gateways.GetN();
    }

    return graph;
}

static Ptr<GSLNetDevice>
FindGslDevice(const Ptr<Node>& node)
{
    for (uint32_t i = 0; i < node->GetNDevices(); ++i)
    {
        Ptr<GSLNetDevice> dev = DynamicCast<GSLNetDevice>(node->GetDevice(i));
        if (dev)
        {
            return dev;
        }
    }
    return nullptr;
}

// void MacTxDropCallback(Ptr<const Packet> packet)
// {
//     p2p_drop_count.push_back(packet->GetUid());
// }
int
main(int argc, char* argv[])
{
    // GlobalValue::Bind("SimulatorImplementationType", StringValue("ns3::RealtimeSimulatorImpl"));
    //记录开始时间
    auto start_time = std::chrono::high_resolution_clock::now();
    MpiInterface::Enable(&argc, &argv);
    GlobalValue::Bind("ChecksumEnabled", BooleanValue(true));
    // LogComponentEnable("UserManager", LOG_LEVEL_INFO);
    LogComponentEnable("NoccManagerHelper", LOG_LEVEL_INFO);

    uint32_t systemId = MpiInterface::GetSystemId();
    uint32_t systemCount = MpiInterface::GetSize();
    std::cout << "Starting simulation" << std::endl;
    std::cout << "MPI Rank: " << systemId << " / Total MPI processes: " << systemCount
              << std::endl;

    // 1. 参数设置
    ConstellationConfig baseConfig;
    UserConfig user;
    GatewayConfig gateway;
    std::vector<Coordinate3D> gatewayCoords;
    Vector nocc_location;
    BusinessConfig business;

    //PolicyConfig policy;
    uint32_t slot_duration = 0;
    uint32_t     slot_time = 0;
    double simulate_end = 0;
    uint32_t printConstellation = 0;
    uint32_t printPlane = 0;
    uint32_t printSat = 0;
    double printTime = 1.0;
    bool nullmsg = false;

    CommandLine cmd;
    cmd.AddValue("printConstellation",
                 "Constellation index to print (0-based).",
                 printConstellation);
    cmd.AddValue("printPlane", "Orbit plane index within constellation.", printPlane);
    cmd.AddValue("printSat", "Satellite index within orbit plane.", printSat);
    cmd.AddValue("printTime", "Simulation time to print neighbor positions.", printTime);
    cmd.AddValue("nullmsg", "Enable the use of null-message synchronization", nullmsg);
    cmd.Parse(argc, argv);

    if (nullmsg)
    {
        GlobalValue::Bind("SimulatorImplementationType",
                          StringValue("ns3::NullMessageSimulatorImpl"));
    }
    else
    {
        GlobalValue::Bind("SimulatorImplementationType",
                          StringValue("ns3::DistributedSimulatorImpl"));
    }

    // LoadConfigFromFile("Statistics_874/data/config.json",
    //                    XW, user, gateway, gatewayCoords,
    //                    nocc_location, business, numBusinesses ,policy,
    //                    slot_duration, slot_time, simulate_end, algo_type,
    //                    orbitNum, orbitSat);
    
    LoadConfigFromFile("scratch/config.json",
                       baseConfig, user, gateway, gatewayCoords,
                       nocc_location, business, numBusinesses,
                       slot_duration, slot_time, simulate_end, algo_type,
                       orbitNum, orbitSat);

    // 进程数参数设置
    uint32_t sat_rank = 1;
    uint32_t usr_rank = 1;
    if (systemId == 0 && systemCount != sat_rank + usr_rank)
    {
        std::cout << "Warning: MPI进程总数(" << systemCount
                  << ")与配置的sat_rank+usr_rank(" << (sat_rank + usr_rank)
                  << ")不一致。" << std::endl;
    }

    ConstellationConfig c28_120 = baseConfig;
    c28_120.domainName = "TLE_28_120";
    c28_120.tle = "TLE_28_120.txt";
    c28_120.orbitNum = 28;
    c28_120.orbitSat = 120;
    c28_120.phaseFactor = 0;

    ConstellationConfig c30_120 = baseConfig;
    c30_120.domainName = "TLE_30_120";
    c30_120.tle = "TLE_30_120.txt";
    c30_120.orbitNum = 30;
    c30_120.orbitSat = 120;
    c30_120.phaseFactor = 0;

    ConstellationConfig c48_110 = baseConfig;
    c48_110.domainName = "TLE_48_110";
    c48_110.tle = "TLE_48_110.txt";
    c48_110.orbitNum = 48;
    c48_110.orbitSat = 110;
    c48_110.phaseFactor = 0;

    // 将星座参数添加到vector中
    std::vector<ConstellationConfig> constellations;
    constellations.push_back(c28_120);
    constellations.push_back(c30_120);
    constellations.push_back(c48_110);
    g_constellations = constellations;

    // 转换为PosList格式
    PosList gatewayPosList;
    for (const auto& coord : gatewayCoords)
    {
        gatewayPosList.emplace_back(coord.lon, coord.lat, coord.height);
    }

    std::cout << "开始创建仿真节点..." << std::endl;
    // 若外部配置为 FlowTrace，则内部逻辑视为 LBBD（仅影响算法交互，不影响文件命名）
    algo_type_internal = (algo_type == "FlowTrace") ? std::string("LBBD") : algo_type;
    //***********************  3. 创建仿真节点  ***********************
    // 生成卫星节点
    SatelliteManagerHelper satMgr;
    NodeContainer satellites_28_120 = satMgr.GenerateSat(c28_120.tle);
    NodeContainer satellites_30_120 = satMgr.GenerateSat(c30_120.tle);
    NodeContainer satellites_48_110 = satMgr.GenerateSat(c48_110.tle);

    NodeContainer satellites;
    satellites.Add(satellites_28_120);
    satellites.Add(satellites_30_120);
    satellites.Add(satellites_48_110);
    g_constellation_sats = {satellites_28_120, satellites_30_120, satellites_48_110};
    g_total_satellites = satellites.GetN();
    orbitNum = static_cast<int>(g_total_satellites);
    orbitSat = 1;
    AssignSystemIds(satellites, 0, sat_rank);

    // 生成用户、信关站、NOCC节点
    UserManagerHelper userMgr;
    NoccManagerHelper noccMgr;
    userMgr.SetUserDistribution(user.totalUser, uniform);
    userMgr.SetUserPosList(user.userPositions);
    userMgr.SetGate(5, gatewayPosList);
    userMgr.SetGatewayBps(DataRate("4Gbps"), DataRate("4Gbps"));
    userMgr.SetUserLinkRate(DataRate("500Mbps"));
    std::vector<NodeContainer> constellation_users;
    std::vector<NodeContainer> constellation_gateways;
    std::vector<NodeContainer> constellation_noccs;
    NodeContainer users;
    NodeContainer gateways;
    NodeContainer noccs;
    for (size_t i = 0; i < constellations.size(); ++i)
    {
        NodeContainer users_i = userMgr.GenerateUser();
        constellation_users.push_back(users_i);
        users.Add(users_i);
    }
    for (size_t i = 0; i < constellations.size(); ++i)
    {
        NodeContainer gateways_i = userMgr.GenerateGateway();
        constellation_gateways.push_back(gateways_i);
        gateways.Add(gateways_i);
    }
    for (size_t i = 0; i < constellations.size(); ++i)
    {
        NodeContainer nocc_i =
            userMgr.GenerateNOCC(nocc_location.x, nocc_location.y, nocc_location.z);
        constellation_noccs.push_back(nocc_i);
        noccs.Add(nocc_i);
    }
    g_constellation_users = constellation_users;
    g_constellation_gateways = constellation_gateways;
    g_constellation_noccs = constellation_noccs;

    AssignSystemIds(users, sat_rank, usr_rank);
    for (uint32_t i = 0; i < gateways.GetN(); ++i)
    {
        gateways.Get(i)->SetAttribute("SystemId",
                                      UintegerValue(sat_rank + SYSTEM_ID_OFFSET));
    }
    for (uint32_t i = 0; i < noccs.GetN(); ++i)
    {
        noccs.Get(i)->SetAttribute("SystemId",
                                   UintegerValue(sat_rank + SYSTEM_ID_OFFSET));
    }

    if (systemId == 0)
    {
        if (printConstellation < g_constellation_sats.size() && printTime >= 0.0)
        {
            Simulator::Schedule(Seconds(printTime),
                                &PrintSatNeighbors,
                                g_constellation_sats[printConstellation],
                                g_constellations[printConstellation],
                                printPlane,
                                printSat);
        }
        else
        {
            std::cout << "printConstellation 超出范围或 printTime < 0，跳过打印。"
                      << std::endl;
        }
    }

    // 将所有节点添加到allNodes容器中
    NodeContainer allNodes;
    allNodes.Add(satellites);
    allNodes.Add(users);
    allNodes.Add(gateways);
    allNodes.Add(noccs);

    //***********************  3. end  ***********************

    if (systemId == 0)
    {
        // 为三个星座分别建图并合并
        std::cout << "开始为三个星座分别建图..." << std::endl;
        Graph graph_28_120 = GenerateConstellationGraph(satellites_28_120, c28_120);
        std::cout << "TLE_28_120星座图构建完成，包含 " << satellites_28_120.GetN()
                  << " 颗卫星" << std::endl;
        Graph graph_30_120 = GenerateConstellationGraph(satellites_30_120, c30_120);
        std::cout << "TLE_30_120星座图构建完成，包含 " << satellites_30_120.GetN()
                  << " 颗卫星" << std::endl;
        Graph graph_48_110 = GenerateConstellationGraph(satellites_48_110, c48_110);
        std::cout << "TLE_48_110星座图构建完成，包含 " << satellites_48_110.GetN()
                  << " 颗卫星" << std::endl;
    }

    // 4. 创建仿真链路并分配IP
    NetDeviceContainer gsl;
    NetDeviceContainer gnl;
    for (size_t i = 0; i < constellations.size(); ++i)
    {
        gsl.Add(userMgr.GenerateGSLLink(g_constellation_sats[i],
                                        g_constellation_users[i],
                                        g_constellation_gateways[i]));
        gnl.Add(userMgr.GenerateGNLink(g_constellation_gateways[i],
                                       g_constellation_noccs[i]));
    }
    NetDeviceContainer isl_28_120 = satMgr.GenerateLink(satellites_28_120, c28_120);
    NetDeviceContainer isl_30_120 = satMgr.GenerateLink(satellites_30_120, c30_120);
    NetDeviceContainer isl_48_110 = satMgr.GenerateLink(satellites_48_110, c48_110);

    std::vector<std::map<Direction, uint32_t>> portMaps = satMgr.GetPortMaps();
    std::vector<std::unordered_map<uint32_t, uint32_t>> neighborPortMaps =
        satMgr.GetNeighborPortMaps();
    if (systemId == 0)
    {
        std::ofstream file1("portMaps.txt");
        size_t portDumpCount = std::min(portMaps.size(),
                                        static_cast<size_t>(g_total_satellites));
        for (size_t nodeId = 0; nodeId < portDumpCount; ++nodeId)
        {
            const auto& portMap = portMaps[nodeId];
            file1 << "Node " << nodeId << " PortMaps: ";
            for (const auto& [direction, port] : portMap)
            {
                file1 << direction << ":" << port << " ";
            }
            file1 << std::endl;
        }
        file1.close();
    }
    NetDeviceContainer isl;
    isl.Add(isl_28_120);
    isl.Add(isl_30_120);
    isl.Add(isl_48_110);
    // 星间链路增加portmaps返回

    NetDeviceContainer sgw_28_120 = satMgr.GenerateSGW(satellites_28_120, c28_120.crossGateway);
    NetDeviceContainer sgw_30_120 = satMgr.GenerateSGW(satellites_30_120, c30_120.crossGateway);
    NetDeviceContainer sgw_48_110 = satMgr.GenerateSGW(satellites_48_110, c48_110.crossGateway);
    NetDeviceContainer sgw;
    sgw.Add(sgw_28_120);
    sgw.Add(sgw_30_120);
    sgw.Add(sgw_48_110);

    Ipv4AddressHelper address;
    address.SetBase("10.0.0.0", "255.0.0.0");
    Ipv4InterfaceContainer gslIf = userMgr.AssignGSLIp(gsl, address);
    address.SetBase("100.0.0.0", "255.0.0.0");
    Ipv4InterfaceContainer gnlIf = userMgr.AssignGNLIp(gnl, address);
    address.SetBase("172.0.0.0", "255.0.0.0");
    Ipv4InterfaceContainer islIf = satMgr.AssignISLIP(isl, address);
    address.SetBase("200.0.0.0", "255.0.0.0");
    Ipv4InterfaceContainer sgwIf = satMgr.AssignISLIP(sgw, address);

    std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac = userMgr.PopulateArpCaches(allNodes);

    // 5. 初始化NOCC控制器
    noccMgr.SetMembers(constellations, ip2mac, slot_duration, slot_time);
    noccMgr.SetMembers(c28_120.orbitNum,
                       c28_120.orbitSat,
                       c28_120.phaseFactor,
                       ip2mac,
                       slot_duration,
                       slot_time);

    // 创建交互信息输出文件（LBBD 在文件名中替换为 FlowTrace）
    std::string algoForFile = (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
    std::string dataDir = "Statistics_874/data-" + std::to_string(numBusinesses);
    std::string interactionFile = dataDir + "/simulation_algorithm_interaction_" + 
                                  std::to_string(orbitNum) + "_" + std::to_string(orbitSat) + 
                                  "_" + algoForFile + "_" + std::to_string(numBusinesses) + ".txt";
    
    // 设置NOCC管理器的输出文件
    noccMgr.SetInteractionOutputFile(interactionFile);

    if (systemId == 0)
    {
        // 写入文件头信息
        std::filesystem::create_directories(dataDir);
        std::ofstream interactionOut(interactionFile);
        if (interactionOut.is_open())
        {
            interactionOut << "=== 仿真与算法交互信息记录 ===" << std::endl;
            interactionOut << "仿真参数: 轨道数=" << orbitNum << ", 每轨卫星数=" << orbitSat
                           << std::endl;
            interactionOut << "算法类型: " << algo_type << std::endl;
            interactionOut << "业务数量: " << numBusinesses << std::endl;
            interactionOut << "仿真总时长: " << simulate_end << "秒" << std::endl;
            interactionOut << "=================================" << std::endl;
            interactionOut.close();
            std::cout << "交互信息将保存到: " << interactionFile << std::endl;
        }
    }

    // 设置轨道参数（为了兼容旧的 InitializeFlowtable 函数）
    // 使用第一个星座的参数作为默认值

    noccMgr.SetNumbers(satellites.GetN(), users.GetN());
    noccMgr.SetportMaps(&portMaps);
    noccMgr.SetNeighborPortMaps(&neighborPortMaps);
    noccMgr.m_droppacketcount.resize(10000);
    NetDeviceContainer switches =
        noccMgr.InitializeSwitch(gsl, isl, gnl, satellites, users, gateways, noccs);
    noccMgr.SetRoutingProtocol(satellites, users, gateways, noccs);
    noccMgr.SetAllNodes(allNodes);

    // 6. 生成业务
    std::cout << "开始生成业务" << std::endl;
    BusinessManagerHelper bm;
    bm.SetBusinessRatios(1, 0); // 高优先级：0.2，QoS保障：0.8
    
    
    std::map<QoSBusinessSubtype, double> subtypeRatios = {{File, 0.4},
                                                          {Streaming, 0.2},
                                                          {Command, 0.2},
                                                          {Interactive, 0.1},
                                                          {RemoteControl, 0.1}};                                                 
    
    
    
    bm.SetHighPriorityBandwidth(40.0, 40.0);   // 设置高优先级业务带宽范围（40-60Mbps）
    bm.SetQoSDefaultBandwidth(File, 60.0);
    bm.SetQoSDefaultBandwidth(Streaming, 15.0);
    bm.SetQoSDefaultBandwidth(Command, 15.0);
    // Interactive 和 RemoteControl 使用双向带宽配置
    bm.SetQoSDefaultBandwidthBidirectional(Interactive, 5.0, 5.0);    // 上行5Mbps，下行5Mbps
    bm.SetQoSDefaultBandwidthBidirectional(RemoteControl, 0.01, 0.1);  // 上行10kbps，下行100kbps
    bm.SetQoSSubtypeRatios(subtypeRatios);
    
    // 设置各类型业务的权重
    bm.SetBusinessWeights(20.0,   // 高优先级业务权重
                          1.0,    // File 权重
                          2.0,    // Streaming 权重
                          3.0,    // Command 权重
                          4.0,    // Interactive 权重
                          5.0);   // RemoteControl 权重
    

    
    std::vector<BusinessExt> businessesExt;
    uint32_t constellationCount = static_cast<uint32_t>(constellations.size());
    std::vector<uint32_t> businessesPerConstellation(constellations.size(),
                                                     numBusinesses / constellationCount);
    uint32_t remainder = numBusinesses % constellationCount;
    for (size_t i = 0; i < remainder; ++i)
    {
        businessesPerConstellation[i]++;
    }

    uint32_t totalUsers = users.GetN();
    uint32_t flowOffset = 0;
    int businessOffset = 0;
    uint32_t userOffset = 0;
    uint32_t gatewayOffset = 0;
    for (size_t i = 0; i < constellations.size(); ++i)
    {
        const NodeContainer& users_i = g_constellation_users[i];
        const NodeContainer& gateways_i = g_constellation_gateways[i];
        if (users_i.GetN() == 0 || gateways_i.GetN() == 0)
        {
            continue;
        }

        bm.ExtractUserPositionsFromNodes(users_i);
        auto localBusinesses = bm.GenerateBusinesses(businessesPerConstellation[i],
                                                     1,
                                                     users_i.GetN(),
                                                     gateways_i.GetN(),
                                                     1.0,
                                                     0.0,
                                                     0.0);

        int localMaxBusinessId = -1;
        int userStartLocal = 1;
        int gatewayStartLocal = userStartLocal + static_cast<int>(users_i.GetN());
        uint32_t userBase = g_total_satellites + userOffset;
        uint32_t gatewayBase = g_total_satellites + totalUsers + gatewayOffset;
        for (auto& business : localBusinesses)
        {
            auto remapId = [&](int nodeId) -> int {
                if (nodeId >= gatewayStartLocal)
                {
                    return static_cast<int>(gatewayBase + (nodeId - gatewayStartLocal));
                }
                return static_cast<int>(userBase + (nodeId - userStartLocal));
            };

            business.SourceUserID = remapId(business.SourceUserID);
            business.DestinationUserID = remapId(business.DestinationUserID);
            business.FlowID += static_cast<int>(flowOffset);
            business.BusinessID += businessOffset;
            if (business.PairID >= 0)
            {
                business.PairID += businessOffset;
            }
            localMaxBusinessId = std::max(localMaxBusinessId, business.BusinessID);
            businessesExt.push_back(business);
        }

        flowOffset += localBusinesses.size();
        userOffset += users_i.GetN();
        gatewayOffset += gateways_i.GetN();
        if (localMaxBusinessId >= 0)
        {
            businessOffset = localMaxBusinessId + 1;
        }
    }
    noccMgr.SetAllBusinesses(businessesExt);
    BusinessCount = businessesExt.size();

    std::map<uint32_t, uint32_t> dropbusiness_map;
    // 初始化为全0
    for (uint32_t i = 0; i < BusinessCount; i++)
    {
        dropbusiness_map.insert({i, 0});
    }
    noccMgr.m_dropbusiness_map = &dropbusiness_map;

    // // 打印生成的业务列表和统计信息b
    // bm.PrintBusinessList(businessesExt);
    // bm.PrintBusinessStatistics(businessesExt);
    if (systemId == 0)
    {
        // 创建业务数据文件
        std::string outfile =
            dataDir + "/businesses_generated_" + std::to_string(orbitNum) + "_" +
            std::to_string(orbitSat) + "_" + algoForFile + "_" +
            std::to_string(numBusinesses) + ".txt";
        // 确保目录存在
        std::filesystem::create_directories(dataDir);
        std::ofstream businessFile(outfile);
        if (!businessFile.is_open())
        {
            std::cerr << "无法创建业务数据文件 {businesses_generated.txt}" << std::endl;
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
                         << business.Type << " " << business.MajorType << " "
                         << business.Subtype << " " << business.QoSLevel << " "
                         << business.RequiredBandwidth << " " << business.Weight << " "
                         << business.UplinkRatio << " " << business.DownlinkRatio << " "
                         << business.PairID << std::endl;
        }

        businessFile.close();
        std::cout << "业务数据已保存到 businesses_generated.txt" << std::endl;
    }

    inputdata.Businesses = ConvertBusinessExtToSimple(businessesExt);
    inputdata.CurrentTime = static_cast<int>(Simulator::Now().GetSeconds());
    // std::cout<<t<<std::endl;

    // noccMgr.SendToPython(inputdata);  // 移除这里的调用
    if (systemId == 0)
    {
        noccMgr.ReceiveFromPython(9091, 0.0, simulate_end + 20.0);
    }
    // 读取onoff数据到std::vector<std::vector<uint32_t>> businessSchedules
    std::vector<std::vector<uint32_t>> data;
    std::ifstream infile("onofftime2.txt");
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
    allNodes_vector.push_back(satellites);
    allNodes_vector.push_back(users);
    allNodes_vector.push_back(gateways);
    allNodes_vector.push_back(noccs);
    // 将inputdata传递给UpdateState函数
    Simulator::Schedule(Seconds(1),
                        &UpdateState,
                        &noccMgr,
                        inputdata,
                        bm,
                        allNodes,
                        userMgr,
                        allNodes_vector);
    // 创建统计收集器
    StatisticsCollector collector = StatisticsCollector(uint32_t(0),
                                                        std::string("874_v4_NoneZero"),
                                                        &businessesExt,
                                                        allNodes,
                                                        satellites,
                                                        bm.GetClientApps(),
                                                        serverApps);
    collector.m_droppacketcount = &noccMgr.m_droppacketcount;
    collector.businessCount = BusinessCount;
    collector.ClearStatistics();
    Simulator::Schedule(Seconds(1.1),
                        &UpdateStatistics_NoneZero,
                        collector,
                        bm,
                        noccMgr.m_droppacketcount);
    if (systemId == 0)
    {
        // 启动0号卫星位置定时输出（每5秒）
        Simulator::Schedule(Seconds(1.0), &PrintSat0Position, satellites);
        printtime();

        // 在10秒时打印开始发包
        Simulator::Schedule(Seconds(11.0), []() {
            std::cout << "开始发包" << std::endl;
        });
    }

    Simulator::Stop(Seconds(simulate_end + 20.0));
    
    if (systemId == 0)
    {
        // 在结束前打印结束发包
        Simulator::Schedule(Seconds(simulate_end), []() {
            std::cout << "结束发包" << std::endl;
        });
    }
    
    Simulator::Run();
    // Simulator::Destroy();

    std::cout << "仿真结束" << std::endl;
    uint64_t totalReceived = 0;
    for (uint32_t i = 0; i < serverApps.GetN(); i++)
    {
        if (DynamicCast<MyUdpServer>(serverApps.Get(i))->GetReceived() != 0)
        {
            // std::cout << "Server " << i
            //           << " received: " << DynamicCast<MyUdpServer>(serverApps.Get(i))->GetReceived()
            //           << std::endl;
        }
        // 求和
        totalReceived += DynamicCast<MyUdpServer>(serverApps.Get(i))->GetReceived();
    }
    // 求和droppacketcount值
    uint64_t totalDrop = 0;
    for (uint32_t i = 0; i < noccMgr.m_droppacketcount.size(); i++)
    {
        totalDrop += noccMgr.m_droppacketcount[i];
    }
    // totalReceived += totalDrop;
    // 打印clientapps的发送
    uint64_t totalSent = 0;
    // auto clientApps = bm.GetClientApps();
    for (uint32_t i = 0; i < clientApps.GetN(); i++)
    {
        if (DynamicCast<MyUdpClient>(clientApps.Get(i)))
        {
            // std::cout << "Client " << i
            //           << " flowId: " << DynamicCast<MyUdpClient>(clientApps.Get(i))->GetFlowId()
            //           << " sent: " << DynamicCast<MyUdpClient>(clientApps.Get(i))->GetSent()
            //           << std::endl;
        }
        totalSent += DynamicCast<MyUdpClient>(clientApps.Get(i))->GetSent();
    }
    if (systemId == 0)
    {
        std::cout << "totalSent: " << totalSent << std::endl;
        std::cout << "totalReceived: " << totalReceived << std::endl;
        std::cout << "totalDrop: " << totalDrop << std::endl;

        std::ofstream file("gsl_count.txt");

        for (uint32_t i = 0; i < users.GetN(); i++)
        {
            Ptr<GSLNetDevice> dev1 = FindGslDevice(users.Get(i));
            if (!dev1)
            {
                continue;
            }
            file << "user " << i << " " << "tx: " << dev1->txcount << " "
                 << "rx: " << dev1->rxcount << std::endl;
        }
        for (uint32_t i = 0; i < gateways.GetN(); i++)
        {
            Ptr<GSLNetDevice> dev1 = FindGslDevice(gateways.Get(i));
            if (!dev1)
            {
                continue;
            }
            file << "Gateway " << i << " " << "tx: " << dev1->txcount << " "
                 << "rx: " << dev1->rxcount << std::endl;
        }

        // // 打印令牌桶统计信息
        // std::cout << "\n=== 令牌桶限速统计信息 ===" << std::endl;

        // 使用之前保存的switches容器
        file << "Total switches: " << switches.GetN() << std::endl;

        for (uint32_t i = 0; i < satellites.GetN(); i++)
        {
            Ptr<NetDevice> device = switches.Get(i);
            std::string deviceType = device->GetInstanceTypeId().GetName();
            file << "Switch " << i << " type: " << deviceType << std::endl;

            if (deviceType.find("satelliteNetDevice") != std::string::npos)
            {
                Ptr<satelliteNetDevice> satDevice = DynamicCast<satelliteNetDevice>(device);
                if (satDevice)
                {
                    file << "Switch " << i << " Token Bucket Stats:" << std::endl;
                    satDevice->PrintTokenBucketStats(file);
                }
                else
                {
                    file << "Failed to cast to satelliteNetDevice" << std::endl;
                }
            }
        }
        for (uint32_t i = 0; i < isl.GetN(); i++)
        {
            Ptr<PointToPointNetDevice> dev = DynamicCast<PointToPointNetDevice>(isl.Get(i));
            file << "isl " << i << " dropcount: " << dev->m_dropcount << std::endl;
        }
        file.close();
    }
    // Simulator::Destroy();
    //记录结束时间
    auto end_time = std::chrono::high_resolution_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::seconds>(end_time - start_time);
    std::cout << "仿真时间: " << duration.count() << "秒" << std::endl;
    MpiInterface::Disable();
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
    if (systemId == 0)
    {
        // 主进程：发送数据到Python服务器并等待响应
        std::cout << "UpdateState: 当前仿真时间: " << Simulator::Now().GetSeconds() << " 秒"
                  << std::endl;
        std::cout << "UpdateState: 发送数据到Python服务器" << std::endl;

        // 记录交互信息到文件（LBBD 在文件名中替换为 FlowTrace）
        std::string algoForFile = (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
        std::string dataDir = "Statistics_874/data-" + std::to_string(numBusinesses);
        std::string interactionFile = dataDir + "/simulation_algorithm_interaction_" +
                                      std::to_string(orbitNum) + "_" +
                                      std::to_string(orbitSat) + "_" + algoForFile + "_" +
                                      std::to_string(numBusinesses) + ".txt";
        std::ofstream interactionOut(interactionFile, std::ios::app);
        if (interactionOut.is_open())
        {
            interactionOut << "\n--- UpdateState 周期开始 ---" << std::endl;
            interactionOut << "时间: " << Simulator::Now().GetSeconds() << "秒" << std::endl;
            interactionOut << "准备发送数据到算法服务器" << std::endl;
        }

        // 建立整个网络的图（多星座合并）
        Graph graph_all = BuildMultiConstellationGraph(g_constellation_sats,
                                                       g_constellations,
                                                       g_constellation_users,
                                                       g_constellation_gateways,
                                                       g_constellation_noccs);
        inputdata.Graph = ConvertGraphToMap(graph_all);

        // 使用LBBD算法
        std::cout << "UpdateState: 使用算法" << algo_type << ",发送数据到Python服务器"
                  << std::endl;

        // 获取当前时间（秒）
        int currentTime = static_cast<int>(Simulator::Now().GetSeconds());

        // 获取所有业务信息
        const auto& allBusinessesExt = noccMgr->GetAllBusinessesExt();
        std::vector<BusinessExt> businessesExt;
        for (const auto& [id, business] : allBusinessesExt)
        {
            businessesExt.push_back(business);
        }

        // 记录算法输入信息
        if (interactionOut.is_open())
        {
            interactionOut << "算法类型: " << algo_type << std::endl;
            interactionOut << "当前时间: " << currentTime << "秒" << std::endl;
            interactionOut << "业务数量: " << businessesExt.size() << std::endl;
            interactionOut << "图节点数量: " << inputdata.Graph.size() << std::endl;

            // 记录详细的业务信息
            interactionOut << "当前周期业务详细信息:" << std::endl;
            for (const auto& business : businessesExt)
            {
                interactionOut << "  业务ID: " << business.BusinessID
                               << ", 源节点: " << business.SourceUserID
                               << ", 目标节点: " << business.DestinationUserID
                               << ", 类型: " << business.Type
                               << ", 主要类型: " << business.MajorType
                               << ", 子类型: " << business.Subtype
                               << ", QoS级别: " << business.QoSLevel
                               << ", 带宽需求: " << business.RequiredBandwidth
                               << ", 权重: " << business.Weight
                               << ", 上行比例: " << business.UplinkRatio
                               << ", 下行比例: " << business.DownlinkRatio
                               << ", 配对ID: " << business.PairID << std::endl;
            }

            // 记录图结构信息（仅记录节点数量，不输出详细连接）
            interactionOut << "当前周期图结构信息: 节点数量=" << inputdata.Graph.size()
                           << std::endl;

            interactionOut << "发送数据到Python服务器..." << std::endl;
        }

        // 转换为LBBD格式
        AlgorithmInputDataLBBD lbbdInputData =
            ConvertToLBBDInputData(inputdata.Graph,
                                   businessesExt,
                                   currentTime,
                                   algo_type_internal,
                                   orbitNum,
                                   orbitSat);

        noccMgr->SendToPythonLBBD(lbbdInputData);

        // 阻塞等待Python服务器返回数据
        std::cout << "UpdateState: 开始等待Python服务器响应..." << std::endl;
        if (interactionOut.is_open())
        {
            interactionOut << "等待算法响应..." << std::endl;
        }
        noccMgr->WaitForDataReceived();
        std::cout << "UpdateState: Python服务器响应完成，继续执行" << std::endl;
        if (interactionOut.is_open())
        {
            interactionOut << "算法响应完成，开始更新流表" << std::endl;
        }

        // Rank 0 收到Python响应后，使用MPI广播将业务路径发送给其他rank
        std::cout << "UpdateState: Rank 0 开始MPI广播业务路径..." << std::endl;
        noccMgr->BroadcastBusinessPaths();

        // 将0号卫星的流表输出到文件（每个周期一次）
        try
        {
            // 确保输出目录存在
            std::filesystem::create_directories("Statistics_874/output");
            std::string algoForFile2 =
                (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
            std::string flowtablePath = "Statistics_874/output/sat0_flowtable_" +
                                        algoForFile2 + "_" +
                                        std::to_string(numBusinesses) + ".txt";

            // 获取0号卫星节点并查找其satelliteNetDevice
            if (allNodes_vector.size() > 0 && allNodes_vector[0].GetN() > 0)
            {
                Ptr<Node> sat0 = allNodes_vector[0].Get(0);
                Ptr<NetDevice> satDev;
                for (uint32_t d = 0; d < sat0->GetNDevices(); ++d)
                {
                    Ptr<NetDevice> dev = sat0->GetDevice(d);
                    if (DynamicCast<satelliteNetDevice>(dev))
                    {
                        satDev = dev;
                        break;
                    }
                }

                if (satDev)
                {
                    // 第一次运行清空文件，之后追加
                    std::ios_base::openmode mode =
                        firstFlowTableWrite ? std::ios::trunc : std::ios::app;
                    std::ofstream ofs(flowtablePath, mode);
                    if (ofs.is_open())
                    {
                        ofs << "=== 时间 " << Simulator::Now().GetSeconds()
                            << "s 的0号卫星流表 ===\n";
                        // 临时重定向cout到文件，复用设备自带的打印函数
                        std::streambuf* oldBuf = std::cout.rdbuf(ofs.rdbuf());
                        DynamicCast<satelliteNetDevice>(satDev)->GetFlowtable();
                        std::cout.rdbuf(oldBuf);
                        ofs << "=== 结束 ===\n";
                        ofs.close();

                        // 标记第一次写入已完成
                        firstFlowTableWrite = false;
                    }
                }
            }
        }
        catch (const std::exception&)
        {
            // 静默失败，不影响仿真
        }

        std::cout << "UpdateState: 更新客户端" << std::endl;
        if (interactionOut.is_open())
        {
            interactionOut << "调度下一次UpdateState (10秒后)" << std::endl;
            interactionOut << "--- UpdateState 周期结束 ---\n" << std::endl;
            interactionOut.close();
        }
    }
    else
    {
        // 非主进程：通过MPI异步广播接收业务路径数据
        std::cout << "UpdateState: 非主进程 " << systemId
                  << " 通过MPI等待主进程广播业务路径..." << std::endl;
        noccMgr->ReceiveBroadcastBusinessPaths();
        std::cout << "UpdateState: 非主进程 " << systemId
                  << " 已启动MPI接收，继续执行" << std::endl;
    }
    Simulator::Schedule(Seconds(10.0),
                        &UpdateState,
                        noccMgr,
                        inputdata,
                        bm,
                        allNodes,
                        userMgr,
                        allNodes_vector);
}

void
UpdateStatistics(StatisticsCollector& collector, BusinessManagerHelper& bm)
{
    ApplicationContainer serverApps = bm.GetServerApps();
    ApplicationContainer clientApps = bm.GetClientApps();
    collector.SetServers(serverApps);
    collector.SetClients(clientApps);
    collector.CollectAndOutputStatistics();
    Simulator::Schedule(Seconds(10.0), &UpdateStatistics, collector, bm);
}

void
UpdateStatistics_NoneZero(StatisticsCollector& collector,
                          BusinessManagerHelper& bm,
                          std::vector<uint32_t>& droppacketcount)
{
    // ApplicationContainer serverApps = bm.GetServerApps();
    // ApplicationContainer clientApps = bm.GetClientApps();
    // collector.SetServers(serverApps);
    // collector.SetClients(clientApps);
    collector.CollectAndOutputStatistics_NoneZero();
    Simulator::Schedule(Seconds(10.0), &UpdateStatistics_NoneZero, collector, bm, droppacketcount);
}

void
printtime()
{
    std::cout << "Time " << Simulator::Now().GetSeconds() << std::endl;
    // 只在仿真时间小于12秒时继续调度，避免无限循环
    Simulator::Schedule(Seconds(1), &printtime);
}
