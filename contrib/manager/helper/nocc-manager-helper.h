//
// Created by kuxia on 24-11-12.
//

#ifndef NS3_NOCC_MANAGER_HELPER_H
#define NS3_NOCC_MANAGER_HELPER_H


#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include"ns3/satellite-module.h"
#include "ns3/dynamic-module.h"
#include "ns3/nrm-module.h"
#include "ns3/business-manager-helper.h"
#include "ns3/simulator-parameter-module.h"
#include "ns3/algorithm-data-structs.h"
#include <unordered_map>
#include <vector>
#include <mutex>
#include <condition_variable>
#include <mpi.h>

namespace ns3
{
typedef std::vector<std::vector<std::string>> FlowTables;
class NoccManagerHelper
{
    public:
    // 初始化（安装）交换机，返回包含所有交换机设备的NetDeviceContainer
    NetDeviceContainer InitializeSwitch(NetDeviceContainer gsl,NetDeviceContainer isl,NetDeviceContainer gn,NodeContainer satellite,NodeContainer user,NodeContainer gateway,NodeContainer nocc);
    void SetRoutingProtocol(NodeContainer satellite,NodeContainer user,NodeContainer gateway,NodeContainer nocc);
    
    // 四种节点、轨道面数nplane、面内卫星数nast
    FlowTables InitializeFlowtable(NodeContainer satellite,NodeContainer user,NodeContainer gateway,NodeContainer nocc);
    void SetMembers(int nplane, int nsat_plane, int phase_factor, std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac, int slot_duration, int timeslot_duration);
    void SetMembers(std::vector<ConstellationConfig> constellations, std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac, int slot_duration, int timeslot_duration);
    void SetNumbers(int total_satellites, int total_users);
    void GenerateFlowApp(NodeContainer satellite,NodeContainer user,NodeContainer gateway,NodeContainer nocc);
    void GenerateTimeSlotTable(int start_time);
    std::vector<std::vector<int>> GetTimeSlotTable();
    void SendDataToNRM(NodeContainer satellite,NodeContainer user,NodeContainer gateway,NodeContainer nocc, const std::vector<Business>& businesses, int T);
    void ReceiveDataFromNRM(NodeContainer& nocc, uint16_t port, double startTime, double stopTime);
    void UpdateSignaling(NodeContainer satellite,NodeContainer user,NodeContainer gateway,NodeContainer nocc,int T);
    // void UpdateState(NodeContainer satellite,NodeContainer user,NodeContainer gateway,int T);
    
    void InitializeTimeSlotTable(NodeContainer user,int start);
    void UpdateTimeSlotTable(NodeContainer user,int start);
    void SetUserToSatelliteMap(std::unordered_map<int, int> UserToSatelliteMap);
    std::unordered_map<int, int> GetUserToSatelliteMap();
    void SetportMaps(std::vector<std::map<Direction, uint32_t>>* portMaps);
    void SetNeighborPortMaps(std::vector<std::unordered_map<uint32_t, uint32_t>>* neighborPortMaps);
    void SetUseMultiConstellation(bool enable);
    std::vector<std::map<Direction, uint32_t>>* GetportMaps();

    void UpdateAcceptedBusinesses(AcceptedBusinessesData* data);
    const std::unordered_map<int, std::vector<int>>& GetAcceptedBusinesses() const;

    // 根据业务路径更新流表
    void UpdateFlowTableWithBusinessPaths(const std::unordered_map<int, std::vector<int>>& businessPaths);

    // 根据完整路径更新流表
    void UpdateFlowTable(const std::unordered_map<int, std::vector<int>>& businessPaths);
    void UpdateFlowTableFromExplicitRoutes(
        const std::unordered_map<int, std::vector<int>>& businessPaths);
    void UpdateFlowTableForMultiConstellation(
        const std::unordered_map<int, std::vector<int>>& businessPaths);

    // 设置所有业务信息
    void SetAllBusinesses(const std::vector<Business>& allBusinesses);
    void SetAllBusinesses(const std::vector<BusinessExt>& businessesExt);

    // 设置 m_allNodes
    void SetAllNodes(const NodeContainer& allNodes);

    // 获取 m_allNodes
    NodeContainer GetAllNodes() const;

    const std::unordered_map<int, BusinessExt>& GetAllBusinessesExt() const;

    void SendToPython(AlgorithmInputData inputData,
    const std::string& goServerIp = "127.0.0.1",
    uint16_t ns3ClientPort = 9090);
    void ReceiveFromPython(uint16_t ns3ServerPort = 9091, double startTime = 0.0, double stopTime = 10.0);
    void HandleReceivedBusinesses(AcceptedBusinessesData* data);
    void ReceiveFromPythonMultiConstellation(uint16_t ns3ServerPort, double startTime, double stopTime);
    void HandleReceivedBusinessesMultiConstellation(AcceptedBusinessesData* data);

    // 等待数据接收的阻塞函数
    void WaitForDataReceived();
    
    // MPI广播业务路径数据
    void BroadcastBusinessPaths();
    
    // 接收广播的业务路径数据
    void ReceiveBroadcastBusinessPaths();

    // 统一时间更新流表（可配置延迟）
    void SetUnifiedUpdateDelay(Time delay);
    Time GetUnifiedUpdateDelay() const;
    void ScheduleUnifiedUpdateAt(const Time& when);
    void ApplyPendingBusinesses();

    // MPI文件同步路径数据
    void WriteBusinessesToFile(const std::unordered_map<int, std::vector<int>>& businesses,
                               int simTimeSec);
    void ScheduleReadBusinessesFromFile(const Time& delay, int expectedTimeSec);
    void ReadBusinessesFromFile(int expectedTimeSec);

    // 异步广播状态查询
    bool IsAsyncBroadcastInProgress() const;
    bool IsAsyncBroadcastDone() const;
    void ClearAsyncBroadcastState();

    std::vector<uint32_t> m_droppacketcount;

    std::map<uint32_t, uint32_t>* m_dropbusiness_map;

    // 新增：支持LBBD算法的发送函数
    void SendToPythonLBBD(AlgorithmInputDataLBBD inputData,
    const std::string& goServerIp = "127.0.0.1",
    uint16_t ns3ClientPort = 9090);

    // 新增：设置交互信息输出文件
    void SetInteractionOutputFile(const std::string& filePath);

    private:
    enum class AsyncBcastStage
    {
        None,
        Length,
        Data
    };

    void StartAsyncBroadcast();
    void ScheduleAsyncBroadcast(const Time& delay);
    void ScheduleBroadcastPoll();
    void PollAsyncBroadcast();
    void StagePendingBusinesses(const std::unordered_map<int, std::vector<int>>& businesses);

    DijkstraCalculator m_calculator;
    std::vector<std::string> m_allflowtables;
    std::vector<std::vector<int>> m_timeslottable;
    NetDeviceContainer m_switches;
    int m_nplane;
    int m_nsat_plane;
    int m_slot_duration;
    int m_timeslot_duration;
    int m_phase_factor;
    int m_total_satellites;
    int m_total_users;
    std::vector<ConstellationConfig> m_constellations;
    Graph m_graph; 
    std::unordered_map<int, int> m_UserToSatelliteMap; // 地面用户到卫星的映射关系   
    std::vector<std::map<Direction, uint32_t>>* m_portMaps = nullptr;
    std::vector<std::unordered_map<uint32_t, uint32_t>>* m_neighborPortMaps = nullptr;
    std::vector<std::pair<Ipv4Address, Mac48Address>> m_ip2mac;
    std::unordered_map<int, std::vector<int>> m_acceptedBusinesses;
    std::unordered_map<int, std::vector<int>> m_pendingBusinesses;
    bool m_hasPendingBusinesses = false;

    // 存储所有业务信息的映射，键为业务ID，值为业务对象
    std::unordered_map<int, Business> m_allBusinesses;
    std::unordered_map<int, BusinessExt> m_allBusinessesExt;

    NodeContainer m_allNodes; // 存储所有节点的容器

    // 用于阻塞等待的同步机制
    std::mutex m_dataMutex;
    std::condition_variable m_dataReceived;
    bool m_dataReceivedFlag = false;  // 初始化为false
    
    // 用于MPI广播的成员变量
    std::unordered_map<int, std::vector<int>> m_broadcastBusinessPaths;

    bool m_asyncBcastInProgress = false;
    bool m_asyncBcastDone = false;
    bool m_asyncBcastScheduled = false;
    bool m_asyncBcastPollScheduled = false;
    AsyncBcastStage m_asyncBcastStage = AsyncBcastStage::None;
    int m_asyncBcastLength = 0;
    std::vector<char> m_asyncBcastBuffer;
    MPI_Request m_asyncBcastLenReq = MPI_REQUEST_NULL;
    MPI_Request m_asyncBcastDataReq = MPI_REQUEST_NULL;

    // 文件同步状态
    int m_lastFileTime = -1;
    bool m_fileReadScheduled = false;
    bool m_useMultiConstellation = false;

    // 统一时间更新流表配置
    bool m_useUnifiedUpdate = false;
    bool m_unifiedUpdateScheduled = false;
    Time m_unifiedUpdateDelay = Seconds(0.0);
    Time m_unifiedUpdateTime = Seconds(0.0);

    // 交互信息输出文件路径
    std::string m_interactionOutputFile;

    void Setnplane(int nplane);
    void Setnsatplane(int nsat_plane);
    void SetIp2Mac(std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac);
    void ProcessReceivedBusinesses(const std::unordered_map<int, std::vector<int>>& businesses);

};
}
#endif // NS3_NOCC_MANAGER_HELPER_H
