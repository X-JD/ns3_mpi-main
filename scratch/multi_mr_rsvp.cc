#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/dynamic-module.h"
#include "ns3/interface.h"
#include "ns3/internet-module.h"
#include "ns3/manager-module.h"
#include "ns3/mpi-interface.h"
#include "ns3/network-module.h"
#include "ns3/nrm-module.h"
#include "ns3/satellite-network-module.h"
#include "ns3/simulator-parameter-module.h"
#include "ns3/parameter-config.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <mpi.h>
#include <sstream>
#include <string>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>
using namespace ns3;

uint32_t BusinessCount = 0;
UserManagerHelper userMgr;
NoccManagerHelper noccMgr;
std::vector<std::pair<uint32_t, uint32_t>> sgw_connections;
MultiDomainInterface g_multiDomainInterface;
std::string algo_type;
int orbitNum = 0;
int orbitSat = 0;
int phaseFactor = 0;
int interOrbitLinkCount = 3;

// 对齐 scratch/single_DGM300_ospf_business_mr_rsvp.cc 的新周期任务业务模型。
// 常态化任务：每颗卫星每周期产生1条业务流；包大小、包数、周期均可由命令行覆盖。
static uint32_t g_normalTaskSliceSizeBytes = 64000;
static uint32_t g_normalTaskPacketCount = 20;
static double g_normalTaskPeriodSeconds = 100.0;
// 高优先级任务：每周期只选择1颗卫星产生1条业务流；按高优先级带宽计算发送窗口。
static uint32_t g_highPriorityTaskSliceSizeBytes = 64000;
static uint32_t g_highPriorityTaskPacketCount = 20;
static double g_highPriorityTaskPeriodSeconds = 3600.0;
static double g_highPriorityTaskDeadlineSeconds = 10.0;

// NOCC/Python 闭环路径更新参数。
// Python 作为服务端监听 9090；NS-3/C++ 作为结果接收端默认监听 9091。
static bool g_enablePythonRouteUpdate = true;
static uint16_t g_pythonResultPort = 9091;
static double g_firstRouteUpdateSeconds = 5.0;


namespace
{

template <typename...>
using VoidT = void;

template <typename T, typename = void>
struct CanAssignAlgoTypeUpper : std::false_type
{
};
template <typename T>
struct CanAssignAlgoTypeUpper<
    T,
    VoidT<decltype(std::declval<T&>().Algo_Type = std::declval<std::string>())>>
    : std::true_type
{
};

template <typename T, typename = void>
struct CanAssignAlgoTypeLower : std::false_type
{
};
template <typename T>
struct CanAssignAlgoTypeLower<
    T,
    VoidT<decltype(std::declval<T&>().algo_type = std::declval<std::string>())>>
    : std::true_type
{
};

template <typename T, typename = void>
struct CanAssignOrbitNumLower : std::false_type
{
};
template <typename T>
struct CanAssignOrbitNumLower<
    T,
    VoidT<decltype(std::declval<T&>().orbitNum = std::declval<int>())>>
    : std::true_type
{
};

template <typename T, typename = void>
struct CanAssignOrbitNumUpper : std::false_type
{
};
template <typename T>
struct CanAssignOrbitNumUpper<
    T,
    VoidT<decltype(std::declval<T&>().OrbitNum = std::declval<int>())>>
    : std::true_type
{
};

template <typename T, typename = void>
struct CanAssignOrbitSatLower : std::false_type
{
};
template <typename T>
struct CanAssignOrbitSatLower<
    T,
    VoidT<decltype(std::declval<T&>().orbitSat = std::declval<int>())>>
    : std::true_type
{
};

template <typename T, typename = void>
struct CanAssignOrbitSatUpper : std::false_type
{
};
template <typename T>
struct CanAssignOrbitSatUpper<
    T,
    VoidT<decltype(std::declval<T&>().OrbitSat = std::declval<int>())>>
    : std::true_type
{
};

template <typename T, typename = void>
struct CanAssignPhaseFactorLower : std::false_type
{
};
template <typename T>
struct CanAssignPhaseFactorLower<
    T,
    VoidT<decltype(std::declval<T&>().phaseFactor = std::declval<int>())>>
    : std::true_type
{
};

template <typename T, typename = void>
struct CanAssignPhaseFactorUpper : std::false_type
{
};
template <typename T>
struct CanAssignPhaseFactorUpper<
    T,
    VoidT<decltype(std::declval<T&>().PhaseFactor = std::declval<int>())>>
    : std::true_type
{
};

template <typename T, typename std::enable_if<CanAssignAlgoTypeUpper<T>::value, int>::type = 0>
void AssignAlgoTypeUpper(T& inputdata, const std::string& value)
{
    inputdata.Algo_Type = value;
}
template <typename T, typename std::enable_if<!CanAssignAlgoTypeUpper<T>::value, int>::type = 0>
void AssignAlgoTypeUpper(T&, const std::string&)
{
}

template <typename T, typename std::enable_if<CanAssignAlgoTypeLower<T>::value, int>::type = 0>
void AssignAlgoTypeLower(T& inputdata, const std::string& value)
{
    inputdata.algo_type = value;
}
template <typename T, typename std::enable_if<!CanAssignAlgoTypeLower<T>::value, int>::type = 0>
void AssignAlgoTypeLower(T&, const std::string&)
{
}

template <typename T, typename std::enable_if<CanAssignOrbitNumLower<T>::value, int>::type = 0>
void AssignOrbitNumLower(T& inputdata, int value)
{
    inputdata.orbitNum = value;
}
template <typename T, typename std::enable_if<!CanAssignOrbitNumLower<T>::value, int>::type = 0>
void AssignOrbitNumLower(T&, int)
{
}

template <typename T, typename std::enable_if<CanAssignOrbitNumUpper<T>::value, int>::type = 0>
void AssignOrbitNumUpper(T& inputdata, int value)
{
    inputdata.OrbitNum = value;
}
template <typename T, typename std::enable_if<!CanAssignOrbitNumUpper<T>::value, int>::type = 0>
void AssignOrbitNumUpper(T&, int)
{
}

template <typename T, typename std::enable_if<CanAssignOrbitSatLower<T>::value, int>::type = 0>
void AssignOrbitSatLower(T& inputdata, int value)
{
    inputdata.orbitSat = value;
}
template <typename T, typename std::enable_if<!CanAssignOrbitSatLower<T>::value, int>::type = 0>
void AssignOrbitSatLower(T&, int)
{
}

template <typename T, typename std::enable_if<CanAssignOrbitSatUpper<T>::value, int>::type = 0>
void AssignOrbitSatUpper(T& inputdata, int value)
{
    inputdata.OrbitSat = value;
}
template <typename T, typename std::enable_if<!CanAssignOrbitSatUpper<T>::value, int>::type = 0>
void AssignOrbitSatUpper(T&, int)
{
}

template <typename T, typename std::enable_if<CanAssignPhaseFactorLower<T>::value, int>::type = 0>
void AssignPhaseFactorLower(T& inputdata, int value)
{
    inputdata.phaseFactor = value;
}
template <typename T, typename std::enable_if<!CanAssignPhaseFactorLower<T>::value, int>::type = 0>
void AssignPhaseFactorLower(T&, int)
{
}

template <typename T, typename std::enable_if<CanAssignPhaseFactorUpper<T>::value, int>::type = 0>
void AssignPhaseFactorUpper(T& inputdata, int value)
{
    inputdata.PhaseFactor = value;
}
template <typename T, typename std::enable_if<!CanAssignPhaseFactorUpper<T>::value, int>::type = 0>
void AssignPhaseFactorUpper(T&, int)
{
}

void
PopulateAlgorithmInputMetadata(AlgorithmInputData& inputdata)
{
    const std::string effectiveAlgoType = algo_type.empty() ? std::string("Dijkstra") : algo_type;

    // 兼容不同版本 AlgorithmInputData 的字段命名：
    // 有些版本使用 Algo_Type / OrbitNum / OrbitSat，有些版本使用小写字段。
    AssignAlgoTypeUpper(inputdata, effectiveAlgoType);
    AssignAlgoTypeLower(inputdata, effectiveAlgoType);
    AssignOrbitNumLower(inputdata, orbitNum);
    AssignOrbitNumUpper(inputdata, orbitNum);
    AssignOrbitSatLower(inputdata, orbitSat);
    AssignOrbitSatUpper(inputdata, orbitSat);
    AssignPhaseFactorLower(inputdata, phaseFactor);
    AssignPhaseFactorUpper(inputdata, phaseFactor);
}

} // namespace

struct PeriodicTaskBusinessInstallResult
{
    ApplicationContainer clientApps;
    ApplicationContainer serverApps;
};

Ptr<Node> FindNodeByIdLocal(const NodeContainer& nodes, uint32_t nodeId);
bool GetNodePrimaryIpv4Local(Ptr<Node> node, Ipv4Address& address);
PeriodicTaskBusinessInstallResult InstallPeriodicTaskUdpApplications(
    const std::vector<BusinessExt>& businessesExt,
    const std::vector<std::pair<double, double>>& businessWindows,
    NodeContainer& allNodes,
    uint16_t basePort,
    double normalReceiverDrainSeconds,
    double highPriorityReceiverDrainSeconds,
    double highPriorityBandwidthKbps);
void UpdateStatistics_NoneZero(StatisticsCollector& collector,
                          BusinessManagerHelper& bm,
                          std::vector<uint32_t>& droppacketcount);
void printtime();
void UpdateState(AlgorithmInputData inputdata,
                 BusinessManagerHelper& bm,
                 NodeContainer& allNodes,
                 std::vector<NodeContainer>& allNodes_vector,
                 std::vector<ConstellationConfig>& constellations);

int
main(int argc, char* argv[])
{
    auto start_time = std::chrono::high_resolution_clock::now();
    // 实时仿真模式和日志
    // GlobalValue::Bind("SimulatorImplementationType", StringValue("ns3::RealtimeSimulatorImpl"));
    GlobalValue::Bind("ChecksumEnabled", BooleanValue(true));
    // LogComponentEnable("UserManager", LOG_LEVEL_INFO);
    // LogComponentEnable("NoccManagerHelper", LOG_LEVEL_INFO);
    // LogComponentEnable("SatelliteManager", LOG_LEVEL_INFO);
    // LogComponentEnable("BusinessManagerHelper", LOG_LEVEL_INFO);
    // LogComponentEnable("MyUdpClient", LOG_LEVEL_INFO);
    // LogComponentEnable("MyUdpServer", LOG_LEVEL_INFO);

    double simulate_end = 80.0;
    uint32_t slot_duration = 0;
    uint32_t slot_time = 0;

    // 1. 参数设置
    // TSN星座参数保持 multi_s.cc 原有配置。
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

    // DGM星座参数：直接在 .cc 程序中配置，不再从 scratch/config_DGM300.json 读取。
    // 这里按 DGM300 配置：20 个轨道，每轨 15 颗星，共 300 颗卫星。
    ConstellationConfig DGM;
    DGM.domainName = "DGM";
    DGM.tle = "DGM_300.txt";
    DGM.commParams.minElevation = 25.0;
    DGM.commParams.beamCount = 4;
    DGM.commParams.islRate = 5000000000;     // 5Gbps
    DGM.commParams.beamCapacity = 500000000; // 500Mbps
    DGM.orbitNum = 20;                       // 轨道数
    DGM.orbitSat = 15;                       // 每轨卫星数
    DGM.phaseFactor = 71;                    // 轨道相位参数
    DGM.interOrbitLinkCount = 3;             // 轨间邻接链路数量，保持 DGM300 默认口径
    DGM.ISL_Inner_Orbit = true;
    DGM.ISL_Inter_Orbit = true;

    DGM.crossGateway.positions = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    DGM.crossGateway.bandwidths = {1000000000,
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

    // 用户参数：对齐 multi_s.cc 的程序内配置方式。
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

    // 信关站参数：直接在程序中配置。
    GatewayConfig gateway;
    gateway.uplink = 100000000;   // 100Mbps
    gateway.downlink = 100000000; // 100Mbps
    gateway.minElevation = 10.0;
    gateway.maxElevation = 90.0;
    std::vector<Coordinate3D> gatewayCoords = {
        {109.5, 19.5, 100},   // 信关站1
        {76.0, 39.5, 1289.5}, // 信关站2
        {94.66, 40.41, 1543}, // 信关站3
        {119.42, 30.88, 113}, // 信关站4
        {130.32, 46.80, 83}   // 信关站5
    };

    // NOCC参数。
    Vector nocc_location(121, 31, 2.1);

    // 业务/仿真基础参数。当前文件后续会按周期任务模型重新生成 businessesExt，
    // business 和 numBusinesses 主要保留给兼容 BusinessManagerHelper / 旧接口。
    BusinessConfig business;
    business.type = 0;
    business.ratio = 0.2;
    business.qos.maxDelay = 100;
    business.qos.maxJitter = 20;
    business.qos.lossRate = 0.01;
    uint32_t numBusinesses = 100;

    slot_duration = 20000;
    slot_time = 2;
    simulate_end = 80.0;
    algo_type = "Dijkstra";
    orbitNum = DGM.orbitNum;
    orbitSat = DGM.orbitSat;
    phaseFactor = DGM.phaseFactor;
    interOrbitLinkCount = static_cast<int>(DGM.interOrbitLinkCount);

    double highPriorityRsvpBandwidthKbps = 10000.0;
    double normalUdpReceiverDrainSeconds = 5.0;
    double highPriorityReceiverDrainSeconds = 5.0;
    double simulateEndOverrideSeconds = -1.0;
    uint32_t totalBusinessCountOverride = 0;

    CommandLine cmd;
    cmd.AddValue("normalTaskSliceSizeBytes",
                 "常态化任务切片大小，单位Byte",
                 g_normalTaskSliceSizeBytes);
    cmd.AddValue("normalTaskPacketCount",
                 "常态化任务每条业务流发送的数据包数量",
                 g_normalTaskPacketCount);
    cmd.AddValue("normalTaskPeriodSeconds",
                 "常态化任务周期/发送窗口，单位秒；每颗卫星每周期产生1条业务流",
                 g_normalTaskPeriodSeconds);
    cmd.AddValue("highPriorityTaskSliceSizeBytes",
                 "高优先级任务切片大小，单位Byte",
                 g_highPriorityTaskSliceSizeBytes);
    cmd.AddValue("highPriorityTaskPacketCount",
                 "高优先级任务每条业务流发送的数据包数量",
                 g_highPriorityTaskPacketCount);
    cmd.AddValue("highPriorityTaskPeriodSeconds",
                 "高优先级任务产生周期，单位秒；每周期仅1颗卫星产生1条业务流",
                 g_highPriorityTaskPeriodSeconds);
    cmd.AddValue("highPriorityTaskDeadlineSeconds",
                 "高优先级任务合格期限，单位秒",
                 g_highPriorityTaskDeadlineSeconds);
    cmd.AddValue("highPriorityRsvpBandwidthKbps",
                 "高优先级任务发送/预留带宽，单位Kbps",
                 highPriorityRsvpBandwidthKbps);
    cmd.AddValue("highPriorityTaskBandwidthKbps",
                 "高优先级任务发送/预留带宽别名，等同于 highPriorityRsvpBandwidthKbps",
                 highPriorityRsvpBandwidthKbps);
    cmd.AddValue("normalUdpPacketSizeBytes",
                 "兼容旧参数名：等同于 normalTaskSliceSizeBytes，单位Byte",
                 g_normalTaskSliceSizeBytes);
    cmd.AddValue("highPriorityRsvpPacketSizeBytes",
                 "兼容旧参数名：等同于 highPriorityTaskSliceSizeBytes，单位Byte",
                 g_highPriorityTaskSliceSizeBytes);
    cmd.AddValue("normalUdpReceiverDrainSeconds",
                 "普通UDP接收端额外保留时间，单位秒",
                 normalUdpReceiverDrainSeconds);
    cmd.AddValue("highPriorityRsvpReceiverDrainSeconds",
                 "高优先级接收端额外保留时间，单位秒",
                 highPriorityReceiverDrainSeconds);
    cmd.AddValue("simulateEndSeconds",
                 "覆盖配置文件中的业务阶段持续时间 simulate_end，单位秒；小于0表示不覆盖",
                 simulateEndOverrideSeconds);
    cmd.AddValue("totalBusinessCount",
                 "兼容旧命令行参数；新周期任务模型按卫星数量和周期自动生成业务，非0时仅打印忽略提示",
                 totalBusinessCountOverride);
    cmd.AddValue("enablePythonRouteUpdate",
                 "是否启用 NOCC/Python 闭环路径更新；调试端口问题时可设为 false",
                 g_enablePythonRouteUpdate);
    cmd.AddValue("pythonResultPort",
                 "NS-3/C++ 监听 Python 回传 allocationResult 的本机 TCP 端口；receive-qbs.py 的 --reply-port 必须与此一致",
                 g_pythonResultPort);
    cmd.AddValue("firstRouteUpdateSeconds",
                 "第一次向 Python 发送 Graph/Businesses 的仿真时间；延后可避免结果监听线程尚未启动",
                 g_firstRouteUpdateSeconds);
    cmd.Parse(argc, argv);

    if (simulateEndOverrideSeconds > 0.0)
    {
        simulate_end = simulateEndOverrideSeconds;
    }
    if (g_normalTaskSliceSizeBytes == 0 || g_normalTaskPacketCount == 0 ||
        g_normalTaskPeriodSeconds <= 0.0)
    {
        NS_FATAL_ERROR("常态化任务参数非法：normalTaskSliceSizeBytes、normalTaskPacketCount 必须大于0，normalTaskPeriodSeconds 必须大于0");
    }
    if (g_highPriorityTaskSliceSizeBytes == 0 || g_highPriorityTaskPacketCount == 0 ||
        g_highPriorityTaskPeriodSeconds <= 0.0 || g_highPriorityTaskDeadlineSeconds <= 0.0 ||
        highPriorityRsvpBandwidthKbps <= 0.0)
    {
        NS_FATAL_ERROR("高优先级任务参数非法：切片大小、包数、周期、期限和带宽都必须大于0");
    }
    if (totalBusinessCountOverride != 0)
    {
        std::cout << "新周期任务模型按卫星数量和任务周期自动生成业务，忽略旧参数 totalBusinessCount="
                  << totalBusinessCountOverride << std::endl;
    }

    // 用户位置已在上方通过 users_for_DGM.txt 载入；这里保留一次兜底检查。
    if (user.userPositions.empty())
    {
        user.LoadUserLocations("users_for_DGM.txt");
    }

    // 删除XW星座，仅保留 TSN + DGM。
    std::vector<ConstellationConfig> constellations;
    constellations.push_back(TSN);
    constellations.push_back(DGM);

    // 转换为PosList格式
    PosList gatewayPosList;
    for (const auto& coord : gatewayCoords)
    {
        gatewayPosList.emplace_back(coord.lon, coord.lat, coord.height);
    }

    // 生成卫星节点
    SatelliteManagerHelper satMgr_TSN;
    NodeContainer satellites_TSN = satMgr_TSN.GenerateSat(TSN.tle);

    SatelliteManagerHelper satMgr_DGM;
    NodeContainer satellites_DGM = satMgr_DGM.GenerateSat(DGM.tle);
    satMgr_DGM.AssignSystemId(satellites_DGM, DGM.orbitNum, DGM.orbitSat, 1);

    NodeContainer satellites;
    satellites.Add(satellites_TSN);
    satellites.Add(satellites_DGM);

    std::vector<NodeContainer> interfaceSatellites = {satellites_TSN, satellites_DGM};
    if (!g_multiDomainInterface.ExportInitialization(constellations,
                                                     interfaceSatellites,
                                                     "config_interface/multi_domain_init.bin"))
    {
        std::cerr << "初始化接口文件导出失败" << std::endl;
    }
    if (!g_multiDomainInterface.ExportInitializationJson(constellations,
                                                         interfaceSatellites,
                                                         "config_interface/multi_domain_init.json"))
    {
        std::cerr << "初始化接口JSON文件导出失败" << std::endl;
    }
    g_multiDomainInterface.InitializeTimeStream("");

    // 生成用户、信关站、NOCC节点

    userMgr.SetUserDistribution(user.totalUser, uniform);
    userMgr.SetUserPosList(user.userPositions);
    userMgr.SetGate(static_cast<uint32_t>(gatewayPosList.size()), gatewayPosList);
    if (gateway.uplink <= 0 || gateway.downlink <= 0 || user.communication.uplink <= 0)
    {
        NS_FATAL_ERROR("GSL/User link rate must be positive before constructing DataRate: "
                       << "gateway.uplink=" << gateway.uplink
                       << ", gateway.downlink=" << gateway.downlink
                       << ", user.uplink=" << user.communication.uplink);
    }

    userMgr.SetGatewayBps(DataRate(gateway.uplink), DataRate(gateway.downlink));
    userMgr.SetUserLinkRate(DataRate(user.communication.uplink));
    NodeContainer users = userMgr.GenerateUser();
    NodeContainer gateways = userMgr.GenerateGateway();
    NodeContainer nocc = userMgr.GenerateNOCC(nocc_location.x, nocc_location.y, nocc_location.z);

    // 将所有节点添加到allNodes容器中
    NodeContainer allNodes;
    allNodes.Add(satellites_TSN);
    allNodes.Add(satellites_DGM);
    allNodes.Add(users);
    allNodes.Add(gateways);
    allNodes.Add(nocc);

    // 4. 创建仿真链路并分配IP
    NetDeviceContainer gsl = userMgr.GenerateGSLLink(satellites, users, gateways);
    NetDeviceContainer gnl = userMgr.GenerateGNLink(gateways, nocc);
    NetDeviceContainer isl_TSN = satMgr_TSN.GenerateLink(satellites_TSN, TSN);
    NetDeviceContainer isl_DGM = satMgr_DGM.GenerateLink(satellites_DGM, DGM);
    std::vector<std::map<Direction, uint32_t>> portMaps_TSN = satMgr_TSN.GetPortMaps();
    std::vector<std::map<Direction, uint32_t>> portMaps_DGM = satMgr_DGM.GetPortMaps();

    std::ofstream portMapsFile("portMaps.txt");

    // 合并 TSN + DGM 的 portMaps。XW 已删除。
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
    mergePortMaps(portMaps_DGM);

    portMapsFile << "Merged PortMaps (TSN + DGM):" << std::endl;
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

    NetDeviceContainer isl;
    isl.Add(isl_TSN);
    isl.Add(isl_DGM);

    // DGM SGW 直接使用上方程序内配置的 DGM.crossGateway，
    // 不再依赖 config_DGM300.json / sgw_id.txt / matching_result_scenario.txt。
    NetDeviceContainer sgw_DGM = satMgr_DGM.GenerateSGW(satellites_DGM, DGM.crossGateway);
    NetDeviceContainer sgw;
    sgw.Add(sgw_DGM);

    Ipv4AddressHelper address;
    address.SetBase("10.1.0.0", "255.255.0.0");
    Ipv4InterfaceContainer gslIf = userMgr.AssignGSLIp(gsl, address);
    address.SetBase("100.1.0.0", "255.255.0.0");
    Ipv4InterfaceContainer gnlIf = userMgr.AssignGNLIp(gnl, address);
    address.SetBase("192.1.0.0", "255.255.0.0");
    Ipv4InterfaceContainer islIf_TSN = satMgr_TSN.AssignISLIP(isl_TSN, address);
    address.SetBase("192.2.0.0", "255.255.0.0");
    Ipv4InterfaceContainer islIf_DGM = satMgr_DGM.AssignISLIP(isl_DGM, address);
    address.SetBase("200.1.0.0", "255.255.0.0");
    Ipv4InterfaceContainer sgwIf = satMgr_DGM.AssignISLIP(sgw, address);

    std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac = userMgr.PopulateArpCaches(allNodes);

    // 5. 初始化NOCC控制器
    if (slot_duration == 0 || slot_time == 0)
    {
        NS_FATAL_ERROR("slot_duration and slot_time must be non-zero before NoccManagerHelper::SetMembers");
    }

    noccMgr.SetMembers(constellations, ip2mac, slot_duration, slot_time);
    noccMgr.SetMembers(DGM.orbitNum, DGM.orbitSat, DGM.phaseFactor, ip2mac, slot_duration, slot_time);
    noccMgr.SetNumbers(satellites.GetN(), users.GetN());
    noccMgr.SetportMaps(&mergedPortMaps);

    // 合并邻居端口映射
    std::vector<std::unordered_map<uint32_t, uint32_t>> mergedNeighborPortMaps;
    mergedNeighborPortMaps.resize(satellites.GetN());
    auto mergeNeighborPortMaps = [&](const std::vector<std::unordered_map<uint32_t, uint32_t>>& src) {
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
    mergeNeighborPortMaps(satMgr_DGM.GetNeighborPortMaps());
    noccMgr.SetNeighborPortMaps(&mergedNeighborPortMaps);
    noccMgr.m_droppacketcount.resize(10000);
    NetDeviceContainer switches =
        noccMgr.InitializeSwitch(gsl, isl, gnl, satellites, users, gateways, nocc);
    noccMgr.SetRoutingProtocol(satellites, users, gateways, nocc);
    noccMgr.SetAllNodes(allNodes);

    // 6. 生成业务：对齐 single_DGM300_ospf_business_mr_rsvp.cc 的新周期任务业务模型。
    std::cout << "开始生成新周期任务业务" << std::endl;
    BusinessManagerHelper bm;
    std::vector<BusinessExt> businessesExt;
    std::vector<std::pair<double, double>> businessWindows;

    const double businessStartOffsetSeconds = 31.0;
    const uint16_t businessPort = 9;
    const uint32_t satelliteCount = satellites.GetN();
    const uint32_t gatewayCount = gateways.GetN();
    if (satelliteCount == 0 || gatewayCount == 0)
    {
        std::cerr << "无法创建业务: satelliteCount=" << satelliteCount
                  << " gatewayCount=" << gatewayCount << std::endl;
        return 1;
    }

    const double requestedBusinessDurationSeconds = std::max(1.0, simulate_end);
    const uint32_t normalCycleCount = std::max<uint32_t>(
        1u,
        static_cast<uint32_t>(std::ceil(requestedBusinessDurationSeconds /
                                        g_normalTaskPeriodSeconds)));
    const double effectiveBusinessDurationSeconds =
        static_cast<double>(normalCycleCount) * g_normalTaskPeriodSeconds;
    if (std::abs(effectiveBusinessDurationSeconds - simulate_end) > 1e-9)
    {
        std::cout << "新业务模型需要完整常态化任务周期：配置业务阶段时长 simulate_end="
                  << simulate_end << "s，调整为 effectiveBusinessDurationSeconds="
                  << effectiveBusinessDurationSeconds << "s" << std::endl;
        simulate_end = effectiveBusinessDurationSeconds;
    }
    const double businessStopTime = businessStartOffsetSeconds + simulate_end;
    const uint32_t highPriorityCycleCount = std::max<uint32_t>(
        1u,
        static_cast<uint32_t>(std::ceil(simulate_end / g_highPriorityTaskPeriodSeconds)));

    const double normalRequiredBandwidthMbps =
        static_cast<double>(g_normalTaskSliceSizeBytes) * 8.0 *
        static_cast<double>(g_normalTaskPacketCount) / g_normalTaskPeriodSeconds / 1e6;
    const double highPriorityRequiredBandwidthMbps = highPriorityRsvpBandwidthKbps / 1000.0;
    const double highPriorityTaskDataBits =
        static_cast<double>(g_highPriorityTaskSliceSizeBytes) * 8.0 *
        static_cast<double>(g_highPriorityTaskPacketCount);
    const double highPrioritySendDurationSeconds =
        std::max(1e-9, highPriorityTaskDataBits / (highPriorityRsvpBandwidthKbps * 1000.0));

    businessesExt.reserve(satelliteCount * normalCycleCount + highPriorityCycleCount);
    businessWindows.reserve(satelliteCount * normalCycleCount + highPriorityCycleCount);

    uint32_t normalCreated = 0;
    uint32_t highCreated = 0;
    uint32_t nextBusinessId = 0;

    // 常态化任务：每颗卫星每 normalTaskPeriodSeconds 秒产生1个任务；每个任务是一条业务流。
    for (uint32_t cycle = 0; cycle < normalCycleCount; ++cycle)
    {
        const double taskStartSeconds = businessStartOffsetSeconds +
                                        static_cast<double>(cycle) * g_normalTaskPeriodSeconds;
        const double taskStopSeconds = taskStartSeconds + g_normalTaskPeriodSeconds;

        for (uint32_t satIndex = 0; satIndex < satelliteCount; ++satIndex)
        {
            Ptr<Node> srcSat = satellites.Get(satIndex);
            Ptr<Node> dstGw = gateways.Get(satIndex % gatewayCount);
            const uint32_t businessId = nextBusinessId++;

            BusinessExt businessItem = {
                static_cast<int>(businessId),             // FlowID
                static_cast<int>(businessId),             // BusinessID
                static_cast<int>(srcSat->GetId()),        // 源节点：卫星
                static_cast<int>(dstGw->GetId()),         // 目的节点：信关站
                normalRequiredBandwidthMbps,              // RequiredBandwidth Mbps
                1.0,                                      // Weight
                0.0,                                      // UplinkRatio
                0.0,                                      // DownlinkRatio
                UserToGateway,                            // Type
                BestEffort,                               // MajorType：常态化任务
                0,                                        // QoSLevel
                Command,                                  // Subtype
                -1                                        // PairID
            };

            businessesExt.push_back(businessItem);
            businessWindows.emplace_back(taskStartSeconds, taskStopSeconds);
            ++normalCreated;
        }
    }

    // 高优先级任务：每 highPriorityTaskPeriodSeconds 秒只选择1颗卫星产生1个任务。
    for (uint32_t cycle = 0; cycle < highPriorityCycleCount; ++cycle)
    {
        const uint32_t satIndex = (cycle + 150) % satelliteCount;
        const double taskStartSeconds = businessStartOffsetSeconds +
                                        static_cast<double>(cycle) * g_highPriorityTaskPeriodSeconds +
                                        30.0;
        const double taskStopSeconds = taskStartSeconds + highPrioritySendDurationSeconds;
        Ptr<Node> srcSat = satellites.Get(satIndex);
        Ptr<Node> dstGw = gateways.Get(satIndex % gatewayCount);
        const uint32_t businessId = nextBusinessId++;

        BusinessExt businessItem = {
            static_cast<int>(businessId),             // FlowID
            static_cast<int>(businessId),             // BusinessID
            static_cast<int>(srcSat->GetId()),        // 源节点：每周期轮换1颗卫星
            static_cast<int>(dstGw->GetId()),         // 目的节点：信关站
            highPriorityRequiredBandwidthMbps,        // RequiredBandwidth Mbps
            20.0,                                     // Weight
            0.0,                                      // UplinkRatio
            0.0,                                      // DownlinkRatio
            UserToGateway,                            // Type
            HighPriority,                             // MajorType：高优先级任务
            0,                                        // QoSLevel
            Command,                                  // Subtype
            -1                                        // PairID
        };

        businessesExt.push_back(businessItem);
        businessWindows.emplace_back(taskStartSeconds, taskStopSeconds);
        ++highCreated;
    }

    std::filesystem::path outputDir("Statistics_874/output");
    std::error_code fsEc;
    std::filesystem::create_directories(outputDir, fsEc);
    if (fsEc)
    {
        std::cerr << "无法创建输出目录 " << outputDir << ": " << fsEc.message() << std::endl;
    }

    std::ofstream taskModelOut(outputDir / "periodic_task_business_model.txt",
                               std::ios::out | std::ios::trunc);
    if (taskModelOut.is_open())
    {
        taskModelOut << "[新周期任务业务模型]\n";
        taskModelOut << "normalSliceSizeBytes=" << g_normalTaskSliceSizeBytes << "\n";
        taskModelOut << "highPrioritySliceSizeBytes=" << g_highPriorityTaskSliceSizeBytes << "\n";
        taskModelOut << "normalPeriodSeconds=" << g_normalTaskPeriodSeconds << "\n";
        taskModelOut << "normalPacketsPerTask=" << g_normalTaskPacketCount << "\n";
        taskModelOut << "normalTaskDataBits="
                     << static_cast<uint64_t>(g_normalTaskSliceSizeBytes) * 8ull * g_normalTaskPacketCount
                     << "\n";
        taskModelOut << "normalCycleCount=" << normalCycleCount << "\n";
        taskModelOut << "normalFlowCount=" << normalCreated << "\n";
        taskModelOut << "highPriorityPeriodSeconds=" << g_highPriorityTaskPeriodSeconds << "\n";
        taskModelOut << "highPriorityDeadlineSeconds=" << g_highPriorityTaskDeadlineSeconds << "\n";
        taskModelOut << "highPriorityPacketsPerTask=" << g_highPriorityTaskPacketCount << "\n";
        taskModelOut << "highPriorityTaskDataBits="
                     << static_cast<uint64_t>(g_highPriorityTaskSliceSizeBytes) * 8ull * g_highPriorityTaskPacketCount
                     << "\n";
        taskModelOut << "highPriorityRsvpBandwidthKbps=" << highPriorityRsvpBandwidthKbps << "\n";
        taskModelOut << "highPrioritySendDurationSeconds=" << highPrioritySendDurationSeconds << "\n";
        taskModelOut << "highPriorityCycleCount=" << highPriorityCycleCount << "\n";
        taskModelOut << "highPriorityFlowCount=" << highCreated << "\n";
        taskModelOut << "businessStartSeconds=" << businessStartOffsetSeconds << "\n";
        taskModelOut << "businessStopSeconds=" << businessStopTime << "\n";
        taskModelOut << "effectiveBusinessDurationSeconds=" << simulate_end << "\n";
    }

    bm.PrintBusinessStatistics(businessesExt);
    noccMgr.SetAllBusinesses(businessesExt);
    BusinessCount = businessesExt.size();
    numBusinesses = businessesExt.size();

    std::map<uint32_t, uint32_t> dropbusiness_map;
    for (const auto& businessItem : businessesExt)
    {
        dropbusiness_map.insert({static_cast<uint32_t>(businessItem.BusinessID), 0});
    }
    noccMgr.m_dropbusiness_map = &dropbusiness_map;

    // 创建业务数据文件
    std::ofstream businessFile("businesses_generated.txt");
    if (!businessFile.is_open())
    {
        std::cerr << "无法创建业务数据文件 businesses_generated.txt" << std::endl;
        return 1;
    }

    businessFile << "# 新周期任务业务数据\n";
    businessFile << "# 格式: 流ID 业务ID 源节点ID 目标节点ID 业务类型 主要类型 QoS子类型 优先级 "
                    "带宽需求 权重 上行比例 下行比例 配对ID\n";
    businessFile << "# 业务类型: 1=U2U, 2=U2G, 3=G2U\n";
    businessFile << "# 主要类型: 1=高优先级, 2=QoS保障, 3=尽力而为\n";
    businessFile << "# 说明: 本文件已按 single_DGM300_ospf_business_mr_rsvp.cc 的周期任务模型生成。\n\n";
    for (const auto& businessItem : businessesExt)
    {
        businessFile << businessItem.FlowID << " " << businessItem.BusinessID << " "
                     << businessItem.SourceUserID << " " << businessItem.DestinationUserID << " "
                     << businessItem.Type << " " << businessItem.MajorType << " "
                     << businessItem.Subtype << " " << businessItem.QoSLevel << " "
                     << businessItem.RequiredBandwidth << " " << businessItem.Weight << " "
                     << businessItem.UplinkRatio << " " << businessItem.DownlinkRatio << " "
                     << businessItem.PairID << std::endl;
    }
    businessFile.close();
    std::cout << "业务数据已保存到 businesses_generated.txt" << std::endl;

    PeriodicTaskBusinessInstallResult installedApps = InstallPeriodicTaskUdpApplications(
        businessesExt,
        businessWindows,
        allNodes,
        businessPort,
        normalUdpReceiverDrainSeconds,
        highPriorityReceiverDrainSeconds,
        highPriorityRsvpBandwidthKbps);
    auto serverApps = installedApps.serverApps;
    auto clientApps = installedApps.clientApps;
    for (uint32_t i = 0; i < clientApps.GetN(); i++)
    {
        Ptr<MyUdpClient> client = DynamicCast<MyUdpClient>(clientApps.Get(i));
        if (client)
        {
            client->m_dropbusiness_map = &dropbusiness_map;
        }
    }

    std::cout << "已创建新周期任务业务：业务总数=" << businessesExt.size()
              << "，常态化业务=" << normalCreated
              << "，高优先级业务=" << highCreated
              << "，UDP客户端应用数量=" << clientApps.GetN()
              << "，UDP服务端应用数量=" << serverApps.GetN()
              << "，业务窗口=" << businessStartOffsetSeconds << "s - "
              << businessStopTime << "s" << std::endl;

    AlgorithmInputData inputdata;
    inputdata.Businesses = ConvertBusinessExtToSimple(businessesExt);
    PopulateAlgorithmInputMetadata(inputdata);
    std::cout << "[PYTHON-ROUTE] input metadata: Algo_Type="
              << (algo_type.empty() ? std::string("Dijkstra") : algo_type)
              << " orbitNum=" << orbitNum
              << " orbitSat=" << orbitSat
              << " phaseFactor=" << phaseFactor
              << std::endl;

    if (g_enablePythonRouteUpdate)
    {
        // NrmTcpServer is controlled by ns-3 application StopTime, while Python callback
        // happens in real wall-clock time.  The simulation can advance to businessStopTime
        // before Python connects back, which stops the system TCP listener and causes
        // Connection refused.  Keep the result listener alive for a long simulation-time
        // margin so callback replies can be accepted throughout the run.
        const double pythonListenerStopTime = businessStopTime + 1000000.0;

        std::cout << "[PYTHON-ROUTE] start NS-3 result listener on port "
                  << g_pythonResultPort
                  << ", window=[0," << pythonListenerStopTime << "]"
                  << ", businessStopTime=" << businessStopTime
                  << std::endl;
        noccMgr.ReceiveFromPythonMultiConstellation(g_pythonResultPort,
                                                    0.0,
                                                    pythonListenerStopTime);
    }
    else
    {
        std::cout << "[PYTHON-ROUTE] disabled: skip ReceiveFromPythonMultiConstellation/SendToPython/WaitForDataReceived"
                  << std::endl;
    }
    std::vector<NodeContainer> allNodes_vector;
    allNodes_vector.push_back(satellites_TSN);
    allNodes_vector.push_back(satellites_DGM);
    allNodes_vector.push_back(users);
    allNodes_vector.push_back(gateways);
    allNodes_vector.push_back(nocc);


    printtime();
    if (g_enablePythonRouteUpdate)
    {
        Simulator::Schedule(Seconds(g_firstRouteUpdateSeconds),
                            &UpdateState,
                            inputdata,
                            bm,
                            allNodes,
                            allNodes_vector,
                            constellations);
    }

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
    Simulator::Stop(Seconds(businessStopTime + std::max(normalUdpReceiverDrainSeconds, highPriorityReceiverDrainSeconds) + 20.0));
    Simulator::Run();
    Simulator::Destroy();

    std::cout << "仿真结束" << std::endl;
    uint64_t totalReceived = 0;
    for (uint32_t i = 0; i < serverApps.GetN(); i++)
    {
        if (DynamicCast<MyUdpServer>(serverApps.Get(i))->GetReceived() != 0)
        {
            std::cout << "Server " << i
                      << " received: " << DynamicCast<MyUdpServer>(serverApps.Get(i))->GetReceived()
                      << std::endl;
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
        // if (DynamicCast<MyUdpClient>(clientApps.Get(i)))
        // {
        //     std::cout << "Client " << i
        //               << " flowId: " << DynamicCast<MyUdpClient>(clientApps.Get(i))->GetFlowId()
        //               << " sent: " << DynamicCast<MyUdpClient>(clientApps.Get(i))->GetSent()
        //               << std::endl;
        // }
        totalSent += DynamicCast<MyUdpClient>(clientApps.Get(i))->GetSent();
    }

    std::cout << "totalSent: " << totalSent << std::endl;
    std::cout << "totalReceived: " << totalReceived << std::endl;
    std::cout << "totalDrop: " << totalDrop << std::endl;
    if (totalSent > 0)
    {
        std::cout << "totalDropRate: " << 1.0 - double(totalReceived) / double(totalSent) << std::endl;
    }
    else
    {
        std::cout << "totalDropRate: 0" << std::endl;
    }
    auto end_time = std::chrono::high_resolution_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::seconds>(end_time - start_time);
    std::cout << "仿真时间: " << duration.count() << "秒" << std::endl;
    return 0;
}


Ptr<Node>
FindNodeByIdLocal(const NodeContainer& nodes, uint32_t nodeId)
{
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<Node> node = nodes.Get(i);
        if (node && node->GetId() == nodeId)
        {
            return node;
        }
    }
    return nullptr;
}

bool
GetNodePrimaryIpv4Local(Ptr<Node> node, Ipv4Address& address)
{
    if (!node)
    {
        return false;
    }
    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    if (!ipv4)
    {
        return false;
    }
    for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
    {
        if (ipv4->GetNAddresses(ifIndex) == 0)
        {
            continue;
        }
        Ipv4Address candidate = ipv4->GetAddress(ifIndex, 0).GetLocal();
        if (candidate != Ipv4Address::GetAny() && candidate != Ipv4Address::GetLoopback())
        {
            address = candidate;
            return true;
        }
    }
    return false;
}

PeriodicTaskBusinessInstallResult
InstallPeriodicTaskUdpApplications(const std::vector<BusinessExt>& businessesExt,
                                   const std::vector<std::pair<double, double>>& businessWindows,
                                   NodeContainer& allNodes,
                                   uint16_t basePort,
                                   double normalReceiverDrainSeconds,
                                   double highPriorityReceiverDrainSeconds,
                                   double highPriorityBandwidthKbps)
{
    PeriodicTaskBusinessInstallResult result;
    uint32_t flowIndex = 0;

    for (const auto& businessItem : businessesExt)
    {
        const uint32_t businessId = static_cast<uint32_t>(businessItem.BusinessID);
        if (businessId >= businessWindows.size())
        {
            NS_FATAL_ERROR("业务ID超出业务时间窗数组范围: businessId=" << businessId
                           << " businessWindows.size=" << businessWindows.size());
        }

        Ptr<Node> srcNode = FindNodeByIdLocal(allNodes, static_cast<uint32_t>(businessItem.SourceUserID));
        Ptr<Node> dstNode = FindNodeByIdLocal(allNodes, static_cast<uint32_t>(businessItem.DestinationUserID));
        if (!srcNode || !dstNode)
        {
            NS_FATAL_ERROR("业务节点不存在: businessId=" << businessItem.BusinessID
                           << " srcNodeId=" << businessItem.SourceUserID
                           << " dstNodeId=" << businessItem.DestinationUserID);
        }

        Ipv4Address dstAddress;
        if (!GetNodePrimaryIpv4Local(dstNode, dstAddress))
        {
            NS_FATAL_ERROR("业务目的节点没有可用IPv4地址: businessId=" << businessItem.BusinessID
                           << " dstNodeId=" << businessItem.DestinationUserID);
        }

        const bool isHighPriority = businessItem.MajorType == HighPriority;
        const uint32_t packetSizeBytes = isHighPriority ? g_highPriorityTaskSliceSizeBytes
                                                        : g_normalTaskSliceSizeBytes;
        const uint32_t maxPackets = isHighPriority ? g_highPriorityTaskPacketCount
                                                   : g_normalTaskPacketCount;
        const double intervalSeconds = isHighPriority
            ? std::max(1e-9,
                       (static_cast<double>(packetSizeBytes) * 8.0) /
                           (std::max(1e-9, highPriorityBandwidthKbps) * 1000.0))
            : std::max(1e-9, g_normalTaskPeriodSeconds / static_cast<double>(g_normalTaskPacketCount));
        const double receiverDrainSeconds = isHighPriority ? highPriorityReceiverDrainSeconds
                                                           : normalReceiverDrainSeconds;
        const double startSeconds = businessWindows[businessId].first;
        const double stopSeconds = businessWindows[businessId].second;
        const uint16_t port = static_cast<uint16_t>(basePort + flowIndex + 1);

        NodeContainer serverNode;
        serverNode.Add(dstNode);
        MyUdpServerHelper serverHelper(port);
        ApplicationContainer serverApp = serverHelper.Install(serverNode);
        serverApp.Start(Seconds(startSeconds));
        serverApp.Stop(Seconds(stopSeconds + receiverDrainSeconds));
        result.serverApps.Add(serverApp);

        MyUdpClientHelper clientHelper(Address(InetSocketAddress(dstAddress, port)), port);
        clientHelper.SetFlowId(static_cast<uint32_t>(businessItem.FlowID));
        clientHelper.SetAttribute("PacketSize", UintegerValue(packetSizeBytes));
        clientHelper.SetAttribute("MaxPackets", UintegerValue(maxPackets));
        clientHelper.SetAttribute("Interval", TimeValue(Seconds(intervalSeconds)));
        ApplicationContainer clientApp = clientHelper.Install(srcNode);
        clientApp.Start(Seconds(startSeconds));
        clientApp.Stop(Seconds(stopSeconds));
        result.clientApps.Add(clientApp);

        ++flowIndex;
    }

    return result;
}

void
UpdateState(AlgorithmInputData inputdata,
            BusinessManagerHelper& bm,
            NodeContainer& allNodes,
            std::vector<NodeContainer>& allNodes_vector,
            std::vector<ConstellationConfig>& constellations)
{
    if (!g_enablePythonRouteUpdate)
    {
        return;
    }

    // 主进程：发送数据到Python服务器并等待响应
    std::cout << "UpdateState: 当前仿真时间: " << Simulator::Now().GetSeconds() << " 秒"
              << std::endl;
    std::cout << "UpdateState: 发送数据到Python服务器" << std::endl;

    // allNodes_vector: 0=TSN, 1=DGM, 2=users, 3=gateways, 4=nocc
    Graph graph_TSN =
        GenerateConstellationGraphWithUsers(allNodes_vector[0],
                                            allNodes_vector[2],
                                            allNodes_vector[3],
                                            constellations[0]);
    std::cout << "TSN星座图构建完成，包含 " << allNodes_vector[0].GetN() << " 颗卫星" << std::endl;

    Graph graph_DGM = GenerateGraphDGM(allNodes_vector[1],
                                       allNodes_vector[2],
                                       allNodes_vector[3],
                                       allNodes_vector[4],
                                       constellations[1]);
    std::cout << "DGM星座图构建完成，包含 " << allNodes_vector[1].GetN() << " 颗卫星" << std::endl;

    // 将两个星座图合并。XW 已删除。
    std::vector<Graph> constellationGraphs = {graph_TSN, graph_DGM};
    std::vector<int> nodeOffsets = {0, 0};
    Graph mergedConstellationGraph = MergeConstellationGraphs(constellationGraphs, nodeOffsets);

    inputdata.Graph = ConvertGraphToMap(mergedConstellationGraph);
    inputdata.CurrentTime = static_cast<int>(Simulator::Now().GetSeconds());
    PopulateAlgorithmInputMetadata(inputdata);
    std::cout << "inputdata.Graph.size(): " << inputdata.Graph.size() << std::endl;
    std::cout << "UpdateState: metadata Algo_Type="
              << (algo_type.empty() ? std::string("Dijkstra") : algo_type)
              << " orbitNum=" << orbitNum
              << " orbitSat=" << orbitSat
              << " phaseFactor=" << phaseFactor
              << std::endl;
    noccMgr.SendToPython(inputdata);

    // 阻塞等待Python服务器返回数据
    std::cout << "UpdateState: 开始等待Python服务器响应..." << std::endl;
    noccMgr.WaitForDataReceived();
    std::cout << "UpdateState: Python服务器响应完成，继续执行" << std::endl;
    std::cout << "UpdateState: 更新客户端" << std::endl;
    Simulator::Schedule(Seconds(10.0),
                        &UpdateState,
                        inputdata,
                        bm,
                        allNodes,
                        allNodes_vector,
                        constellations);
}

void
printtime()
{
    g_multiDomainInterface.PublishSimulationTime(Simulator::Now());
    Simulator::Schedule(Seconds(1), &printtime);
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
