#include "ns3/algorithm-data-structs.h"
#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/dynamic-module.h"
#include "ns3/evaluation-module.h"
#include "ns3/internet-module.h"
#include "ns3/manager-module.h"
#include "ns3/mpi-interface.h"
#include "ns3/network-module.h"
#include "ns3/nrm-module.h"
#include "ns3/satellite-network-module.h"
#include "ns3/simulator-parameter-module.h"
#include "ns3/parameter-config.h"
#include "ns3/mobility-module.h"

#include <iostream>
#include <algorithm>
#include <filesystem>
#include <iomanip>
#include <map>
#include <sstream>
#include <set>
#include <unordered_set>
#include <mpi.h>
using namespace ns3;
std::unordered_map<int, int> GatewayToSatelliteMap;
std::unordered_map<int, int> UserToSatelliteMap;
AlgorithmInputData inputdata;
std::string algo_type;
std::string algo_type_internal; // FlowTrace 归一化为 LBBD 的内部算法标识
uint32_t numBusinesses = 0;
int orbitNum = 0;
int orbitSat = 0;
int phaseFactor = 0;
int interOrbitLinkCount = 3;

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
// 下面这组参数只控制“评估如何统计”，不影响业务转发本身。
static double g_printTimeIntervalSeconds = 30.0;
// ISL 负载均衡评估：按固定时间窗统计每条星间链路的发送字节数。
static double g_islLoadBalanceSamplingIntervalSeconds = 1.0;
static double g_islLoadBalanceThreshold = 0.8;
// 网络性能恢复比率评估：当前 single_DGM300 里先保留参数入口，
// 后续接入“故障前/故障后”两次容量结果时直接复用。
static double g_faultProbability = 0.0;
static double g_recoveryDelaySeconds = 60.0;
static double g_recoveryWindowSeconds = 10.0;
static double g_recoveryBoundaryThreshold = -1.0;
// 结构韧性评估：对应文档中的 alpha / beta / gamma 组合参数。
static double g_structAlpha = 1.0;
static double g_structBeta = 1.0;
static double g_structGamma = 0.0;
static uint32_t g_structTopK = 10;
// 单域网络效费比中每星馈电波束数，当前配置文件未单独给出，先保留为可调参数。
static uint32_t g_singleFeederBeamCount = 1;
uint32_t BusinessCount = 0;
std::vector<uint32_t> p2p_drop_count;
static bool firstFlowTableWrite = true; // 用于标记是否是第一次写入流表文件
static bool firstSatPosWrite = true; // 用于标记是否第一次写入卫星位置

void
DumpSatelliteConnectionsToFile(const Graph& graph,
                               const NodeContainer& satellites,
                               const std::string& outputPath)
{
    std::filesystem::create_directories(std::filesystem::path(outputPath).parent_path());
    std::ofstream out(outputPath, std::ios::trunc);
    if (!out.is_open())
    {
        std::cerr << "无法写入卫星连接关系文件: " << outputPath << std::endl;
        return;
    }

    std::unordered_set<uint32_t> satIds;
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        satIds.insert(satellites.Get(i)->GetId());
    }

    std::set<std::pair<uint32_t, uint32_t>> uniqueLinks;
    uint64_t linkCount = 0;

    out << "# DGM 卫星连接关系（去重后无向边）" << std::endl;
    out << "# 格式: satA satB distance_m" << std::endl;

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        uint32_t satId = satellites.Get(i)->GetId();
        const auto& neighbors = graph.getNeighbors(static_cast<int>(satId));
        for (const auto& neighbor : neighbors)
        {
            uint32_t neighborId = static_cast<uint32_t>(neighbor.first);
            if (satIds.find(neighborId) == satIds.end())
            {
                continue;
            }
            uint32_t a = std::min(satId, neighborId);
            uint32_t b = std::max(satId, neighborId);
            auto key = std::make_pair(a, b);
            if (a == b || uniqueLinks.find(key) != uniqueLinks.end())
            {
                continue;
            }
            uniqueLinks.insert(key);
            out << a << " " << b << " " << neighbor.second << std::endl;
            ++linkCount;
        }
    }

    out << "# total_links " << linkCount << std::endl;
    out.close();
    std::cout << "卫星连接关系已写入: " << outputPath << "，链路数: " << linkCount << std::endl;
}

void
DumpFullGraphToFile(const Graph& graph, const std::string& outputPath)
{
    std::filesystem::create_directories(std::filesystem::path(outputPath).parent_path());
    std::ofstream out(outputPath, std::ios::trunc);
    if (!out.is_open())
    {
        std::cerr << "无法写入完整图文件: " << outputPath << std::endl;
        return;
    }

    out << "# 完整图邻接表（不去重）" << std::endl;
    out << "# 格式: Node <src>: <dst>(<weight>) ..." << std::endl;
    for (int i = 0; i < graph.size(); ++i)
    {
        out << "Node " << i << ":";
        const auto& neighbors = graph.getNeighbors(i);
        for (const auto& neighbor : neighbors)
        {
            out << " " << neighbor.first << "(" << neighbor.second << ")";
        }
        out << std::endl;
    }
    out.close();
    std::cout << "完整图已写入: " << outputPath << std::endl;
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
    GlobalValue::Bind("ChecksumEnabled", BooleanValue(true));
    // LogComponentEnable("UserManager", LOG_LEVEL_INFO);
    LogComponentEnable("NoccManagerHelper", LOG_LEVEL_INFO);
    double unifiedUpdateDelay = 0.5;
    std::string businessFile = "scratch/routing_output.txt";
    CommandLine cmd;
    cmd.AddValue("businessFile",
                 "业务文件路径，格式: businessId;ignored;dataAmount;startTime;rate;route;...",
                 businessFile);
    cmd.Parse(argc, argv);

    // 1. 参数设置
    ConstellationConfig DGM;
    UserConfig user;
    GatewayConfig gateway;
    std::vector<Coordinate3D> gatewayCoords;
    Vector nocc_location;
    BusinessConfig business;

    //PolicyConfig policy;
    uint32_t slot_duration = 0;
    uint32_t     slot_time = 0;
    double simulate_end = 0;

    // LoadConfigFromFile("Statistics_874/data/config.json",
    //                    XW, user, gateway, gatewayCoords,
    //                    nocc_location, business, numBusinesses ,policy,
    //                    slot_duration, slot_time, simulate_end, algo_type,
    //                    orbitNum, orbitSat);
    
    LoadConfigFromFile("scratch/config_DGM300.json",
    DGM, user, gateway, gatewayCoords,
    nocc_location, business, numBusinesses ,
    slot_duration, slot_time, simulate_end, algo_type,
    orbitNum, orbitSat);
    phaseFactor = DGM.phaseFactor;
    interOrbitLinkCount = static_cast<int>(DGM.interOrbitLinkCount);
    // 将星座参数添加到vector中
    std::vector<ConstellationConfig> constellations;
    constellations.push_back(DGM);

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
    NodeContainer satellites_DGM = satMgr.GenerateSat(DGM.tle);
    satMgr.AssignSystemId(satellites_DGM, DGM.orbitNum, DGM.orbitSat, 1);

    NodeContainer satellites_have_gsl;
    satellites_have_gsl.Add(satellites_DGM);

    NodeContainer satellites;
    satellites.Add(satellites_DGM);

    //信关站、NOCC节点
    UserManagerHelper userMgr;
    NoccManagerHelper noccMgr;
    noccMgr.SetUnifiedUpdateDelay(Seconds(unifiedUpdateDelay));
    userMgr.SetUserDistribution(user.totalUser, uniform);
    userMgr.SetUserPosList(user.userPositions);
    userMgr.SetGate(6, gatewayPosList);
    userMgr.SetGatewayBps(DataRate(gateway.uplink), DataRate(gateway.downlink));
    userMgr.SetUserLinkRate(DataRate("500Mbps"));
    NodeContainer users = userMgr.GenerateUser();
    NodeContainer gateways = userMgr.GenerateGateway();
    NodeContainer nocc = userMgr.GenerateNOCC(nocc_location.x, nocc_location.y, nocc_location.z);

    // 将所有节点添加到allNodes容器中
    NodeContainer allNodes;
    allNodes.Add(satellites_DGM);
    allNodes.Add(users);
    allNodes.Add(gateways);
    allNodes.Add(nocc);

    //***********************  3. end  ***********************

    // DGM星座初始化完成（实际调度时会在UpdateState中按GenerateGraphDGM建图）
    std::cout << "DGM星座初始化完成，包含 " << satellites_DGM.GetN() << " 颗卫星" << std::endl;


    // 4. 创建仿真链路并分配IP
    NetDeviceContainer gsl = userMgr.GenerateGSLLink(satellites_have_gsl, users, gateways);
    NetDeviceContainer gnl = userMgr.GenerateGNLink(gateways, nocc);
    NetDeviceContainer isl_DGM = satMgr.GenerateLink(satellites_DGM, DGM);

    std::vector<std::map<Direction, uint32_t>> portMaps = satMgr.GetPortMaps();
    std::vector<std::unordered_map<uint32_t, uint32_t>> neighborPortMaps =
        satMgr.GetNeighborPortMaps();
    std::ofstream file1("portMaps.txt");
    size_t portDumpCount = portMaps.size();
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
    NetDeviceContainer isl;
    isl.Add(isl_DGM);
    // isl.Add(isl_DGM);
    // 星间链路增加portmaps返回

    NetDeviceContainer sgw_DGM = satMgr.GenerateSGW(satellites_DGM, DGM.crossGateway);
    NetDeviceContainer sgw;
    sgw.Add(sgw_DGM);

    Ipv4AddressHelper address;
    address.SetBase("10.1.0.0", "255.255.0.0");
    Ipv4InterfaceContainer gslIf = userMgr.AssignGSLIp(gsl, address);
    address.SetBase("100.1.0.0", "255.255.0.0");
    Ipv4InterfaceContainer gnlIf = userMgr.AssignGNLIp(gnl, address);
    address.SetBase("192.2.0.0", "255.255.0.0");
    Ipv4InterfaceContainer islIf_DGM = satMgr.AssignISLIP(isl_DGM, address);
    address.SetBase("200.1.0.0", "255.255.0.0");
    Ipv4InterfaceContainer sgwIf = satMgr.AssignISLIP(sgw, address);

    std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac = userMgr.PopulateArpCaches(allNodes);

    // 5. 初始化NOCC控制器
    noccMgr.SetMembers(constellations, ip2mac, slot_duration, slot_time);
    noccMgr.SetMembers(DGM.orbitNum, DGM.orbitSat, DGM.phaseFactor, ip2mac, slot_duration, slot_time);

    // 创建交互信息输出文件（LBBD 在文件名中替换为 FlowTrace）
    std::string algoForFile = (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
    std::string dataDir = "Statistics_874/data-" + std::to_string(numBusinesses);
    std::string interactionFile = dataDir + "/simulation_algorithm_interaction_" + 
                                  std::to_string(orbitNum) + "_" + std::to_string(orbitSat) + 
                                  "_" + algoForFile + "_" + std::to_string(numBusinesses) + ".txt";
    
    // 设置NOCC管理器的输出文件
    noccMgr.SetInteractionOutputFile(interactionFile);
    
    // 写入文件头信息
    std::ofstream interactionOut(interactionFile);
    if (interactionOut.is_open()) {
        interactionOut << "=== 仿真与算法交互信息记录 ===" << std::endl;
        interactionOut << "仿真参数: 轨道数=" << orbitNum << ", 每轨卫星数=" << orbitSat << std::endl;
        interactionOut << "算法类型: " << algo_type << std::endl;
        interactionOut << "业务数量: " << numBusinesses << std::endl;
        interactionOut << "仿真总时长: " << simulate_end << "秒" << std::endl;
        interactionOut << "=================================" << std::endl;
        interactionOut.close();
        std::cout << "交互信息将保存到: " << interactionFile << std::endl;
    }

    // 设置轨道参数（为了兼容旧的 InitializeFlowtable 函数）
    // 使用第一个星座的参数作为默认值

    noccMgr.SetNumbers(satellites.GetN(), users.GetN());
    noccMgr.SetportMaps(&portMaps);
    noccMgr.SetNeighborPortMaps(&neighborPortMaps);
    noccMgr.m_droppacketcount.resize(10000);
    NetDeviceContainer switches =  noccMgr.InitializeSwitch(gsl, isl, gnl, satellites, users, gateways, nocc);
    noccMgr.SetRoutingProtocol(satellites, users, gateways, nocc);
    noccMgr.SetAllNodes(allNodes);

    /******* 创建业务 *******/
    BusinessManagerHelper bm;
    std::vector<BusinessExt> businessesExt;
    std::unordered_map<int, std::vector<int>> businessPaths;
    auto appContainers =
        bm.CreateApplicationsFromRoutingFile(businessFile,
                                             allNodes,
                                             satellites,
                                             users,
                                             gateways,
                                             &businessesExt,
                                             &businessPaths,
                                             9);
    ApplicationContainer serverApps = appContainers.first;
    ApplicationContainer clientApps = appContainers.second;
    if (businessesExt.empty())
    {
        std::cerr << "未从业务文件加载到有效业务: " << businessFile << std::endl;
        return 1;
    }
    noccMgr.SetAllBusinesses(businessesExt);
    numBusinesses = businessesExt.size();
    BusinessCount = businessesExt.size();
    inputdata.Businesses = ConvertBusinessExtToSimple(businessesExt);
    inputdata.CurrentTime = static_cast<int>(Simulator::Now().GetSeconds());

    std::map<uint32_t, uint32_t> dropbusiness_map;
    for (const auto& business : businessesExt)
    {
        dropbusiness_map.insert({static_cast<uint32_t>(business.BusinessID), 0});
    }
    noccMgr.m_dropbusiness_map = &dropbusiness_map;
    noccMgr.UpdateFlowTableFromExplicitRoutes(businessPaths);
    for (uint32_t i = 0; i < clientApps.GetN(); i++)
    {
        DynamicCast<MyUdpClient>(clientApps.Get(i))->m_dropbusiness_map = &dropbusiness_map;
    }

    /***********************/

    std::vector<NodeContainer> allNodes_vector;
    allNodes_vector.push_back(satellites);
    allNodes_vector.push_back(users);
    allNodes_vector.push_back(gateways);
    allNodes_vector.push_back(nocc);

    Graph graph_init = GenerateGraphDGM(allNodes_vector[0],
                                        allNodes_vector[1],
                                        allNodes_vector[2],
                                        allNodes_vector[3],
                                        orbitNum,
                                        orbitSat,
                                        phaseFactor,
                                        interOrbitLinkCount);
    DumpFullGraphToFile(graph_init, "Statistics_874/output/dgm_full_graph_init.txt");

    // 在仿真开始前把 ISL 采样挂到 p2p 设备上。
    // 后面负载均衡能力评估直接使用这里累计的每窗口发送字节。
    auto islTrace = NetworkCapacityHelper::TrackIsl(
        isl_DGM,
        graph_init,
        satellites,
        orbitNum,
        orbitSat,
        DGM.ISL_Inner_Orbit,
        DGM.ISL_Inter_Orbit,
        g_islLoadBalanceSamplingIntervalSeconds,
        std::max(1.0, simulate_end));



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
    // // 启动0号卫星位置定时输出（每5秒）
    // Simulator::Schedule(Seconds(1.0), &PrintSat0Position, satellites);




    printtime();

    // 在10秒时打印开始发包
    Simulator::Schedule(Seconds(11.0), []() {
        std::cout << "开始发包" << std::endl;
    });

    Simulator::Stop(Seconds(simulate_end + 20.0));
    
    // 在结束前打印结束发包
    Simulator::Schedule(Seconds(simulate_end), []() {
        std::cout << "结束发包" << std::endl;
    });
    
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
    std::cout << "totalSent: " << totalSent << std::endl;
    std::cout << "totalReceived: " << totalReceived << std::endl;
    std::cout << "totalDrop: " << totalDrop << std::endl;

    // 1.1.1 网络容量维度：
    // 从 client/server 中提取每条流的发送/接收统计，再计算单域有效服务容量。
    auto flowSamples = NetworkCapacityHelper::CollectFlows(clientApps, serverApps, businessesExt);
    auto effectiveCapacityResult = NetworkCapacityEvaluator::EvaluateSingleDomain(
        flowSamples, std::max(1.0, simulate_end), 0.01);
    std::sort(effectiveCapacityResult.flowResults.begin(),
              effectiveCapacityResult.flowResults.end(),
              [](const EffectiveServiceFlowResult& lhs, const EffectiveServiceFlowResult& rhs) {
                  return lhs.flowId < rhs.flowId;
              });

    // 同样属于 1.1.1：基于仿真前挂好的 ISL 时间窗采样，计算星间链路负载均衡能力。
    const auto loadBalanceResult = NetworkCapacityHelper::Load(*islTrace, g_islLoadBalanceThreshold);

    // 1.1.4 网络复杂度维度：
    // 单域网络效费比 = 单域有效服务容量 / 单域网络总容量。
    const auto singleComplexityResult = NetworkComplexityHelper::Single(
        effectiveCapacityResult, DGM, gateway, g_singleFeederBeamCount);

    // 1.1.3.1 网络性能恢复比率：
    // 当前 single_DGM300 还没有单独的“故障后恢复容量”来源，
    // 所以这里先用当前单域有效服务容量做占位测试，结果会是 recoveryRatio=1。
    const auto elasticityResult = NetworkElasticityHelper::Recover(
        effectiveCapacityResult.effectiveServiceCapacityBps,
        effectiveCapacityResult.effectiveServiceCapacityBps,
        g_faultProbability,
        g_recoveryDelaySeconds,
        g_recoveryWindowSeconds,
        g_recoveryBoundaryThreshold);

    // 1.1.3 网络弹性维度中的结构韧性：
    // 直接对当前时刻的单域拓扑图 graph_init 做静态结构评估。
    const auto resilienceResult = NetworkElasticityHelper::Struct(
        graph_init, satellites, g_structAlpha, g_structBeta, g_structGamma);

    // 控制台输出四类评估结果，便于直接查看本次仿真的统计值。
    NetworkCapacityHelper::PrintCap(effectiveCapacityResult);
    NetworkCapacityHelper::PrintLoad(loadBalanceResult);
    NetworkComplexityHelper::PrintSingle(singleComplexityResult);
    NetworkElasticityHelper::PrintRecover(elasticityResult);
    NetworkElasticityHelper::PrintStruct(resilienceResult, g_structTopK);

    // 容量维度、复杂度维度和弹性维度分别写入各自的报告文件，便于后处理脚本读取。
    const std::string reportPath = NetworkCapacityHelper::SinglePath(algoForFile, numBusinesses);
    if (!NetworkCapacityHelper::WriteSingle(
            algoForFile, numBusinesses, effectiveCapacityResult, loadBalanceResult))
    {
        std::cerr << "无法写入单域网络容量统计文件: " << reportPath << std::endl;
    }

    const std::string complexityPath =
        NetworkComplexityHelper::SinglePath(algoForFile, numBusinesses);
    if (!NetworkComplexityHelper::WriteSingle(
            algoForFile, numBusinesses, singleComplexityResult))
    {
        std::cerr << "无法写入单域网络复杂度统计文件: " << complexityPath << std::endl;
    }

    const std::string elasticityPath =
        NetworkElasticityHelper::SinglePath(algoForFile, numBusinesses);
    if (!NetworkElasticityHelper::WriteSingle(algoForFile,
                                              numBusinesses,
                                              elasticityResult,
                                              resilienceResult,
                                              g_structTopK))
    {
        std::cerr << "无法写入单域网络弹性统计文件: " << elasticityPath << std::endl;
    }

    std::ofstream file("gsl_count.txt");
    // Simulator::Destroy();
    //记录结束时间
    auto end_time = std::chrono::high_resolution_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::seconds>(end_time - start_time);
    std::cout << "仿真时间: " << duration.count() << "秒" << std::endl;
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
    if (noccMgr)
    {
        noccMgr->ScheduleUnifiedUpdateAt(Simulator::Now() + noccMgr->GetUnifiedUpdateDelay());
    }

    // 主进程：发送数据到Python服务器并等待响应
    std::cout << "UpdateState: 当前仿真时间: " << Simulator::Now().GetSeconds() << " 秒"
              << std::endl;
    std::cout << "UpdateState: 发送数据到Python服务器" << std::endl;
    
    // 记录交互信息到文件（LBBD 在文件名中替换为 FlowTrace）
    std::string algoForFile = (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
    std::string dataDir = "Statistics_874/data-" + std::to_string(numBusinesses);
    std::string interactionFile = dataDir + "/simulation_algorithm_interaction_" + 
                                  std::to_string(orbitNum) + "_" + std::to_string(orbitSat) + 
                                  "_" + algoForFile + "_" + std::to_string(numBusinesses) + ".txt";
    std::ofstream interactionOut(interactionFile, std::ios::app);
    if (interactionOut.is_open()) {
        interactionOut << "\n--- UpdateState 周期开始 ---" << std::endl;
        interactionOut << "时间: " << Simulator::Now().GetSeconds() << "秒" << std::endl;
        interactionOut << "准备发送数据到算法服务器" << std::endl;
    }
    // 建立整个网络的图
    Graph graph_all = GenerateGraphDGM(allNodes_vector[0],
                                    allNodes_vector[1],
                                    allNodes_vector[2],
                                    allNodes_vector[3],
                                    orbitNum,
                                    orbitSat,
                                    phaseFactor,
                                    interOrbitLinkCount);
    inputdata.Graph = ConvertGraphToMap(graph_all);

    // 使用LBBD算法
    std::cout << "UpdateState: 使用算法"<<algo_type<<",发送数据到Python服务器" << std::endl;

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
    if (interactionOut.is_open()) {
        interactionOut << "算法类型: " << algo_type << std::endl;
        interactionOut << "当前时间: " << currentTime << "秒" << std::endl;
        interactionOut << "业务数量: " << businessesExt.size() << std::endl;
        interactionOut << "图节点数量: " << inputdata.Graph.size() << std::endl;
        
        // 记录详细的业务信息
        interactionOut << "当前周期业务详细信息:" << std::endl;
        for (const auto& business : businessesExt) {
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
        interactionOut << "当前周期图结构信息: 节点数量=" << inputdata.Graph.size() << std::endl;
        
        interactionOut << "发送数据到Python服务器..." << std::endl;
    }

    // 转换为LBBD格式
    AlgorithmInputDataLBBD lbbdInputData =
        ConvertToLBBDInputData(inputdata.Graph, businessesExt, currentTime, algo_type_internal, orbitNum, orbitSat);

    noccMgr->SendToPythonLBBD(lbbdInputData);

    // if (algo_type == "LBBD")
    // {
    //     // 使用LBBD算法
    //     std::cout << "UpdateState: 使用算法，发送数据到Python服务器" << std::endl;

    //     // 获取当前时间（秒）
    //     int currentTime = static_cast<int>(Simulator::Now().GetSeconds());

    //     // 获取所有业务信息
    //     const auto& allBusinessesExt = noccMgr->GetAllBusinessesExt();
    //     std::vector<BusinessExt> businessesExt;
    //     for (const auto& [id, business] : allBusinessesExt)
    //     {
    //         businessesExt.push_back(business);
    //     }

    //     // 转换为LBBD格式
    //     AlgorithmInputDataLBBD lbbdInputData =
    //         ConvertToLBBDInputData(inputdata.Graph, businessesExt, currentTime, algo_type);

    //     noccMgr->SendToPythonLBBD(lbbdInputData);
    // }
    // else
    // {
    //     // 使用WL算法（默认）
    //     std::cout << "UpdateState: 使用WL算法，发送数据到Python服务器" << std::endl;
    //     noccMgr->SendToPython(inputdata);
    // }

    // 阻塞等待Python服务器返回数据
    std::cout << "UpdateState: 开始等待Python服务器响应..." << std::endl;
    if (interactionOut.is_open()) {
        interactionOut << "等待算法响应..." << std::endl;
    }
    noccMgr->WaitForDataReceived();
    std::cout << "UpdateState: Python服务器响应完成，继续执行" << std::endl;
    if (interactionOut.is_open()) {
        interactionOut << "算法响应完成，开始更新流表" << std::endl;
    }

    // 将0号卫星的流表输出到文件（每个周期一次）
    try
    {
        // 确保输出目录存在
        std::filesystem::create_directories("Statistics_874/output");
        std::string algoForFile2 = (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
        std::string flowtablePath = "Statistics_874/output/sat0_flowtable_" + algoForFile2 + "_" + std::to_string(numBusinesses) + ".txt";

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
                std::ios_base::openmode mode = firstFlowTableWrite ? std::ios::trunc : std::ios::app;
                std::ofstream ofs(flowtablePath, mode);
                if (ofs.is_open())
                {
                    ofs << "=== 时间 " << Simulator::Now().GetSeconds() << "s 的0号卫星流表 ===\n";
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
    if (interactionOut.is_open()) {
        interactionOut << "调度下一次UpdateState (10秒后)" << std::endl;
        interactionOut << "--- UpdateState 周期结束 ---\n" << std::endl;
        interactionOut.close();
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
    Simulator::Schedule(Seconds(g_printTimeIntervalSeconds), &printtime);
}
