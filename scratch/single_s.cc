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

#include <iostream>
#include <filesystem>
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

    // 1. 参数设置
    ConstellationConfig XW;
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
    
    LoadConfigFromFile("scratch/config.json",
    XW, user, gateway, gatewayCoords,
    nocc_location, business, numBusinesses ,
    slot_duration, slot_time, simulate_end, algo_type,
    orbitNum, orbitSat);

    // 将星座参数添加到vector中
    std::vector<ConstellationConfig> constellations;
    constellations.push_back(XW);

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
    NodeContainer satellites_XW = satMgr.GenerateSat(XW.tle);
    satMgr.AssignSystemId(satellites_XW, XW.orbitNum, XW.orbitSat, 1);

    NodeContainer satellites_have_gsl;
    satellites_have_gsl.Add(satellites_XW);

    NodeContainer satellites;
    satellites.Add(satellites_XW);

    // 生成用户、信关站、NOCC节点
    UserManagerHelper userMgr;
    NoccManagerHelper noccMgr;
    noccMgr.SetUnifiedUpdateDelay(Seconds(unifiedUpdateDelay));
    userMgr.SetUserDistribution(user.totalUser, uniform);
    userMgr.SetUserPosList(user.userPositions);
    userMgr.SetGate(5, gatewayPosList);
    userMgr.SetGatewayBps(DataRate("4Gbps"), DataRate("4Gbps"));
    userMgr.SetUserLinkRate(DataRate("500Mbps"));
    NodeContainer users = userMgr.GenerateUser();
    NodeContainer gateways = userMgr.GenerateGateway();
    NodeContainer nocc = userMgr.GenerateNOCC(nocc_location.x, nocc_location.y, nocc_location.z);

    // 将所有节点添加到allNodes容器中
    NodeContainer allNodes;
    allNodes.Add(satellites_XW);
    allNodes.Add(users);
    allNodes.Add(gateways);
    allNodes.Add(nocc);

    //***********************  3. end  ***********************

    // 为三个星座分别建图并合并
    std::cout << "开始为三个星座分别建图..." << std::endl;

    // 为XW星座建图
    Graph graph_XW = GenerateConstellationGraph(satellites_XW, XW);
    std::cout << "XW星座图构建完成，包含 " << satellites_XW.GetN() << " 颗卫星" << std::endl;

    // 4. 创建仿真链路并分配IP
    NetDeviceContainer gsl = userMgr.GenerateGSLLink(satellites_have_gsl, users, gateways);
    NetDeviceContainer gnl = userMgr.GenerateGNLink(gateways, nocc);
    NetDeviceContainer isl_XW = satMgr.GenerateLink(satellites_XW, XW);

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
    isl.Add(isl_XW);
    // isl.Add(isl_DGM);
    // 星间链路增加portmaps返回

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

    // 5. 初始化NOCC控制器
    noccMgr.SetMembers(constellations, ip2mac, slot_duration, slot_time);
    noccMgr.SetMembers(XW.orbitNum, XW.orbitSat, XW.phaseFactor, ip2mac, slot_duration, slot_time);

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
    NetDeviceContainer switches =
        noccMgr.InitializeSwitch(gsl, isl, gnl, satellites, users, gateways, nocc);
    noccMgr.SetRoutingProtocol(satellites, users, gateways, nocc);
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
    

    
    // 从NodeContainer中提取用户位置信息
    bm.ExtractUserPositionsFromNodes(users);

    auto businessesExt = bm.GenerateBusinesses(numBusinesses,
                                               satellites.GetN(),
                                               users.GetN(),
                                               gateways.GetN(),
                                               1.0,
                                               0.0,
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

    // // 打印生成的业务列表和统计信息b
    // bm.PrintBusinessList(businessesExt);
    // bm.PrintBusinessStatistics(businessesExt);
    // 创建业务数据文件
    std::string outfile = dataDir + "/businesses_generated_" + std::to_string(orbitNum) + "_" + std::to_string(orbitSat) +"_" + algoForFile + "_" + std::to_string(numBusinesses) + ".txt";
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
                     << business.Type << " " << business.MajorType << " " << business.Subtype << " "
                     << business.QoSLevel << " " << business.RequiredBandwidth << " "
                     << business.Weight << " " << business.UplinkRatio << " "
                     << business.DownlinkRatio << " " << business.PairID << std::endl;
    }

    businessFile.close();
    std::cout << "业务数据已保存到 businesses_generated.txt" << std::endl;

    inputdata.Businesses = ConvertBusinessExtToSimple(businessesExt);
    inputdata.CurrentTime = static_cast<int>(Simulator::Now().GetSeconds());
    // std::cout<<t<<std::endl;

    // noccMgr.SendToPython(inputdata);  // 移除这里的调用
    noccMgr.ReceiveFromPython(9091, 0.0, simulate_end + 20.0);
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
    allNodes_vector.push_back(nocc);
    // 将inputdata传递给UpdateState函数
    Simulator::Schedule(Seconds(1.5),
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

    std::ofstream file("gsl_count.txt");

    for (uint32_t i = 0; i < 500; i++)
    {
        // std::cout << "user " << i << std::endl;
        Ptr<GSLNetDevice> dev1 = DynamicCast<GSLNetDevice>(gsl.Get(orbitNum * orbitSat * 6 + i));
        file << "user " << i << " " << "tx: " << dev1->txcount << " " << "rx: " << dev1->rxcount
             << std::endl;
    }
    for (uint32_t i = 0; i < 5; i++)
    {
        // std::cout << "Gateway: " << std::endl;
        Ptr<GSLNetDevice> dev1 = DynamicCast<GSLNetDevice>(gsl.Get(orbitNum * orbitSat * 6 + 500 + i));
        file << "Gateway " << i << " " << "tx: " << dev1->txcount << " " << "rx: " << dev1->rxcount
             << std::endl;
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
    for (uint32_t i = 0; i < isl_XW.GetN(); i++)
    {
        Ptr<PointToPointNetDevice> dev = DynamicCast<PointToPointNetDevice>(isl_XW.Get(i));
        file << "isl_XW " << i << " dropcount: " << dev->m_dropcount << std::endl;
    }
    file.close();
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
    Graph graph_all = GenerateGraph(allNodes_vector[0],
                                    allNodes_vector[1],
                                    allNodes_vector[2],
                                    allNodes_vector[3],
                                    orbitNum,
                                    orbitSat,
                                    0);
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
    // 只在仿真时间小于12秒时继续调度，避免无限循环
    Simulator::Schedule(Seconds(1), &printtime);
}
