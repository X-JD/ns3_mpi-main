#ifndef BUSINESS_MANAGER_HELPER_H
#define BUSINESS_MANAGER_HELPER_H

#include <vector>
#include <string>
#include <map>
#include <unordered_map>
#include <random>
#include <utility>
#include "ns3/nstime.h"
#include "ns3/ipv4-address.h"
#include "ns3/nrm-data-structs.h"
#include "ns3/core-module.h"
#include "ns3/node-container.h"
#include "ns3/application-container.h"
#include "ns3/my-udp-client-server-helper.h"
#include "ns3/on-off-helper.h"
#include "ns3/packet-sink-helper.h"

namespace ns3 {

// 三大业务类型
enum BusinessMajorType {
    HighPriority = 1,   // 高优先级业务
    QoSGuaranteed = 2,  // QoS保障业务
    BestEffort = 3      // 尽力而为业务
};

// QoS保障业务的子类型
enum QoSBusinessSubtype {
    Command = 1,        // 指令类
    File = 2,           // 文件类
    Streaming = 3,      // 流媒体类
    Interactive = 4,    // 实时交互类
    RemoteControl = 5   // 远程操控类
};

struct BusinessExt {
    int FlowID;                // 流ID，每个流唯一
    int BusinessID;            // 业务ID，双向流共用
    int SourceUserID;
    int DestinationUserID;
    double RequiredBandwidth;
    double Weight;
    double UplinkRatio;
    double DownlinkRatio;
    BusinessType Type;
    BusinessMajorType MajorType;
    int QoSLevel;              // QoS优先级（1-6），仅QoS保障业务有效
    QoSBusinessSubtype Subtype;// QoS子类型，仅QoS保障业务有效
    int PairID = -1;           // 实时交互类业务的双向流配对ID，非实时交互类为-1
};

class BusinessManagerHelper {
public:
    BusinessManagerHelper();
    ~BusinessManagerHelper() = default;

    // 设置业务生成参数
    void SetBusinessRatios(double highPriorityRatio, double qosRatio, double bestEffortRatio);
    void SetBusinessRatios(double highPriorityRatio, double qosRatio); // 重载函数，尽力而为默认为0
    void SetQoSSubtypeRatios(const std::map<QoSBusinessSubtype, double>& subtypeRatios);
    void SetQoSDefaultBandwidth(QoSBusinessSubtype subtype, double bandwidthMbps);
    void SetQoSDefaultBandwidthBidirectional(QoSBusinessSubtype subtype, double uplinkBandwidthMbps, double downlinkBandwidthMbps);
    
    // 设置各类型业务的权重
    void SetBusinessWeights(double highPriorityWeight, double fileWeight, double streamingWeight, double commandWeight, 
                            double interactiveWeight, double remoteControlWeight);
    
    // 设置高优先级业务带宽范围
    void SetHighPriorityBandwidth(double minBandwidthMbps, double maxBandwidthMbps);
    
    // 设置用户位置信息
    void SetUserPositions(const std::vector<Vector>& userPositions);
    
    // 从NodeContainer中提取用户位置信息
    void ExtractUserPositionsFromNodes(const NodeContainer& users);
    
    // 生成业务
    std::vector<BusinessExt> GenerateBusinesses(
        uint32_t numBusinesses,
        uint32_t numSatellites,
        uint32_t numUsers,
        uint32_t numGateways,
        double ratioU2U,
        double ratioU2G,
        double ratioG2U
    );

    // 生成服务器应用
    void GenerateServer(NodeContainer users,NodeContainer gateways);
    // 更新客户端应用
    void UpdateClient(NodeContainer allNodes);

    // 根据业务时间表创建MyUdp应用
    void CreateApplicationsWithSchedule(
        const std::vector<BusinessExt>& businesses,
        const std::vector<std::vector<uint32_t>>& businessSchedules,
        NodeContainer allNodes,
        uint16_t port = 9
    );

    // 从业务文件读取业务并创建应用，返回<serverApps, clientApps>
    std::pair<ApplicationContainer, ApplicationContainer> CreateApplicationsFromBusinessFile(
        const std::string& businessFilePath,
        NodeContainer allNodes,
        const NodeContainer& users,
        const NodeContainer& gateways,
        std::vector<BusinessExt>* loadedBusinesses = nullptr,
        uint16_t port = 9);

    // 从 routing_output 文件读取业务并创建应用，返回<serverApps, clientApps>
    std::pair<ApplicationContainer, ApplicationContainer> CreateApplicationsFromRoutingFile(
        const std::string& routingFilePath,
        NodeContainer allNodes,
        const NodeContainer& satellites,
        const NodeContainer& users,
        const NodeContainer& gateways,
        std::vector<BusinessExt>* loadedBusinesses = nullptr,
        std::unordered_map<int, std::vector<int>>* loadedPaths = nullptr,
        uint16_t port = 9);

    // 获取客户端应用和服务器应用
    ApplicationContainer GetClientApps(){return m_clientApps;}
    ApplicationContainer GetClientApps(uint32_t flowId);
    ApplicationContainer GetServerApps(){return m_serverApps;}
    ApplicationContainer GetServerApps(uint32_t flowId);
    
    // 打印业务列表和统计信息
    void PrintBusinessList(const std::vector<BusinessExt>& businesses);
    void PrintBusinessStatistics(const std::vector<BusinessExt>& businesses);

    // 设置用户在各秩中的分布
    void SetUserInRank(std::vector<std::vector<uint32_t>>* user_in_rank);

    // 生成满足距离约束的用户到用户业务对
    void InstallApplicationsWithTimeRanges(const std::vector<BusinessExt>& businesses,
                                           const std::vector<std::pair<double, double>>& timeRanges,
                                           NodeContainer nodes,
                                           uint16_t port);

private:
    // 计算两个用户之间的距离（单位：米）
    double CalculateUserDistance(int user1Index, int user2Index) const;
    
    // 生成满足距离约束的用户到用户业务对
    std::pair<int, int> GenerateUserToUserPair(int userStartID, uint32_t numUsers, double minDistanceKm = 5000.0);
    void CreateApplicationsWithTimeRanges(const std::vector<BusinessExt>& businesses,
                                          const std::vector<std::pair<double, double>>& businessWindows,
                                          NodeContainer allNodes,
                                          uint16_t port);
    double m_highPriorityRatio;
    double m_qosRatio;
    double m_bestEffortRatio;

    std::map<QoSBusinessSubtype, double> m_qosSubtypeRatios;
    std::map<QoSBusinessSubtype, double> m_qosDefaultBandwidth;
    // 双向带宽配置（用于Interactive和RemoteControl）
    std::map<QoSBusinessSubtype, double> m_qosUplinkBandwidth;
    std::map<QoSBusinessSubtype, double> m_qosDownlinkBandwidth;
    // 业务权重配置
    double m_highPriorityWeight;
    std::map<QoSBusinessSubtype, double> m_qosWeights;
    // 高优先级业务带宽配置
    double m_highPriorityMinBandwidth;
    double m_highPriorityMaxBandwidth;
    std::mt19937 m_gen;
    
    // 用户位置信息
    std::vector<Vector> m_userPositions;
    bool m_hasUserPositions = false;

    std::vector<std::vector<uint32_t>>* m_user_in_rank;
    std::vector<std::vector<BusinessExt>> m_businesses_per_src;
    // 应用容器
    ApplicationContainer m_clientApps;
    ApplicationContainer m_serverApps;
    
    // 存储所有业务信息的映射，键为流ID，值为业务对象
    std::map<int, BusinessExt> m_allBusinesses;
};

} // namespace ns3

#endif // BUSINESS_MANAGER_HELPER_H 
