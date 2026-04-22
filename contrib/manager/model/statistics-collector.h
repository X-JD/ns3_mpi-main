#ifndef STATISTICS_COLLECTOR_H
#define STATISTICS_COLLECTOR_H

#include "ns3/application-container.h"
#include "ns3/core-module.h"
#include "ns3/ipv4-interface-container.h"
#include "ns3/manager-module.h"
#include "ns3/net-device.h"
#include "ns3/node-container.h"
#include "ns3/object.h"

#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace ns3
{

class MyUdpClient;
class MyUdpServer;

/**
 * \ingroup statistics
 * \brief 子网业务流统计收集器
 *
 * 该类负责收集和统计所有业务流的收发包情况，按子网分类输出到txt文件
 */
class StatisticsCollector : public Object
{
  public:
    static TypeId GetTypeId(void);

    StatisticsCollector();
    virtual ~StatisticsCollector();

    /**
     * \brief 构造函数
     * \param systemId 系统ID
     * \param outputFile 输出文件名
     * \param allNodes 所有节点
     */
    StatisticsCollector(uint32_t systemId,
                        std::string outputFile,
                        std::vector<BusinessExt>* businesses,
                        NodeContainer allNodes,
                        NodeContainer satNodes,
                        ApplicationContainer clients,
                        ApplicationContainer servers);

    // 设置/获取 统计输出文件名
    void SetOutputFile(std::string filename);

    std::string GetOutputFile()
    {
        return m_outputFile;
    };

    // 设置/获取 业务列表
    void SetBusinesses(std::vector<BusinessExt>* businesses);

    std::vector<BusinessExt>* GetBusinesses()
    {
        return m_businesses;
    };

    // 设置/获取 所有节点
    void SetAllNodes(NodeContainer& allNodes);

    NodeContainer GetAllNodes()
    {
        return m_allNodes;
    };

    // 设置/获取 卫星节点
    void SetSatNodes(NodeContainer& satNodes);

    NodeContainer GetSatNodes()
    {
        return m_satNodes;
    };

    // 设置/获取 卫星的网络设备
    void SetSatNetDevices();

    std::vector<std::pair<uint32_t, Ptr<NetDevice>>> GetSatNetDevices()
    {
        return m_SatNetDevices;
    };

    std::vector<std::pair<uint32_t, Ptr<GSLNetDevice>>> GetGSLNetDevices_Sat()
    {
        return m_GSLNetDevices_Sat;
    };

    std::vector<std::pair<uint32_t, Ptr<PointToPointNetDevice>>> GetPointToPointNetDevices_Sat()
    {
        return m_PointToPointNetDevices_Sat;
    };

    std::vector<std::pair<uint32_t, Ptr<GSLNetDevice>>> GetGSLNetDevices_Ground()
    {
        return m_GSLNetDevices_Ground;
    };

    // 设置/获取 客户端应用
    void SetClients(ApplicationContainer& clients);

    std::map<uint32_t, std::vector<Ptr<MyUdpClient>>> GetClients()
    {
        return m_clients;
    };

    std::vector<Ptr<MyUdpClient>> GetClient(uint32_t flowId);

    // 设置/获取 服务器应用
    void SetServers(ApplicationContainer& servers);
    void RefreshServers(); // 刷新服务器应用，在记录统计信息前按照业务ID重新记录服务器应用

    ApplicationContainer GetServersContainer()
    {
        return m_serversContainer;
    };

    std::map<uint32_t, Ptr<MyUdpServer>> GetServers()
    {
        return m_servers;
    };

    Ptr<MyUdpServer> GetServer(uint32_t flowId);

    // 收集统计信息并输出到文件
    void CollectAndOutputStatistics();
    void CollectAndOutputStatistics_NoneZero();
    void ClearStatistics(); // 清空路径上的统计信息
    std::vector<uint32_t>* m_droppacketcount;
    uint32_t businessCount;

  private:
    uint32_t m_systemId;                    // 系统ID
    std::string m_outputFile;               // 输出文件名
    std::vector<BusinessExt>* m_businesses; // 业务列表指针
    NodeContainer m_allNodes;               // 所有节点
    NodeContainer m_satNodes;               // 卫星节点
    std::vector<std::pair<uint32_t, Ptr<NetDevice>>>
        m_SatNetDevices; // 星上网络设备, pair<节点ID, 网络设备指针>
    std::vector<std::pair<uint32_t, Ptr<GSLNetDevice>>>
        m_GSLNetDevices_Sat; // 星上GSL网络设备, pair<节点ID, GSL网络设备指针>
    std::vector<std::pair<uint32_t, Ptr<PointToPointNetDevice>>>
        m_PointToPointNetDevices_Sat; // 星上点对点网络设备, pair<节点ID, p2p网络设备指针>
    std::vector<std::pair<uint32_t, Ptr<GSLNetDevice>>>
        m_GSLNetDevices_Ground; // 地面GSL网络设备, pair<节点ID, GSL网络设备指针>
    std::map<uint32_t, std::vector<Ptr<MyUdpClient>>>
        m_clients; // 客户端应用(关键字为业务ID，值为客户端应用指针的vector，每个客户端的业务ID与关键字相同)
    std::map<uint32_t, Ptr<MyUdpServer>>
        m_servers;                           // 服务器应用(关键字为业务ID，值为服务器应用指针)
    ApplicationContainer m_serversContainer; // 服务器应用容器
};

} // namespace ns3

#endif /* STATISTICS_COLLECTOR_H */