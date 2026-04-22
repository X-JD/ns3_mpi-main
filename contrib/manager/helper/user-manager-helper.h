#ifndef USER_MANAGER_HELPER_H
#define USER_MANAGER_HELPER_H

#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include "ns3/mobility-module.h"
#include "ns3/dynamic-module.h"
#include "ns3/satellite-network-module.h"
#include "ns3/internet-module.h"
#include "ns3/nrm-module.h"
#include"vector"
#include"fstream"
#include"tuple"
#include <optional>
typedef ns3::Vector Pos;
typedef std::vector<Pos> PosList;

namespace ns3
{

// Each class should be documented using Doxygen,
// and have an \ingroup user-manager directive

//先配用户数，再配业务数，按比例分配业务到用户
//每个用户的业务是一个随机变量x(E(x)*total_usr = total_bus)，根据配比分配给每个用户

//每个卫星对地四个波束也就是四个netdevice，用户随机接入四个中的一个
//新增两个netdevice与信关站通信

//枚举分布模型
enum DistributionMode {uniform , density};
class UserManagerHelper{
  public:
    UserManagerHelper();
    virtual ~UserManagerHelper(){};

    void SetAttributes(std::string filename);
    void SetUserNum(double end2end_ratio,double data_back_ratio,uint32_t bus_exp,uint32_t total_user,DistributionMode mode);
    void SetUserDistribution(uint32_t total_user, DistributionMode mode);  // 设置用户分布
    void SetGate(double gateway_num,PosList gateway_pos);
    void SetUserBps(DataRate min_bps,DataRate max_bps);
    void SetGatewayBps(DataRate min_bps,DataRate max_bps);
    void SetNOCCBps(DataRate bps);
    void SetUserLinkRate(DataRate rate);  // 设置用户链路统一速率
    void SetBusinessTime(double start_time,double end_time);
    // 新增：设置用户位置列表
    void SetUserPosList(std::vector<std::vector<double>> userPositions);
    //生成用户
    NodeContainer GenerateUser();
    //生成信关站
    NodeContainer GenerateGateway();
    //生成NOCC
    NodeContainer GenerateNOCC(double lon,double lat,double hei);
    //建立链路
    NetDeviceContainer GenerateGSLLink(NodeContainer satellite,NodeContainer user,NodeContainer gateway);
    NetDeviceContainer GenerateGSLLink2(NodeContainer satellite,NodeContainer user,NodeContainer gateway);
    NetDeviceContainer GenerateGNLink(NodeContainer gateway,NodeContainer nocc);
    //分配用户ip
    Ipv4InterfaceContainer AssignGSLIp(NetDeviceContainer gsl,Ipv4AddressHelper address);
    //分配信关站ip
    Ipv4InterfaceContainer AssignGNLIp(NetDeviceContainer gnl,Ipv4AddressHelper address);
    //建立业务
    std::pair<ApplicationContainer,ApplicationContainer> GenerateBusiness(NodeContainer user,NodeContainer gateway,NodeContainer nocc);
    std::pair<ApplicationContainer,ApplicationContainer> UpdateApplications(
      const std::vector<Business> &allBusinesses,
      const std::unordered_map<int, std::vector<int>> &acceptedBusinessPaths,
      const NodeContainer& users,
      const NodeContainer& gateways,
      double startTime,
      double endTime,
      int numSatellites);
    //填充arp缓存
    std::vector<std::pair<Ipv4Address, Mac48Address>> PopulateArpCaches(NodeContainer nodes);

    //随机生成LLA位置
    void randomLLA(double min_lon,double max_lon,double min_lat,double max_lat,double min_alt,double max_alt);

    // === 用户分级划分与速率设置 ===

    // 按比例划分用户为三档（高、中、低）
    void SplitUsersByRateClass(const NodeContainer& users, double highRatio, double midRatio);

    // 为某一档次用户设置速率区间（单位 Mbps）
    void SetUserRateForClass(const NodeContainer& classUsers, uint32_t minMbps, uint32_t maxMbps);

    // 获取不同等级用户
    NodeContainer GetHighUsers() const;
    NodeContainer GetMidUsers() const;
    NodeContainer GetLowUsers() const;

    std::vector<Business> GenerateRandomBusinesses(
      uint32_t numBusinesses,
      const ns3::NodeContainer& users,
      const ns3::NodeContainer& gateways,
      int numSatellites,
      double ratioU2U,
      double ratioU2G,
      double ratioG2U);
    
    //TODO:待实现
    std::map<Ipv4Address, uint32_t>* GetIpv42Userindex();
    void SetIpv42Userindex(uint32_t startindex,Ipv4InterfaceContainer gslIf);

    void AssignSystemId(NodeContainer&users,NodeContainer& gateway,NodeContainer& satellites,std::unordered_map<int, int> UserToSatelliteMap,std::unordered_map<int, int> GatewayToSatelliteMap);
    
    std::vector<std::vector<uint32_t>> GetUserInRank();

    
    
  private:
    //总业务期望
    uint32_t m_business_exp;
    //端到端业务占比
    double m_end2end_ratio;
    //数据回境业务占比
    double m_data_back_ratio;
    //总用户数
    uint32_t m_total_user;
    //用户分布模式
    DistributionMode m_distribution_mode;
    //用户位置
    PosList m_user_pos;
    //用户最小bps
    DataRate m_min_bps;
    //用户最大bps
    DataRate m_max_bps;
    //用户链路速率
    DataRate m_userLinkRate;
    //信关站数量
    uint32_t m_gateway_num;
    //信关站位置
    PosList m_gateway_pos;
    //信关站最小bps
    DataRate m_gateway_min_bps;
    //信关站最大bps
    DataRate m_gateway_max_bps;
    //NOCCbps
    DataRate m_nocc_bps;
    //业务开始时间
    double  m_start_time;
    //业务结束时间
    double  m_end_time;

    ApplicationContainer m_currentClients;
    ApplicationContainer m_currentServers;

    // === 三档用户分类容器 ===
    NodeContainer m_highUsers;
    NodeContainer m_midUsers;
    NodeContainer m_lowUsers;

    // 新增：用户位置列表和标志
    std::vector<std::vector<double>> m_user_pos_list;
    bool m_use_pos_list = false;

    std::map<Ipv4Address, uint32_t> m_ipv4_2_userindex;

    std::vector<std::vector<uint32_t>> m_user_in_rank;

};
Pos LLAToECEF(double lon,double lat,double alt);
Pos ECEFToLLA(Pos pos);

}

#endif /* USER_MANAGER_HELPER_H */
