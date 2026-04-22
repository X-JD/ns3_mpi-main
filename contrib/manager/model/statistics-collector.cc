/*
 * Copyright (c) 2024
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation;
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#include "statistics-collector.h"

#include "ns3/log.h"
#include "ns3/mpi-interface.h"
#include "ns3/my-udp-client.h"
#include "ns3/my-udp-server.h"
#include "ns3/simulator.h"

#include <fstream>
#include <iomanip>
#include <iostream>
#include <set>
extern std::string algo_type;
extern uint32_t numBusinesses;
extern int orbitNum;
extern int orbitSat;

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("StatisticsCollector");

NS_OBJECT_ENSURE_REGISTERED(StatisticsCollector);

TypeId
StatisticsCollector::GetTypeId(void)
{
    static TypeId tid = TypeId("ns3::StatisticsCollector")
                            .SetParent<Object>()
                            .SetGroupName("Manager")
                            .AddConstructor<StatisticsCollector>();
    return tid;
}

StatisticsCollector::StatisticsCollector()
{
    NS_LOG_FUNCTION(this);
    m_systemId = MpiInterface::GetSystemId();
    // 将文件名中的LBBD替换为FlowTrace，并改存到 data-业务数 目录
    std::string algoForFile = (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
    m_outputFile = "Statistics_874/data-" + std::to_string(numBusinesses) + "/statistics_system_" + std::to_string(m_systemId) + "_" + std::to_string(orbitNum) + "_" + std::to_string(orbitSat) + "_" + algoForFile + "_" + std::to_string(numBusinesses) + ".txt";
    m_businesses = nullptr;
}

StatisticsCollector::StatisticsCollector(uint32_t systemId,
                                         std::string outputFile,
                                         std::vector<BusinessExt>* businesses,
                                         NodeContainer allNodes,
                                         NodeContainer satNodes,
                                         ApplicationContainer clients,
                                         ApplicationContainer servers)
    : m_systemId(systemId),
      m_businesses(businesses)
{
    NS_LOG_FUNCTION(this);
    // 将文件名中的LBBD替换为FlowTrace，并改存到 data-业务数 目录
    std::string algoForFile = (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
    m_outputFile = "Statistics_874/data-" + std::to_string(numBusinesses) + "/" + outputFile + "_system_" + std::to_string(systemId) + "_" + std::to_string(orbitNum) + "_" + std::to_string(orbitSat) + "_" + algoForFile + "_" + std::to_string(numBusinesses) + ".txt";
    SetAllNodes(allNodes);
    SetSatNodes(satNodes);
    SetClients(clients);
    SetServers(servers);
}

StatisticsCollector::~StatisticsCollector()
{
    NS_LOG_FUNCTION(this);
}

void
StatisticsCollector::SetOutputFile(std::string filename)
{
    NS_LOG_FUNCTION(this << filename);
    // 将文件名中的LBBD替换为FlowTrace，并改存到 data-业务数 目录
    std::string algoForFile = (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
    m_outputFile = "Statistics_874/data-" + std::to_string(numBusinesses) + "/" + filename + "_system_" + std::to_string(m_systemId) + "_" + std::to_string(orbitNum) + "_" + std::to_string(orbitSat) + "_" + algoForFile + "_" + std::to_string(numBusinesses) + ".txt";
}

void
StatisticsCollector::SetBusinesses(std::vector<BusinessExt>* businesses)
{
    NS_LOG_FUNCTION(this);
    m_businesses = businesses;
}

void
StatisticsCollector::SetAllNodes(NodeContainer& allNodes)
{
    NS_LOG_FUNCTION(this);
    m_allNodes = allNodes;
}

void
StatisticsCollector::SetSatNodes(NodeContainer& satNodes)
{
    NS_LOG_FUNCTION(this);
    m_satNodes = satNodes;
    SetSatNetDevices();
}

void
StatisticsCollector::SetSatNetDevices()
{
    // std::cout << "开始设置卫星网络设备" << std::endl;
    m_SatNetDevices.clear();
    // std::cout << "开始遍历卫星节点" << std::endl;
    // std::cout << "satNodes.GetN(): " << m_satNodes.GetN() << std::endl;
    for (uint32_t i = 0; i < m_satNodes.GetN(); i++)
    {
        Ptr<Node> node = m_satNodes.Get(i);
        // std::cout << "node->GetId(): " << node->GetId() << std::endl;
        uint32_t numDevices = node->GetNDevices();
        // std::cout << "numDevices: " << numDevices << std::endl;
        for (uint32_t j = 0; j < numDevices; j++)
        {
            Ptr<NetDevice> netDevice = node->GetDevice(j);
            if (netDevice != nullptr) // 要求NetDevice存在
            {
                m_SatNetDevices.push_back(std::make_pair(node->GetId(), netDevice));
                Ptr<GSLNetDevice> gslNetDevice = DynamicCast<GSLNetDevice>(netDevice);
                Ptr<PointToPointNetDevice> p2pNetDevice = DynamicCast<PointToPointNetDevice>(netDevice);
                if (gslNetDevice != nullptr)
                    m_GSLNetDevices_Sat.push_back(std::make_pair(node->GetId(), gslNetDevice));
                if (p2pNetDevice != nullptr)
                {
                    //  std::cout << "Node ID: " << node->GetId()
                    //           << " P2PNetDevice: " << p2pNetDevice->GetIfIndex() << std::endl;
                    m_PointToPointNetDevices_Sat.push_back(std::make_pair(node->GetId(), p2pNetDevice));
                }
            }
        }
    }
}

void
StatisticsCollector::SetClients(ApplicationContainer& clients)
{
    m_clients.clear();
    for (uint32_t i = 0; i < clients.GetN(); i++)
    {
        Ptr<Application> app = clients.Get(i);
        Ptr<MyUdpClient> client = DynamicCast<MyUdpClient>(app);
        if(client != nullptr)
        {
            m_clients[client->GetFlowId()].push_back(client);
        }
    }
}

std::vector<Ptr<MyUdpClient>>
StatisticsCollector::GetClient(uint32_t flowId)
{
    if (m_clients.find(flowId) != m_clients.end())
        return m_clients.at(flowId);
    else
        return std::vector<Ptr<MyUdpClient>>();
}

void
StatisticsCollector::SetServers(ApplicationContainer& servers)
{
    m_serversContainer = servers;
    RefreshServers();
}

void
StatisticsCollector::RefreshServers()
{
    m_servers.clear();
    for (uint32_t i = 0; i < m_serversContainer.GetN(); i++)
    {
        Ptr<Application> app = m_serversContainer.Get(i);
        Ptr<MyUdpServer> server = DynamicCast<MyUdpServer>(app);
        // if(server == nullptr)
        // {
        //     NS_LOG_ERROR("StatisticsCollector::SetServers: server is nullptr");
        //     continue;
        // }
        std::vector<uint32_t> flowIds = server->GetFlowIds();
        for (uint32_t flowId : flowIds)
        {
            m_servers[flowId] = server;
        }
    }
}

Ptr<MyUdpServer>
StatisticsCollector::GetServer(uint32_t flowId)
{
    if (m_servers.find(flowId) != m_servers.end())
        return m_servers.at(flowId);
    else
        return nullptr;
}

void
StatisticsCollector::CollectAndOutputStatistics()
{
    NS_LOG_FUNCTION(this);
    // std::cout << "开始refresh" << std::endl;
    RefreshServers();
    // std::cout <<"结束refresh" << std::endl;
    std::ofstream file(m_outputFile, std::ios::app);
    if (!file.is_open())
    {
        NS_LOG_ERROR("Failed to open output file: " << m_outputFile);
        return;
    }
    // std::cout << "开始输出" << std::endl;
    file << "Time: " << Simulator::Now().GetMilliSeconds() << "ms" << std::endl;
    // std::cout << "开始输出clients" << std::endl;
    file << "--------------------------------Clients--------------------------------" << std::endl;
    for(auto& client_pair : m_clients)
    {
        // std::cout << "Flow ID: " << client_pair.first << std::endl;
        file << "Flow ID: " << client_pair.first << std::endl;
        for(auto& client : client_pair.second)
        {
            // std::cout << "start?" << std::endl;
            // std::cout << "Client in Node: " << client->GetNode()->GetId() << std::endl;
            // file << "Client in Node: " << client->GetNode()->GetId() << std::endl;
            // std::cout << "Sent Packets: " << client->GetSent() << std::endl;
            file << "Sent Packets: " << client->GetSent() << std::endl;
        }
        file << std::endl;
        // file << "Sent Bytes: " << client_pair.second->GetTotalTx() << std::endl;
    }
    file << "--------------------------------Servers--------------------------------" << std::endl;
    for (const auto& server_pair : m_servers)
    {
        uint32_t flowID = server_pair.first;
        file << "Flow ID: " << flowID << std::endl;
        file << "Received Packets: " << server_pair.second->GetReceivedByFlowId(flowID) << std::endl;
        file << "Lost Packets: " << server_pair.second->GetLostByFlowId(flowID) << std::endl << std::endl;
        // file << "Received Bytes: " << server_pair.second->GetTotalRxByFlowId(flowID) << std::endl;
    }
    file << "-----------------------------SatNetDevices-----------------------------" << std::endl;
    file << "               --------------GSLNetDevices--------------               " << std::endl;
    for (const auto& gslNetDevice : m_GSLNetDevices_Sat)
    {
        file << "Node ID: " << gslNetDevice.first << std::endl;
        file << "GSLNetDevice: " << gslNetDevice.second->GetIfIndex() << std::endl;
        file << "Txcount: " << gslNetDevice.second->txcount << std::endl;
        file << "Rxcount: " << gslNetDevice.second->rxcount << std::endl << std::endl;
    }
    file << "               --------------P2PNetDevices--------------              " << std::endl;
    for (const auto& p2pNetDevice : m_PointToPointNetDevices_Sat)
    {
        file << "Node ID: " << p2pNetDevice.first << std::endl;
        file << "P2PNetDevice: " << p2pNetDevice.second->GetIfIndex() << std::endl;
        file << "Txcount: " << p2pNetDevice.second->m_txcount << std::endl;
        file << "Rxcount: " << p2pNetDevice.second->m_rxcount << std::endl << std::endl;
    }
    file << "----------------------------------------------------------------" << std::endl;
    file << "----------------------------------------------------------------" << std::endl << std::endl << std::endl;
    file.close();
}

void
StatisticsCollector::CollectAndOutputStatistics_NoneZero()
{
    NS_LOG_FUNCTION(this);
    RefreshServers();
    std::ofstream file(m_outputFile, std::ios::app);
    if (!file.is_open())
    {
        NS_LOG_ERROR("Failed to open output file: " << m_outputFile);
        return;
    }
    file << "Time: " << Simulator::Now().GetMilliSeconds() << "ms" << std::endl;
    file << "--------------------------------Clients--------------------------------" << std::endl;
    for(auto& client_pair : m_clients)
    {
        file << "Flow ID: " << client_pair.first << std::endl;
        for(auto& client : client_pair.second)
        {
            if(client->GetSent() != 0)
                file << "Sent Packets: " << client->GetSent() << std::endl;
        }
        file << std::endl;
    }
    file << "--------------------------------Servers--------------------------------" << std::endl;
    for (const auto& server_pair : m_servers)
    {
        uint32_t flowID = server_pair.first;
        if (server_pair.second->GetReceivedByFlowId(flowID) != 0 ||
            server_pair.second->GetLostByFlowId(flowID) != 0)
        {
            file << "Flow ID: " << flowID << std::endl;
            file << "Received Packets: " << server_pair.second->GetReceivedByFlowId(flowID)
                 << std::endl;
            file << "Lost Packets: " << server_pair.second->GetLostByFlowId(flowID) << std::endl
                 << std::endl;
        }
    }
    file << "-----------------------------SatNetDevices-----------------------------" << std::endl;
    file << "               --------------GSLNetDevices--------------               " << std::endl;
    for (const auto& gslNetDevice : m_GSLNetDevices_Sat)
    {
        if (gslNetDevice.second->txcount != 0 || gslNetDevice.second->rxcount != 0)
        {
            file << "Node ID: " << gslNetDevice.first << std::endl;
            file << "GSLNetDevice: " << gslNetDevice.second->GetIfIndex() << std::endl;
            file << "Txcount: " << gslNetDevice.second->txcount << std::endl;
            file << "Rxcount: " << gslNetDevice.second->rxcount << std::endl << std::endl;
        }
    }
    file << "               --------------P2PNetDevices--------------              " << std::endl;
    for (const auto& p2pNetDevice : m_PointToPointNetDevices_Sat)
    {
        if (p2pNetDevice.second->m_txcount != 0 || p2pNetDevice.second->m_rxcount != 0)
        {
            file << "Node ID: " << p2pNetDevice.first << std::endl;
            file << "P2PNetDevice: " << p2pNetDevice.second->GetIfIndex() << std::endl;
            file << "Txcount: " << p2pNetDevice.second->m_txcount << std::endl;
            file << "Rxcount: " << p2pNetDevice.second->m_rxcount << std::endl << std::endl;
        }
    }
    
    file<<"--------------------------------DropPacketCount--------------------------------"<<std::endl;
    for(uint32_t i = 0;i < businessCount;i++){
        file<<"Flow ID: "<<i<<" DropPacketCount: "<<m_droppacketcount->at(i)<<std::endl;
    }
    file<<"----------------------------------------------------------------"<<std::endl;
    file<<"----------------------------------------------------------------"<<std::endl<<std::endl<<std::endl;
    file.close();
}

void
StatisticsCollector::ClearStatistics()
{
    std::ofstream file(m_outputFile, std::ios::out);
    if (!file.is_open())
    {
        NS_LOG_ERROR("Failed to open output file: " << m_outputFile);
        return;
    }
    file.close();
}

} // namespace ns3