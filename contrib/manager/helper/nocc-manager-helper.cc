//
// Created by kuxia on 24-11-12.
//

#include "nocc-manager-helper.h"

#include "business-manager-helper.h"

#include "ns3/internet-stack-helper.h"
#include "ns3/loopback-net-device.h"
#include "ns3/mpi-interface.h"
#include "ns3/nrm-data-structs.h" // 引入 AcceptedBusinessesData
#include "ns3/satellite-network-module.h"

#include <fstream>
#include <filesystem>
#include <sstream>
#include <mpi.h>
#ifdef __unix__
#include <unistd.h>
#endif

namespace ns3
{
NS_LOG_COMPONENT_DEFINE("NoccManagerHelper"); // 定义日志组件

namespace
{
std::string
SerializeBusinesses(const std::unordered_map<int, std::vector<int>>& businesses)
{
    std::string serializedData;
    for (const auto& [businessId, path] : businesses)
    {
        serializedData += std::to_string(businessId) + ":";
        for (size_t i = 0; i < path.size(); ++i)
        {
            serializedData += std::to_string(path[i]);
            if (i < path.size() - 1)
            {
                serializedData += ",";
            }
        }
        serializedData += ";";
    }
    return serializedData;
}

void
DeserializeBusinesses(const std::string& serializedData,
                      std::unordered_map<int, std::vector<int>>& out)
{
    out.clear();
    size_t pos = 0;
    while (pos < serializedData.length())
    {
        size_t colonPos = serializedData.find(':', pos);
        if (colonPos == std::string::npos)
        {
            break;
        }

        int businessId = std::stoi(serializedData.substr(pos, colonPos - pos));

        size_t semicolonPos = serializedData.find(';', colonPos);
        if (semicolonPos == std::string::npos)
        {
            break;
        }

        std::string pathStr = serializedData.substr(colonPos + 1, semicolonPos - colonPos - 1);
        std::vector<int> path;

        size_t pathPos = 0;
        while (pathPos < pathStr.length())
        {
            size_t commaPos = pathStr.find(',', pathPos);
            if (commaPos == std::string::npos)
            {
                path.push_back(std::stoi(pathStr.substr(pathPos)));
                break;
            }
            path.push_back(std::stoi(pathStr.substr(pathPos, commaPos - pathPos)));
            pathPos = commaPos + 1;
        }

        out[businessId] = path;
        pos = semicolonPos + 1;
    }
}
} // namespace

NetDeviceContainer
NoccManagerHelper::InitializeSwitch(NetDeviceContainer gsl,
                                    NetDeviceContainer isl,
                                    NetDeviceContainer gn,
                                    NodeContainer satellite,
                                    NodeContainer user,
                                    NodeContainer gateway,
                                    NodeContainer nocc)
{
    // auto Allflowtables = InitializeFlowtable(satellite,user,gateway,nocc);
    InitializeTimeSlotTable(user, 0);
    NodeContainer all_nodes;
    all_nodes.Add(satellite);
    all_nodes.Add(user);
    all_nodes.Add(gateway);
    all_nodes.Add(nocc);
    std::vector<std::vector<std::string>> Allflowtables;
    for (uint32_t i = 0; i < all_nodes.GetN(); i++)
    {
        Allflowtables.push_back(std::vector<std::string>());
    }
    uint32_t nsat = satellite.GetN();
    // 卫星
    for (uint32_t i = 0; i < nsat; i++)
    {
        satelliteHelper satHelper;
        NetDeviceContainer satellitePorts;
        int ndevice = satellite.Get(i)->GetNDevices();
        for (int j = 0; j < ndevice; j++)
        {
            Ptr<NetDevice> device = satellite.Get(i)->GetDevice(j);
            auto loop = DynamicCast<LoopbackNetDevice>(device);
            if (loop == nullptr)//过滤掉用于节点内部通信的环回设备
            {
                satellitePorts.Add(device);
            }
        }
        m_switches.Add(satHelper.Install(satellite.Get(i),
                                         satellitePorts,
                                         Allflowtables[i],
                                         m_ip2mac,
                                         &m_droppacketcount));
    }
    // 用户、信关站、NOCC
    for (uint32_t i = nsat; i < all_nodes.GetN(); i++)//除了卫星之外的节点
    {
        groundHelper gndHelper;
        NetDeviceContainer groundPorts;
        uint32_t ndevice = all_nodes.Get(i)->GetNDevices();
        for (uint32_t j = 0; j < ndevice; j++)
        {
            Ptr<NetDevice> device = all_nodes.Get(i)->GetDevice(j);
            auto loop = DynamicCast<LoopbackNetDevice>(device);
            if (loop == nullptr)
            {
                groundPorts.Add(device);
            }
        }
        m_switches.Add(gndHelper.Install(all_nodes.Get(i),
                                         groundPorts,
                                         Allflowtables[i],
                                         all_nodes,
                                         m_ip2mac));
    }
    return m_switches;
}

void
NoccManagerHelper::SetRoutingProtocol(NodeContainer satellite,
                                      NodeContainer user,
                                      NodeContainer gateway,
                                      NodeContainer nocc)
{
    for (uint32_t i = 0; i < satellite.GetN(); ++i)
    {
        Ptr<Ipv4> ipv4 = satellite.Get(i)->GetObject<Ipv4>();
        //        std::cout << "Node " << i << " has IPv4 address: " << ipv4->GetAddress(1,
        //        0).GetLocal() << std::endl;
        if (ipv4)
        {
            // 进一步检查 IPv4 接口
            //            for (uint32_t j = 0; j < ipv4->GetNInterfaces(); ++j) {
            //                std::cout << "Node " << i << ", Interface " << j << " has address: "
            //                    << ipv4->GetAddress(j, 0).GetLocal() << " / "
            //                    << ipv4->GetAddress(j, 0).GetMask() << std::endl;
            //                    }
            Ptr<MyRoutingProtocol> myRouting = CreateObject<MyRoutingProtocol>();
            ipv4->SetRoutingProtocol(myRouting);
        }
    }
    // 为所有地面站和卫星节点的 IPv4 对象设置自定义路由协议
    for (uint32_t i = 0; i < user.GetN(); ++i)
    {
        Ptr<Ipv4> ipv4 = user.Get(i)->GetObject<Ipv4>();
        //        std::cout << "Node " << i << " has IPv4 address: " << ipv4->GetAddress(1,
        //        0).GetLocal() << std::endl;
        if (ipv4)
        {
            // 进一步检查 IPv4 接口
            //            for (uint32_t j = 0; j < ipv4->GetNInterfaces(); ++j) {
            //                std::cout << "Node " << i << ", Interface " << j << " has address: "
            //                          << ipv4->GetAddress(j, 0).GetLocal() << " / "
            //                          << ipv4->GetAddress(j, 0).GetMask() << std::endl;
            //            }
            // 创建并设置你的路由协议实例
            Ptr<MyRoutingProtocol> myRouting = CreateObject<MyRoutingProtocol>();
            ipv4->SetRoutingProtocol(myRouting);
        }
    }
    for (uint32_t i = 0; i < gateway.GetN(); ++i)
    {
        Ptr<Ipv4> ipv4 = gateway.Get(i)->GetObject<Ipv4>();
        if (ipv4)
        {
            Ptr<MyRoutingProtocol> myRouting = CreateObject<MyRoutingProtocol>();
            ipv4->SetRoutingProtocol(myRouting);
        }
    }
    for (uint32_t i = 0; i < nocc.GetN(); ++i)
    {
        Ptr<Ipv4> ipv4 = nocc.Get(i)->GetObject<Ipv4>();
        if (ipv4)
        {
            Ptr<MyRoutingProtocol> myRouting = CreateObject<MyRoutingProtocol>();
            ipv4->SetRoutingProtocol(myRouting);
        }
    }
}

std::vector<std::vector<std::string>>
NoccManagerHelper::InitializeFlowtable(NodeContainer satellite,
                                       NodeContainer user,
                                       NodeContainer gateway,
                                       NodeContainer nocc)
{
    NodeContainer all_nodes;
    all_nodes.Add(satellite);
    all_nodes.Add(user);
    all_nodes.Add(gateway);
    all_nodes.Add(nocc);
    Graph G = GenerateGraph(satellite, user, gateway, nocc, m_nplane, m_nsat_plane, m_phase_factor);
    SetUserToSatelliteMap(G.GetUserToSatelliteMap());
    // m_calculator.SetportMaps(m_portMaps);
    auto Allflowtables =
        m_calculator.CalculateFlowTablePackets(G, all_nodes, m_nsat_plane, m_nplane, m_total_users);
    return Allflowtables;
}

void
NoccManagerHelper::GenerateFlowApp(NodeContainer satellite,
                                   NodeContainer user,
                                   NodeContainer gateway,
                                   NodeContainer nocc)
{
}

void
NoccManagerHelper::GenerateTimeSlotTable(int start_time)
{
    m_timeslottable = m_calculator.CalculateTimeslotTable(start_time,
                                                          m_slot_duration,
                                                          m_timeslot_duration,
                                                          m_total_users);
}

std::vector<std::vector<int>>
NoccManagerHelper::GetTimeSlotTable()
{
    return m_timeslottable;
}

void
NoccManagerHelper::SendDataToNRM(NodeContainer satellite,
                                 NodeContainer user,
                                 NodeContainer gateway,
                                 NodeContainer nocc,
                                 const std::vector<Business>& businesses,
                                 int T)
{
    NodeContainer all_nodes;
    all_nodes.Add(satellite);
    all_nodes.Add(user);
    all_nodes.Add(gateway);
    all_nodes.Add(nocc);
    Graph G = GenerateGraph(satellite, user, gateway, nocc, m_nplane, m_nsat_plane, m_phase_factor);
    m_UserToSatelliteMap = G.GetUserToSatelliteMap();

    // 初始化 NrmInputData
    NrmInputData inputData;

    // 获取用户和卫星的连接关系
    for (const auto& [userId, satelliteId] : m_UserToSatelliteMap)
    {
        UserConnection userConn = {userId, satelliteId, 0.0, 0.0};
        inputData.Resources.UserConnections[userId] = userConn;
    }

    // 构造 Links 和 Graph
    int linkId = 0;
    nlohmann::json graphJson;
    for (int i = 0; i < G.satGraphSize(); ++i)
    {
        auto neighbors = G.getSatNeighbors(i);
        if (!neighbors.empty())
        {
            std::vector<nlohmann::json> formattedNeighbors;
            for (const auto& neighbor : neighbors)
            {
                formattedNeighbors.push_back(
                    {{"Neighbor", neighbor.first}, {"Weight", neighbor.second}});
            }
            graphJson[std::to_string(i)] = formattedNeighbors;

            for (const auto& neighbor : neighbors)
            {
                int connectedFrom = i;
                int connectedTo = neighbor.first;
                double weight = neighbor.second;

                double totalBandwidth = 0.0;
                if (connectedFrom < satellite.GetN() && connectedTo < satellite.GetN())//卫星与卫星之间的链路
                {
                    totalBandwidth = 10.0 * 1000.0; // 10 Gbps
                }
                else if ((connectedFrom < satellite.GetN() && connectedTo >= satellite.GetN()) ||
                         (connectedTo < satellite.GetN() && connectedFrom >= satellite.GetN()))//卫星与地面站之间的链路
                {
                    totalBandwidth = 2.5 * 1000.0; // 2.5 Gbps
                }

                NetworkLink link = {linkId++,
                                    connectedFrom,
                                    connectedTo,
                                    totalBandwidth,
                                    totalBandwidth};

                inputData.Resources.Links[link.LinkID] = link;
            }
        }
    }

    // === JSON 手动构造，确保是 map 格式 ===
    nlohmann::json jsonData;

    // Links
    nlohmann::json linksJson;
    for (const auto& [linkId, link] : inputData.Resources.Links)
    {
        linksJson[std::to_string(linkId)] = link;
    }
    jsonData["Resources"]["Links"] = linksJson;

    // UserConnections
    nlohmann::json userConnJson;
    for (const auto& [userId, conn] : inputData.Resources.UserConnections)
    {
        userConnJson[std::to_string(userId)] = conn;
    }
    jsonData["Resources"]["UserConnections"] = userConnJson;

    // Graph
    jsonData["Resources"]["Graph"] = graphJson;

    // Businesses
    if (!m_allBusinessesExt.empty())
    {
        // 序列化BusinessExt
        nlohmann::json businessesJson = nlohmann::json::array();
        for (const auto& [id, b] : m_allBusinessesExt)
        {
            businessesJson.push_back({{"BusinessID", b.BusinessID},
                                      {"SourceUserID", b.SourceUserID},
                                      {"DestinationUserID", b.DestinationUserID},
                                      {"RequiredBandwidth", b.RequiredBandwidth},
                                      {"Weight", b.Weight},
                                      {"UplinkRatio", b.UplinkRatio},
                                      {"DownlinkRatio", b.DownlinkRatio},
                                      {"Type", b.Type},
                                      {"MajorType", b.MajorType},
                                      {"QoSLevel", b.QoSLevel},
                                      {"Subtype", b.Subtype},
                                      {"PairID", b.PairID}});
        }
        jsonData["Businesses"] = businessesJson;
    }
    else
    {
        // 兼容老接口
        jsonData["Businesses"] = businesses;
    }

    // === 序列化输出 ===
    std::string jsonString = jsonData.dump(4);
    // std::cout << "Serialized JSON: " << jsonString << std::endl;

    // 配置客户端
    uint16_t ns3ClientPort = 9090;
    std::string goServerIp = "127.0.0.1";

    NrmTcpClient nrmClient;

    std::cout << "正在向 NRM 服务器发送 JSON 数据..." << std::endl;
    NS_LOG_INFO("尝试连接到 NRM 服务器，地址为 " << goServerIp << ":" << ns3ClientPort);
    if (nrmClient.Connect(goServerIp, ns3ClientPort))
    {
        if (nrmClient.SendJson(jsonString))
        {
            NS_LOG_INFO("已成功将 NrmInputData JSON 发送到 NRM 服务器。");
        }
        else
        {
            NS_LOG_WARN("向 NRM 服务器发送 JSON 数据失败。");
        }

        Simulator::Schedule(Seconds(3.0), [&]() {
            NS_LOG_INFO("正在关闭与 NRM 服务器的客户端连接。");
            nrmClient.Close();
        });
    }
    else
    {
        NS_LOG_WARN("无法连接到 NRM 服务器。");
    }
}

void
NoccManagerHelper::ReceiveDataFromNRM(NodeContainer& nocc,
                                      uint16_t port,
                                      double startTime,
                                      double stopTime)
{
    Ptr<Node> serverNode = nocc.Get(0); // 使用真实 NOCC 节点

    // 创建并配置系统级 socket 的 NS3 服务器
    Ptr<NrmTcpServer> nrmServer = CreateObject<NrmTcpServer>();
    nrmServer->SetPort(port);
    nrmServer->SetStartTime(Seconds(startTime));
    nrmServer->SetStopTime(Seconds(stopTime));

    // 设置回调函数，接收解析后的数据
    nrmServer->SetDataReceivedCallback(
        MakeCallback(&NoccManagerHelper::UpdateAcceptedBusinesses, this));

    // 将服务器应用挂载到节点上
    serverNode->AddApplication(nrmServer);

    NS_LOG_INFO("NrmTcpServer 已初始化并正在监听端口 " << port);
}

void
NoccManagerHelper::UpdateSignaling(NodeContainer satellite,
                                   NodeContainer user,
                                   NodeContainer gateway,
                                   NodeContainer nocc,
                                   int T)
{
    NodeContainer all_nodes;
    all_nodes.Add(satellite);
    all_nodes.Add(user);
    all_nodes.Add(gateway);
    all_nodes.Add(nocc);
    Graph G = GenerateGraph(satellite, user, gateway, nocc, m_nplane, m_nsat_plane, m_phase_factor);
    std::unordered_map<int, int> temp_UserToSatelliteMap = G.GetUserToSatelliteMap();
    // 对比 m_UserToSatelliteMap 和 temp_UserToSatelliteMap
    for (const auto& [userId, newSatelliteId] : temp_UserToSatelliteMap)
    {
        // // 打印调试信息
        // std::cout << "User " << userId << " newSatelliteId: " << newSatelliteId << std::endl;
        auto it = m_UserToSatelliteMap.find(userId);
        if (it != m_UserToSatelliteMap.end() && it->second != newSatelliteId)
        {
            // // 打印调试信息
            // std::cout << "User " << userId << " changed from Satellite " << it->second << " to
            // Satellite " << newSatelliteId << std::endl; 用户连接的卫星发生变化
            Ptr<Node> userNode = user.Get(userId);
            if (userNode)
            {
                uint32_t systemId = satellite.Get(newSatelliteId)->GetSystemId();
                userNode->SetAttribute("SystemId", UintegerValue(systemId));
            }
        }
    }
    // 更新 m_UserToSatelliteMap
    m_UserToSatelliteMap = temp_UserToSatelliteMap;
    auto Allflowtables =
        m_calculator.CalculateFlowTablePackets(G, all_nodes, m_nsat_plane, m_nplane, m_total_users);
    UpdateTimeSlotTable(user, Simulator::Now().GetSeconds());
    // 更新信令、发送信令
    // 使用 GenerateFlowApp()、GenerateTimeSlotTable()
    // std::cout << m_switches.GetN() << std::endl;
    for (uint32_t i = 0; i < m_switches.GetN(); i++)
    {
        if (i < satellite.GetN())
        {
            auto switch_dev = DynamicCast<satelliteNetDevice>(m_switches.Get(i));
            switch_dev->SetFlowTable(Allflowtables[i]);
        }
        else
        {
            auto switch_dev = DynamicCast<groundNetDevice>(m_switches.Get(i));
            switch_dev->SetFlowTable(Allflowtables[i]);
        }
    }
    //    Simulator::Schedule(Seconds(20),
    //                        MakeCallback(&NoccManagerHelper::UpdateSignaling, this, satellite,
    //                        user, gateway, nocc));
    Simulator::Schedule(Seconds(T),
                        &NoccManagerHelper::UpdateSignaling,
                        this,
                        satellite,
                        user,
                        gateway,
                        nocc,
                        T);
    std::cout << "Update Signaling" << std::endl;
}

void
NoccManagerHelper::SetMembers(int nplane,
                              int nsat_plane,
                              int phase_factor,
                              std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac,
                              int slot_duration,
                              int timeslot_duration)//设置轨道面数、面内卫星数、相位因子、IP地址到MAC地址的映射、时隙长度、时隙时间长度
{
    m_nplane = nplane;
    m_nsat_plane = nsat_plane;
    m_phase_factor = phase_factor;
    m_ip2mac = ip2mac;
    m_slot_duration = slot_duration;
    m_timeslot_duration = timeslot_duration;
}

void
NoccManagerHelper::SetMembers(std::vector<ConstellationConfig> constellations,
                              std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac,
                              int slot_duration,
                              int timeslot_duration)//设置星座配置、IP地址到MAC地址的映射、时隙长度、时隙时间长度
{
    m_constellations = constellations;
    m_ip2mac = ip2mac;
    m_slot_duration = slot_duration;
    m_timeslot_duration = timeslot_duration;
}

void
NoccManagerHelper::SetNumbers(int total_satellites, int total_users)
{
    m_total_satellites = total_satellites;
    m_total_users = total_users;
}

void
NoccManagerHelper::Setnplane(int nplane)
{
    m_nplane = nplane;
}

void
NoccManagerHelper::Setnsatplane(int nsat_plane)
{
    m_nsat_plane = nsat_plane;
}

void
NoccManagerHelper::SetIp2Mac(std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac)
{
    m_ip2mac = ip2mac;
}

void
NoccManagerHelper::InitializeTimeSlotTable(NodeContainer user, int start)
{
    //    Ptr<GSLNetDevice> gslNetDevice = DynamicCast<GSLNetDevice>(user.Get(0)->GetDevice(1));
    //    auto
    this->GenerateTimeSlotTable(start);
    for (uint32_t i = 0; i < user.GetN(); ++i)//遍历所有用户节点
    {
        Ptr<TimeSlotTable> timeSlotTable = CreateObject<TimeSlotTable>();//创建时隙表对象
        timeSlotTable->SetAttribute(m_timeslottable[i], m_slot_duration, m_timeslot_duration);
        user.Get(i)->AggregateObject(timeSlotTable);//将时隙表聚合到用户节点上
    }
}

void
NoccManagerHelper::UpdateTimeSlotTable(NodeContainer user, int start)
{
    this->GenerateTimeSlotTable(start);
    for (uint32_t i = 0; i < user.GetN(); ++i)
    {
        Ptr<TimeSlotTable> timeSlotTable = user.Get(i)->GetObject<TimeSlotTable>();
        timeSlotTable->SetAttribute(m_timeslottable[i], m_slot_duration, m_timeslot_duration);
    }
}

std::unordered_map<int, int>
NoccManagerHelper::GetUserToSatelliteMap()
{
    return m_UserToSatelliteMap;
}

void
NoccManagerHelper::SetUserToSatelliteMap(std::unordered_map<int, int> UserToSatelliteMap)
{
    m_UserToSatelliteMap = UserToSatelliteMap;
}

std::vector<std::map<Direction, uint32_t>>*
NoccManagerHelper::GetportMaps()
{
    return m_portMaps;
}

void
NoccManagerHelper::SetportMaps(std::vector<std::map<Direction, uint32_t>>* portMaps)
{
    m_portMaps = portMaps;
}

void
NoccManagerHelper::SetNeighborPortMaps(
    std::vector<std::unordered_map<uint32_t, uint32_t>>* neighborPortMaps)
{
    m_neighborPortMaps = neighborPortMaps;
}

void
NoccManagerHelper::SetUseMultiConstellation(bool enable)
{
    m_useMultiConstellation = enable;
}

// 更新已接纳的业务及其路径
void
NoccManagerHelper::UpdateAcceptedBusinesses(AcceptedBusinessesData* data)
{
    m_acceptedBusinesses = data->businesses;
    NS_LOG_INFO("已更新接纳的业务，共有 " << m_acceptedBusinesses.size() << " 条记录。");
    std::cout << "接纳的业务数量: " << m_acceptedBusinesses.size()
              << " 时间: " << Simulator::Now().GetSeconds() << "s" << std::endl;

    // 更新流表
    UpdateFlowTableWithBusinessPaths(m_acceptedBusinesses);
    NS_LOG_INFO("流表已根据接纳的业务更新。");
}

void
NoccManagerHelper::UpdateFlowTableWithBusinessPaths(
    const std::unordered_map<int, std::vector<int>>& businessPaths)
{
    // 创建 Allflowtables，大小与 m_switches 一致
    std::vector<std::vector<std::string>> Allflowtables(m_switches.GetN());

    // 遍历所有业务流的路径信息
    for (const auto& [businessId, path] : businessPaths)
    {
        if (path.empty())
        {
            // NS_LOG_WARN("业务 ID " << businessId << " 的路径为空。");
            continue;
        }

        // 获取业务信息
        const Business& business = m_allBusinesses[businessId];//
        int sourceId = business.SourceUserID;
        int destinationId = business.DestinationUserID;

        // NS_LOG_INFO("正在处理业务 ID: " << businessId
        //             << "，源节点 ID: " << sourceId
        //             << "，目标节点 ID: " << destinationId);

        // 补充路径：用户到卫星
        if (business.Type == UserToGateway || business.Type == UserToUser)
        {
            int userId = sourceId;
            int firstNodeId = path.front(); // 路径的第一个节点

            Ipv4Address dst;
            Ipv4Address gw;

            // 设置 dst 和 gw
            if (destinationId < m_total_users)
            {
                // 终点是用户
                dst = m_allNodes.Get(destinationId + m_total_satellites)
                          ->GetObject<Ipv4>()
                          ->GetAddress(1, 0)
                          .GetLocal();
            }
            else
            {
                // 终点是信关站
                dst = m_allNodes.Get(destinationId)->GetObject<Ipv4>()->GetAddress(1, 0).GetLocal();
            }
            gw = m_allNodes.Get(firstNodeId)->GetObject<Ipv4>()->GetAddress(2, 0).GetLocal();

            // NS_LOG_INFO("用户到卫星路径: 目标地址=" << dst << "，网关地址=" << gw);

            // 构造流表条目
            std::ostringstream oss;
            oss << dst << "," << gw << ",0,forward,0," << firstNodeId << ","
                << businessId; // 添加 flowId
            Allflowtables[userId + m_total_satellites].push_back(oss.str());
        }

        // 遍历路径中的节点，更新流表
        for (size_t i = 0; i < path.size() - 1; ++i)
        {
            int currentNodeId = path[i];
            int nextNodeId = path[i + 1];

            // 判断输出端口号
            int outputPort = -1;
            if (currentNodeId > 7)
            {
                // 当前节点是信关站
                outputPort = 0; // 信关站的输出端口固定为 0
            }
            else if ((currentNodeId == 0 && nextNodeId == 7) ||
                     (currentNodeId == 7 && nextNodeId == 0))
            {
                // 特殊处理 0 和 7 的关系
                outputPort = (currentNodeId == 0) ? 6 : 7;
            }
            else if (nextNodeId > 7)
            {
                // 如果下一跳是信关站
                outputPort = 4; // 输出端口为 4
            }
            else
            {
                // 其他节点的左右关系
                outputPort = (currentNodeId > nextNodeId) ? 6 : 7;
            }

            // 设置 dst 和 gw
            Ipv4Address dst;
            Ipv4Address gw;

            if (nextNodeId < m_total_satellites)
            {
                // 从卫星到卫星
                int gwPort = (outputPort == 6) ? 7 : 6; // 反向端口号
                gw = m_allNodes.Get(nextNodeId)
                         ->GetObject<Ipv4>()
                         ->GetAddress(gwPort + 1, 0)
                         .GetLocal();
            }
            else if (currentNodeId < m_total_satellites)
            {
                // 从卫星到信关站
                gw = m_allNodes.Get(nextNodeId)->GetObject<Ipv4>()->GetAddress(1, 0).GetLocal();
            }
            else if (currentNodeId >= m_total_satellites && nextNodeId < m_total_satellites)
            {
                // 从信关站到卫星
                gw = m_allNodes.Get(nextNodeId)->GetObject<Ipv4>()->GetAddress(3, 0).GetLocal();
            }

            if (destinationId < m_total_users)
            {
                // 终点是卫星
                dst = m_allNodes.Get(destinationId + m_total_satellites)
                          ->GetObject<Ipv4>()
                          ->GetAddress(1, 0)
                          .GetLocal();
            }
            else
            {
                // 终点是信关站
                dst = m_allNodes.Get(destinationId)->GetObject<Ipv4>()->GetAddress(1, 0).GetLocal();
            }
            // NS_LOG_INFO("路径: 当前节点 ID=" << currentNodeId
            //             << "，下一跳节点 ID=" << nextNodeId
            //             << "，目标地址=" << dst
            //             << "，网关地址=" << gw
            //             << "，输出端口=" << outputPort);

            // 构造流表条目
            std::ostringstream oss;
            oss << dst << "," << gw << ",0,forward," << outputPort << "," << nextNodeId << ","
                << businessId; // 添加 flowId
            Allflowtables[currentNodeId].push_back(oss.str());
        }

        // 补充路径：卫星到用户
        if (business.Type == UserToUser || business.Type == GatewayToUser)
        {
            int lastNodeId = path.back();                        // 路径的最后一个节点
            int userNodeId = destinationId + m_total_satellites; // 用户节点的索引

            // 设置 dst 和 gw
            Ipv4Address dst =
                m_allNodes.Get(userNodeId)->GetObject<Ipv4>()->GetAddress(1, 0).GetLocal();
            Ipv4Address gw =
                m_allNodes.Get(userNodeId)->GetObject<Ipv4>()->GetAddress(1, 0).GetLocal();

            // NS_LOG_INFO("卫星到用户路径: 最后节点 ID=" << lastNodeId
            //              << "，用户节点 ID=" << userNodeId
            //              << "，目标地址=" << dst
            //              << "，网关地址=" << gw);

            // 构造流表条目
            std::ostringstream oss;
            oss << dst << "," << gw << ",0,forward,0," << userNodeId << ","
                << businessId; // 添加 flowId
            Allflowtables[lastNodeId].push_back(oss.str());
        }
    }

    // 更新每个节点的流表
    for (uint32_t i = 0; i < m_switches.GetN(); i++)
    {
        if (i < m_total_satellites)
        {
            auto switch_dev = DynamicCast<satelliteNetDevice>(m_switches.Get(i));
            if (switch_dev)
            {
                switch_dev->SetFlowTable(Allflowtables[i]);
            }
        }
        else
        {
            auto switch_dev = DynamicCast<groundNetDevice>(m_switches.Get(i));
            if (switch_dev)
            {
                switch_dev->SetFlowTable(Allflowtables[i]);
            }
        }
    }

    NS_LOG_INFO("流表已根据业务路径更新。");
}

// 获取已接纳的业务及其路径
const std::unordered_map<int, std::vector<int>>&
NoccManagerHelper::GetAcceptedBusinesses() const
{
    return m_acceptedBusinesses;
}

// 设置所有业务信息
void
NoccManagerHelper::SetAllBusinesses(const std::vector<Business>& businesses)
{
    m_allBusinesses.clear();
    for (const auto& business : businesses)
    {
        m_allBusinesses[business.BusinessID] = business;
    }
}

void
NoccManagerHelper::SetAllBusinesses(const std::vector<BusinessExt>& businessesExt)
{
    m_allBusinessesExt.clear();
    for (const auto& business : businessesExt)
    {
        m_allBusinessesExt[business.BusinessID] = business;
    }
}

const std::unordered_map<int, BusinessExt>&
NoccManagerHelper::GetAllBusinessesExt() const
{
    return m_allBusinessesExt;
}

// 设置 m_allNodes
void
NoccManagerHelper::SetAllNodes(const NodeContainer& allNodes)
{
    m_allNodes = allNodes;
}

// 获取 m_allNodes
NodeContainer
NoccManagerHelper::GetAllNodes() const
{
    return m_allNodes;
}

void
NoccManagerHelper::SendToPython(AlgorithmInputData inputData,
                                const std::string& goServerIp,
                                uint16_t ns3ClientPort)
{
    std::string jsonData = nlohmann::json(inputData).dump(4);
    std::cout << "正在向 Python 服务器发送 JSON 数据..." << std::endl;
    std::cout << "尝试连接到 Python 服务器，地址为 " << goServerIp << ":" << ns3ClientPort
              << std::endl;

    // 记录到交互文件
    if (!m_interactionOutputFile.empty()) {
        std::ofstream out(m_interactionOutputFile, std::ios::app);
        if (out.is_open()) {
            out << "发送WL算法数据到Python服务器" << std::endl;
            out << "业务数量: " << inputData.Businesses.size() << std::endl;
            out << "图节点数量: " << inputData.Graph.size() << std::endl;
            
            // 记录详细的业务信息
            out << "业务详细信息:" << std::endl;
            for (const auto& business : inputData.Businesses) {
                out << "  业务ID: " << business.BusinessID 
                    << ", 源节点: " << business.SourceUserID 
                    << ", 目标节点: " << business.DestinationUserID << std::endl;
            }
            
            // 记录图结构信息（仅记录节点数量，不输出详细连接）
            out << "图结构信息: 节点数量=" << inputData.Graph.size() << std::endl;
            out.close();
        }
    }

    auto PythonClient = std::make_shared<NrmTcpClient>();
    if (PythonClient->Connect(goServerIp, ns3ClientPort))
    {
        if (PythonClient->SendJson(jsonData))
        {
            std::cout << "已成功将 InputData JSON 发送到 Python 服务器。" << std::endl;
            // 记录成功信息
            if (!m_interactionOutputFile.empty()) {
                std::ofstream out(m_interactionOutputFile, std::ios::app);
                if (out.is_open()) {
                    out << "WL算法数据发送成功" << std::endl;
                    out.close();
                }
            }
        }
        else
        {
            std::cout << "向 Python 服务器发送 JSON 数据失败。" << std::endl;
            // 记录失败信息
            if (!m_interactionOutputFile.empty()) {
                std::ofstream out(m_interactionOutputFile, std::ios::app);
                if (out.is_open()) {
                    out << "WL算法数据发送失败" << std::endl;
                    out.close();
                }
            }
        }
        Simulator::Schedule(Seconds(3.0), [PythonClient]() {
            std::cout << "正在关闭与 Python 服务器的客户端连接。" << std::endl;
            PythonClient->Close();
        });
    }
    else
    {
        std::cout << "无法连接到 Python 服务器。" << std::endl;
        // 记录连接失败信息
        if (!m_interactionOutputFile.empty()) {
            std::ofstream out(m_interactionOutputFile, std::ios::app);
            if (out.is_open()) {
                out << "无法连接到Python服务器(WL)" << std::endl;
                out.close();
            }
        }
    }
}

void
NoccManagerHelper::ReceiveFromPython(uint16_t ns3ServerPort, double startTime, double stopTime)
{
    m_useMultiConstellation = false;
    // 创建 TCP Server 节点与应用
    Ptr<Node> serverNode = CreateObject<Node>();
    InternetStackHelper internet;
    internet.Install(serverNode);
    Ptr<NrmTcpServer> PythonServer = CreateObject<NrmTcpServer>();
    PythonServer->SetPort(ns3ServerPort);
    PythonServer->SetDataReceivedCallback(
        MakeCallback(&NoccManagerHelper::HandleReceivedBusinesses, this));
    serverNode->AddApplication(PythonServer);
    PythonServer->SetStartTime(Seconds(startTime));
    PythonServer->SetStopTime(Seconds(stopTime));
}

void
NoccManagerHelper::ReceiveFromPythonMultiConstellation(uint16_t ns3ServerPort,
                                                       double startTime,
                                                       double stopTime)
{
    m_useMultiConstellation = true;
    Ptr<Node> serverNode = CreateObject<Node>();
    InternetStackHelper internet;
    internet.Install(serverNode);
    Ptr<NrmTcpServer> PythonServer = CreateObject<NrmTcpServer>();
    PythonServer->SetPort(ns3ServerPort);
    PythonServer->SetDataReceivedCallback(
        MakeCallback(&NoccManagerHelper::HandleReceivedBusinessesMultiConstellation, this));
    serverNode->AddApplication(PythonServer);
    PythonServer->SetStartTime(Seconds(startTime));
    PythonServer->SetStopTime(Seconds(stopTime));
}

void
NoccManagerHelper::HandleReceivedBusinesses(AcceptedBusinessesData* data)
{
    if (!data)
    {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(m_dataMutex);
        m_pendingBusinesses = data->businesses;
        m_dataReceivedFlag = true;
    }
    m_dataReceived.notify_one();
}

void
NoccManagerHelper::HandleReceivedBusinessesMultiConstellation(AcceptedBusinessesData* data)
{
    if (!data)
    {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(m_dataMutex);
        m_pendingBusinesses = data->businesses;
        m_dataReceivedFlag = true;
    }
    m_dataReceived.notify_one();
}

void
NoccManagerHelper::ProcessReceivedBusinesses(
    const std::unordered_map<int, std::vector<int>>& businesses)
{
    // // 记录算法输出信息
    if (!m_interactionOutputFile.empty())
    {
        std::ofstream out(m_interactionOutputFile, std::ios::app);
        if (out.is_open())
        {
            out << "接收到算法输出数据" << std::endl;
            out << "接受业务数量: " << businesses.size() << std::endl;
            out << "算法处理时间: " << Simulator::Now().GetSeconds() << "秒" << std::endl;

            out << "业务路径详细信息:" << std::endl;
            for (const auto& [businessId, path] : businesses)
            {
                out << "  业务ID: " << businessId << ", 路径长度: " << path.size() << ", 路径: ";
                for (int node : path)
                {
                    out << node << " ";
                }
                out << std::endl;
            }

            // 统计路径长度分布
            std::map<int, int> pathLengthCount;
            for (const auto& [businessId, path] : businesses)
            {
                pathLengthCount[path.size()]++;
            }

            out << "路径长度分布:" << std::endl;
            for (const auto& [length, count] : pathLengthCount)
            {
                out << "  长度 " << length << ": " << count << " 个业务" << std::endl;
            }

            out.close();
        }
    }

    m_acceptedBusinesses = businesses;

    if (MpiInterface::IsEnabled())
    {
        if (MpiInterface::GetSystemId() == 0)
        {
            int simTimeSec = static_cast<int>(Simulator::Now().GetSeconds());
            WriteBusinessesToFile(businesses, simTimeSec);
            StagePendingBusinesses(businesses);
        }
        return;
    }

    StagePendingBusinesses(businesses);
}

void
NoccManagerHelper::SetUnifiedUpdateDelay(Time delay)
{
    m_unifiedUpdateDelay = delay;
    m_useUnifiedUpdate = true;
}

Time
NoccManagerHelper::GetUnifiedUpdateDelay() const
{
    return m_unifiedUpdateDelay;
}

void
NoccManagerHelper::ScheduleUnifiedUpdateAt(const Time& when)
{
    if (!m_useUnifiedUpdate)
    {
        return;
    }
    m_unifiedUpdateTime = when;
    m_unifiedUpdateScheduled = true;

    Time now = Simulator::Now();
    if (when <= now)
    {
        Simulator::Schedule(Seconds(0.0), &NoccManagerHelper::ApplyPendingBusinesses, this);
    }
    else
    {
        Simulator::Schedule(when - now, &NoccManagerHelper::ApplyPendingBusinesses, this);
    }
}

void
NoccManagerHelper::StagePendingBusinesses(
    const std::unordered_map<int, std::vector<int>>& businesses)
{
    m_pendingBusinesses = businesses;
    m_hasPendingBusinesses = true;

    if (!m_useUnifiedUpdate)
    {
        ApplyPendingBusinesses();
        return;
    }

    if (m_unifiedUpdateScheduled && Simulator::Now() >= m_unifiedUpdateTime)
    {
        ApplyPendingBusinesses();
    }
}

void
NoccManagerHelper::ApplyPendingBusinesses()
{
    if (m_useUnifiedUpdate && Simulator::Now() < m_unifiedUpdateTime)
    {
        return;
    }
    if (!m_hasPendingBusinesses)
    {
        return;
    }

    m_unifiedUpdateScheduled = false;
    m_hasPendingBusinesses = false;
    m_acceptedBusinesses = m_pendingBusinesses;

    if (m_useMultiConstellation)
    {
        UpdateFlowTableForMultiConstellation(m_acceptedBusinesses);
    }
    else
    {
        UpdateFlowTable(m_acceptedBusinesses);
    }
}

void
NoccManagerHelper::UpdateFlowTable(const std::unordered_map<int, std::vector<int>>& businessPaths)
{
    // std::cout << "2222222222222UpdateFlowTable222222: " << Simulator::Now().GetSeconds() << std::endl;
    if (MpiInterface::IsEnabled())
    {
        std::cout << "MPI进程 " << MpiInterface::GetSystemId()
                  << " 进入 UpdateFlowTable, 业务数: " << businessPaths.size()
                  << ", 时间: " << Simulator::Now().GetSeconds() << " 秒" << std::endl;
    }
    if (m_switches.GetN() == 0 || m_allNodes.GetN() == 0)
    {
        NS_LOG_WARN("UpdateFlowTable: switches/nodes empty, skip flow update.");
        return;
    }
    if (!m_dropbusiness_map)
    {
        NS_LOG_WARN("UpdateFlowTable: dropbusiness_map not set, skip flow update.");
        return;
    }
    // 创建 Allflowtables，大小与 m_switches 一致
    std::vector<std::vector<std::string>> Allflowtables(m_switches.GetN());

    // 用于记录每个用户分配的端口号，按业务顺序循环分配0,1,2,3
    std::unordered_map<int, int> userPortMap;
    int nextPort = 0; // 下一个要分配的端口号

    // 用于记录每个信关站分配的端口号，按业务顺序循环分配4,5
    std::unordered_map<int, int> gatewayPortMap;
    int nextGatewayPort = 4; // 下一个要分配的信关站端口号

    for (auto& entry : *m_dropbusiness_map)
    {
        entry.second = 0;
    }

    // 不要清空写文件
    // std::ofstream file("path.txt", std::ios::ate);
    // 遍历所有业务流的完整路径信息
    for (const auto& [businessId, path] : businessPaths)
    {
        // std::cout << "业务 ID " << businessId;
        if (path.empty())
        {
            // NS_LOG_WARN("业务 ID " << businessId << " 的路径为空。");
            (*m_dropbusiness_map)[static_cast<uint32_t>(businessId)] = 1;
            // std::cout << "业务ID: " << businessId << " 被丢弃" << std::endl;
            continue;
        }
        // NS_LOG_INFO("业务ID: " << businessId << " 路径: ");
        // for (int node : path) {
        //     NS_LOG_INFO(" 节点: " << node);
        // }
        // 打到文件里
        // file << "业务ID: " << businessId << " 路径: ";
        // for (int node : path)
        // {
        //     file << node << " ";
        // }
        // file << std::endl;

        // 遍历路径中的每个节点，为每个节点生成流表条目
        for (size_t i = 0; i < path.size() - 1; ++i)
        {
            int currentNodeId = path[i];
            int nextNodeId = path[i + 1];
            // std::cout << "currentNodeId: " << currentNodeId << " nextNodeId: " << nextNodeId << std::endl;

            // 安全检查：确保节点ID在有效范围内
            if (currentNodeId < 0 || currentNodeId >= static_cast<int>(m_allNodes.GetN()) ||
                nextNodeId < 0 || nextNodeId >= static_cast<int>(m_allNodes.GetN()))
            {
                NS_LOG_WARN("节点ID超出范围: currentNodeId="
                            << currentNodeId << ", nextNodeId=" << nextNodeId
                            << ", m_allNodes.GetN()=" << m_allNodes.GetN());
                continue;
            }

            // 安全检查：确保节点存在IPv4对象
            Ptr<Node> currentNode = m_allNodes.Get(currentNodeId);
            Ptr<Node> nextNode = m_allNodes.Get(nextNodeId);

            if (!currentNode)
            {
                NS_LOG_ERROR("当前节点为空: currentNodeId=" << currentNodeId);
                continue;
            }
            if (!nextNode)
            {
                NS_LOG_ERROR("下一跳节点为空: nextNodeId=" << nextNodeId);
                continue;
            }

            Ptr<Ipv4> currentNodeIpv4 = currentNode->GetObject<Ipv4>();
            Ptr<Ipv4> nextNodeIpv4 = nextNode->GetObject<Ipv4>();

            if (!currentNodeIpv4 || !nextNodeIpv4)
            {
                NS_LOG_WARN("节点缺少IPv4对象: currentNodeId=" << currentNodeId
                                                               << ", nextNodeId=" << nextNodeId);
                continue;
            }

            // 设置目标地址和网关地址
            Ipv4Address dst;
            Ipv4Address gw;

            // 判断输出端口号
            int outputPort = -1;
            int outputPort_next = -1;

            if (currentNodeId >= m_total_satellites)
            {
                // 当前节点是信关站或用户
                outputPort = 0; // 输出端口固定为 0
                if (currentNodeId >= m_total_satellites + m_total_users)
                {
                    // 当前节点是信关站，发往卫星时信关站端口固定为4，但卫星接收端口需要分配
                    if (gatewayPortMap.find(currentNodeId) == gatewayPortMap.end())
                    {
                        // 新信关站，分配下一个端口号
                        gatewayPortMap[currentNodeId] = nextGatewayPort;
                        nextGatewayPort = (nextGatewayPort == 4) ? 5 : 4; // 循环分配4,5
                        // std::cout << "为信关站 " << currentNodeId << " 分配端口 " <<
                        // gatewayPortMap[currentNodeId] << std::endl;
                    }
                    outputPort = 0; // 信关站发送端口固定为0

                    if (nextNodeIpv4->GetNInterfaces() > 1)
                    {
                        // 卫星接收端口使用分配的端口号
                        int satelliteReceivePort = gatewayPortMap[currentNodeId];
                        gw = nextNodeIpv4->GetAddress(satelliteReceivePort + 1, 0).GetLocal();
                    }
                    else
                    {
                        NS_LOG_ERROR("信关站IPv4接口数量不足，需要接口1但只有 "
                                     << nextNodeIpv4->GetNInterfaces() << " 个接口");
                        continue;
                    }
                }
                else
                {
                    // 当前节点是用户，发往卫星时用户端口固定为0，但卫星接收端口需要分配
                    if (userPortMap.find(currentNodeId) == userPortMap.end())
                    {
                        // 新用户，分配下一个端口号
                        userPortMap[currentNodeId] = nextPort;
                        nextPort = (nextPort + 1) % 4; // 循环分配0,1,2,3
                        // std::cout << "为用户 " << currentNodeId << " 分配端口 " <<
                        // userPortMap[currentNodeId] << std::endl;
                    }
                    outputPort = 0; // 用户发送端口固定为0

                    if (nextNodeIpv4->GetNInterfaces() > 1)
                    {
                        // 卫星接收端口使用分配的端口号
                        int satelliteReceivePort = userPortMap[currentNodeId];
                        gw = nextNodeIpv4->GetAddress(satelliteReceivePort + 1, 0).GetLocal();
                    }
                    else
                    {
                        NS_LOG_ERROR("用户IPv4接口数量不足，需要接口1但只有 "
                                     << nextNodeIpv4->GetNInterfaces() << " 个接口");
                        continue;
                    }
                }
            }
            else if (nextNodeId >= m_total_satellites)
            {
                if (nextNodeId >= m_total_satellites + m_total_users)
                {
                    // 下一跳是信关站，按业务顺序循环分配端口4,5
                    if (gatewayPortMap.find(nextNodeId) == gatewayPortMap.end())
                    {
                        // 新信关站，分配下一个端口号
                        gatewayPortMap[nextNodeId] = nextGatewayPort;
                        nextGatewayPort = (nextGatewayPort == 4) ? 5 : 4; // 循环分配4,5
                        // std::cout << "为信关站 " << nextNodeId << " 分配端口 " <<
                        // gatewayPortMap[nextNodeId] << std::endl;
                    }
                    outputPort = gatewayPortMap[nextNodeId];

                    if (nextNodeIpv4->GetNInterfaces() > 1)
                    {
                        gw = nextNodeIpv4->GetAddress(1, 0).GetLocal();
                        dst = nextNodeIpv4->GetAddress(1, 0).GetLocal();
                    }
                    else
                    {
                        NS_LOG_ERROR("信关站IPv4接口数量不足，需要接口1但只有 "
                                     << nextNodeIpv4->GetNInterfaces() << " 个接口");
                        continue;
                    }
                }
                else
                {
                    // 下一跳是用户，按业务顺序循环分配端口0,1,2,3
                    if (userPortMap.find(nextNodeId) == userPortMap.end())
                    {
                        // 新用户，分配下一个端口号
                        userPortMap[nextNodeId] = nextPort;
                        nextPort = (nextPort + 1) % 4; // 循环分配0,1,2,3
                        // std::cout << "为用户 " << nextNodeId << " 分配端口 " <<
                        // userPortMap[nextNodeId] << std::endl;
                    }
                    outputPort = userPortMap[nextNodeId];

                    if (nextNodeIpv4->GetNInterfaces() > 1)
                    {
                        gw = nextNodeIpv4->GetAddress(1, 0).GetLocal();
                        dst = nextNodeIpv4->GetAddress(1, 0).GetLocal();
                    }
                    else
                    {
                        NS_LOG_ERROR("用户IPv4接口数量不足，需要接口1但只有 "
                                     << nextNodeIpv4->GetNInterfaces() << " 个接口");
                        continue;
                    }
                }
            }
            else
            {
                // 星间链路：优先使用邻居到端口的映射
                bool neighborPortFound = false;
                if (m_neighborPortMaps && currentNodeId < m_neighborPortMaps->size())
                {
                    const auto& neighborMap = m_neighborPortMaps->at(currentNodeId);
                    auto portIt = neighborMap.find(nextNodeId);
                    if (portIt != neighborMap.end())
                    {
                        outputPort = static_cast<int>(portIt->second) + 6;
                        neighborPortFound = true;

                        if (nextNodeId < m_neighborPortMaps->size())
                        {
                            const auto& neighborMapNext = m_neighborPortMaps->at(nextNodeId);
                            auto portItNext = neighborMapNext.find(currentNodeId);
                            if (portItNext != neighborMapNext.end())
                            {
                                outputPort_next = static_cast<int>(portItNext->second) + 6;
                                int requiredInterface = outputPort_next + 1;
                                if (nextNodeIpv4->GetNInterfaces() > requiredInterface)
                                {
                                    gw = nextNodeIpv4->GetAddress(requiredInterface, 0).GetLocal();
                                }
                                else
                                {
                                    NS_LOG_ERROR("下一跳节点IPv4接口数量不足，需要接口"
                                                 << requiredInterface << "但只有 "
                                                 << nextNodeIpv4->GetNInterfaces() << " 个接口");
                                    continue;
                                }
                            }
                            else
                            {
                                NS_LOG_WARN("未找到下一跳节点的邻居端口映射: nextNodeId="
                                            << nextNodeId << ", currentNodeId=" << currentNodeId);
                                continue;
                            }
                        }
                        else
                        {
                            NS_LOG_WARN("下一跳节点ID超出neighborPortMaps范围: nextNodeId="
                                        << nextNodeId << ", m_neighborPortMaps.size()="
                                        << m_neighborPortMaps->size());
                            continue;
                        }
                    }
                }

                if (neighborPortFound)
                {
                    // 已通过邻居端口映射完成端口选择
                }
                else if (m_portMaps && currentNodeId < m_portMaps->size())
                {
                    // 计算方向
                    Direction direction;
                    Direction direction_next;
                    if (nextNodeId - currentNodeId == 1 ||
                        nextNodeId - currentNodeId == -m_nsat_plane + 1)
                    {
                        direction = DOWN;
                        direction_next = UP;
                    }
                    else if (nextNodeId - currentNodeId == -1 ||
                             nextNodeId - currentNodeId == m_nsat_plane - 1)
                    {
                        direction = UP;
                        direction_next = DOWN;
                    }
                    else if (nextNodeId - currentNodeId == m_nsat_plane ||
                             nextNodeId - currentNodeId == -(m_nplane - 1) * m_nsat_plane)
                    {
                        direction = RIGHT;
                        direction_next = LEFT;
                    }
                    else if (nextNodeId - currentNodeId == -m_nsat_plane ||
                             nextNodeId - currentNodeId == (m_nplane - 1) * m_nsat_plane)
                    {
                        direction = LEFT;
                        direction_next = RIGHT;
                    }
                    else
                    {
                        NS_LOG_WARN("无法确定方向: currentNodeId="
                                    << currentNodeId << ", nextNodeId=" << nextNodeId);
                        NS_LOG_WARN("m_nplane: " << m_nplane);
                        NS_LOG_WARN("m_nsat_plane: " << m_nsat_plane);
                        continue;
                    }

                    // // 从 portMaps 中获取当前节点输出端口号
                    // uint32_t rank = MpiInterface::GetSystemId();
                    uint32_t rank = 0;
                    // // 打印PortMaps
                    // if (businessId == 23)
                    // {
                    //     // 打印portMaps
                    //     for (size_t nodeId = 0; nodeId < 120; ++nodeId)
                    //     {
                    //         const auto& portMap = m_portMaps[nodeId];
                    //         std::cout << "Node " << nodeId << " PortMaps: ";
                    //         for (const auto& [direction, port] : portMap)
                    //         {
                    //             std::cout << direction << ":" << port << " ";
                    //         }
                    //         std::cout << std::endl;
                    //     }
                    // }

                    const auto& nodePortMap = m_portMaps->at(currentNodeId);
                    auto portIt = nodePortMap.find(direction);
                    if (portIt != nodePortMap.end())
                    {
                        outputPort = static_cast<int>(portIt->second) + 6;
                    }
                    else
                    {
                        NS_LOG_WARN("未找到当前节点的端口映射: currentNodeId="
                                    << currentNodeId << ", direction=" << direction
                                    << ", rank=" << rank);
                        continue;
                    }

                    // 从 portMaps 中获取下一跳节点输入端口号
                    if (nextNodeId < m_portMaps->size())
                    {
                        const auto& nodePortMap_next = m_portMaps->at(nextNodeId);
                        auto portIt_next = nodePortMap_next.find(direction_next);
                        if (portIt_next != nodePortMap_next.end())
                        {
                            outputPort_next = static_cast<int>(portIt_next->second) + 6;

                            // 检查接口是否存在
                            int requiredInterface = outputPort_next + 1;
                            if (nextNodeIpv4->GetNInterfaces() > requiredInterface)
                            {
                                gw = nextNodeIpv4->GetAddress(requiredInterface, 0).GetLocal();
                            }
                            else
                            {
                                NS_LOG_ERROR("下一跳节点IPv4接口数量不足，需要接口"
                                             << requiredInterface << "但只有 "
                                             << nextNodeIpv4->GetNInterfaces() << " 个接口");
                                continue;
                            }
                        }
                        else
                        {
                            NS_LOG_WARN("未找到下一跳节点的端口映射: nextNodeId="
                                        << nextNodeId << ", direction_next=" << direction_next);
                            continue;
                        }
                    }
                    else
                    {
                        NS_LOG_WARN("下一跳节点ID超出portMaps范围: nextNodeId="
                                    << nextNodeId << ", m_portMaps.size()=" << m_portMaps->size());
                        continue;
                    }
                }
                else
                {
                    if (!m_portMaps)
                    {
                        NS_LOG_WARN("portMaps未设置，无法确定端口映射: currentNodeId="
                                    << currentNodeId);
                    }
                    else
                    {
                        NS_LOG_WARN("当前节点ID超出portMaps范围: currentNodeId="
                                    << currentNodeId << ", m_portMaps.size()="
                                    << m_portMaps->size());
                    }
                    continue;
                }
            }

            // 构造流表条目
            std::ostringstream oss;
            oss << dst << "," << gw << ",0,forward," << outputPort << "," << nextNodeId << ","
                << businessId;
            Allflowtables[currentNodeId].push_back(oss.str());
        }
    }
    // file.close();
    NS_LOG_INFO("开始更新每个节点的流表...");
    // 更新每个节点的流表
    for (uint32_t i = 0; i < m_switches.GetN(); i++)
    {
        if (i < m_total_satellites)
        {
            auto switch_dev = DynamicCast<satelliteNetDevice>(m_switches.Get(i));
            if (switch_dev)
            {
                switch_dev->SetFlowTable(Allflowtables[i]);
            }
            else
            {
                NS_LOG_WARN("卫星节点 " << i << " 转换失败");
            }
        }
        else
        {
            auto switch_dev = DynamicCast<groundNetDevice>(m_switches.Get(i));
            if (switch_dev)
            {
                switch_dev->SetFlowTable(Allflowtables[i]);
            }
            else
            {
                NS_LOG_WARN("地面节点 " << i << " 转换失败");
            }
        }
    }
    NS_LOG_INFO("流表已根据完整路径更新。");
    if (MpiInterface::IsEnabled())
    {
        std::cout << "MPI进程 " << MpiInterface::GetSystemId()
                  << " 退出 UpdateFlowTable, 时间: " << Simulator::Now().GetSeconds()
                  << " 秒" << std::endl;
    }
}

void
NoccManagerHelper::UpdateFlowTableFromExplicitRoutes(
    const std::unordered_map<int, std::vector<int>>& businessPaths)
{
    if (m_switches.GetN() == 0 || m_allNodes.GetN() == 0)
    {
        NS_LOG_WARN("UpdateFlowTableFromExplicitRoutes: switches/nodes empty, skip.");
        return;
    }
    if (!m_dropbusiness_map)
    {
        NS_LOG_WARN("UpdateFlowTableFromExplicitRoutes: dropbusiness_map not set, skip.");
        return;
    }

    std::vector<std::vector<std::string>> Allflowtables(m_switches.GetN());
    std::unordered_map<int, int> userPortMap;
    int nextPort = 0;
    std::unordered_map<int, int> gatewayPortMap;
    int nextGatewayPort = 4;

    for (auto& entry : *m_dropbusiness_map)
    {
        entry.second = 0;
    }

    for (const auto& [businessId, path] : businessPaths)
    {
        if (path.empty())
        {
            (*m_dropbusiness_map)[static_cast<uint32_t>(businessId)] = 1;
            continue;
        }

        int finalNodeId = path.back();
        if (finalNodeId < 0 || finalNodeId >= static_cast<int>(m_allNodes.GetN()))
        {
            (*m_dropbusiness_map)[static_cast<uint32_t>(businessId)] = 1;
            continue;
        }

        Ptr<Node> finalNode = m_allNodes.Get(finalNodeId);
        Ptr<Ipv4> finalNodeIpv4 = finalNode ? finalNode->GetObject<Ipv4>() : nullptr;
        if (!finalNodeIpv4 || finalNodeIpv4->GetNInterfaces() <= 1)
        {
            (*m_dropbusiness_map)[static_cast<uint32_t>(businessId)] = 1;
            continue;
        }
        Ipv4Address finalDestination = finalNodeIpv4->GetAddress(1, 0).GetLocal();

        for (size_t i = 0; i < path.size() - 1; ++i)
        {
            int currentNodeId = path[i];
            int nextNodeId = path[i + 1];
            if (currentNodeId < 0 || currentNodeId >= static_cast<int>(m_allNodes.GetN()) ||
                nextNodeId < 0 || nextNodeId >= static_cast<int>(m_allNodes.GetN()))
            {
                continue;
            }

            Ptr<Node> currentNode = m_allNodes.Get(currentNodeId);
            Ptr<Node> nextNode = m_allNodes.Get(nextNodeId);
            if (!currentNode || !nextNode)
            {
                continue;
            }

            Ptr<Ipv4> currentNodeIpv4 = currentNode->GetObject<Ipv4>();
            Ptr<Ipv4> nextNodeIpv4 = nextNode->GetObject<Ipv4>();
            if (!currentNodeIpv4 || !nextNodeIpv4)
            {
                continue;
            }

            Ipv4Address dst = finalDestination;
            Ipv4Address gw;
            int outputPort = -1;
            int outputPort_next = -1;

            if (currentNodeId >= m_total_satellites)
            {
                outputPort = 0;
                if (currentNodeId >= m_total_satellites + m_total_users)
                {
                    if (gatewayPortMap.find(currentNodeId) == gatewayPortMap.end())
                    {
                        gatewayPortMap[currentNodeId] = nextGatewayPort;
                        nextGatewayPort = (nextGatewayPort == 4) ? 5 : 4;
                    }
                    if (nextNodeIpv4->GetNInterfaces() <= 1)
                    {
                        continue;
                    }
                    int satelliteReceivePort = gatewayPortMap[currentNodeId];
                    gw = nextNodeIpv4->GetAddress(satelliteReceivePort + 1, 0).GetLocal();
                }
                else
                {
                    if (userPortMap.find(currentNodeId) == userPortMap.end())
                    {
                        userPortMap[currentNodeId] = nextPort;
                        nextPort = (nextPort + 1) % 4;
                    }
                    if (nextNodeIpv4->GetNInterfaces() <= 1)
                    {
                        continue;
                    }
                    int satelliteReceivePort = userPortMap[currentNodeId];
                    gw = nextNodeIpv4->GetAddress(satelliteReceivePort + 1, 0).GetLocal();
                }
            }
            else if (nextNodeId >= m_total_satellites)
            {
                if (nextNodeId >= m_total_satellites + m_total_users)
                {
                    if (gatewayPortMap.find(nextNodeId) == gatewayPortMap.end())
                    {
                        gatewayPortMap[nextNodeId] = nextGatewayPort;
                        nextGatewayPort = (nextGatewayPort == 4) ? 5 : 4;
                    }
                    outputPort = gatewayPortMap[nextNodeId];
                }
                else
                {
                    if (userPortMap.find(nextNodeId) == userPortMap.end())
                    {
                        userPortMap[nextNodeId] = nextPort;
                        nextPort = (nextPort + 1) % 4;
                    }
                    outputPort = userPortMap[nextNodeId];
                }

                if (nextNodeIpv4->GetNInterfaces() <= 1)
                {
                    continue;
                }
                gw = nextNodeIpv4->GetAddress(1, 0).GetLocal();
            }
            else
            {
                bool neighborPortFound = false;
                if (m_neighborPortMaps && currentNodeId < m_neighborPortMaps->size())
                {
                    const auto& neighborMap = m_neighborPortMaps->at(currentNodeId);
                    auto portIt = neighborMap.find(nextNodeId);
                    if (portIt != neighborMap.end())
                    {
                        outputPort = static_cast<int>(portIt->second) + 6;
                        neighborPortFound = true;

                        if (nextNodeId < m_neighborPortMaps->size())
                        {
                            const auto& neighborMapNext = m_neighborPortMaps->at(nextNodeId);
                            auto portItNext = neighborMapNext.find(currentNodeId);
                            if (portItNext == neighborMapNext.end())
                            {
                                continue;
                            }
                            outputPort_next = static_cast<int>(portItNext->second) + 6;
                            int requiredInterface = outputPort_next + 1;
                            if (nextNodeIpv4->GetNInterfaces() <= requiredInterface)
                            {
                                continue;
                            }
                            gw = nextNodeIpv4->GetAddress(requiredInterface, 0).GetLocal();
                        }
                        else
                        {
                            continue;
                        }
                    }
                }

                if (!neighborPortFound)
                {
                    if (!m_portMaps || currentNodeId >= m_portMaps->size())
                    {
                        continue;
                    }

                    Direction direction;
                    Direction direction_next;
                    if (nextNodeId - currentNodeId == 1 ||
                        nextNodeId - currentNodeId == -m_nsat_plane + 1)
                    {
                        direction = DOWN;
                        direction_next = UP;
                    }
                    else if (nextNodeId - currentNodeId == -1 ||
                             nextNodeId - currentNodeId == m_nsat_plane - 1)
                    {
                        direction = UP;
                        direction_next = DOWN;
                    }
                    else if (nextNodeId - currentNodeId == m_nsat_plane ||
                             nextNodeId - currentNodeId == -(m_nplane - 1) * m_nsat_plane)
                    {
                        direction = RIGHT;
                        direction_next = LEFT;
                    }
                    else if (nextNodeId - currentNodeId == -m_nsat_plane ||
                             nextNodeId - currentNodeId == (m_nplane - 1) * m_nsat_plane)
                    {
                        direction = LEFT;
                        direction_next = RIGHT;
                    }
                    else
                    {
                        continue;
                    }

                    const auto& nodePortMap = m_portMaps->at(currentNodeId);
                    auto portIt = nodePortMap.find(direction);
                    if (portIt == nodePortMap.end())
                    {
                        continue;
                    }
                    outputPort = static_cast<int>(portIt->second) + 6;

                    if (nextNodeId >= m_portMaps->size())
                    {
                        continue;
                    }
                    const auto& nodePortMapNext = m_portMaps->at(nextNodeId);
                    auto portItNext = nodePortMapNext.find(direction_next);
                    if (portItNext == nodePortMapNext.end())
                    {
                        continue;
                    }
                    outputPort_next = static_cast<int>(portItNext->second) + 6;
                    int requiredInterface = outputPort_next + 1;
                    if (nextNodeIpv4->GetNInterfaces() <= requiredInterface)
                    {
                        continue;
                    }
                    gw = nextNodeIpv4->GetAddress(requiredInterface, 0).GetLocal();
                }
            }

            std::ostringstream oss;
            oss << dst << "," << gw << ",0,forward," << outputPort << "," << nextNodeId << ","
                << businessId;
            Allflowtables[currentNodeId].push_back(oss.str());
        }
    }

    for (uint32_t i = 0; i < m_switches.GetN(); i++)
    {
        if (i < m_total_satellites)
        {
            auto switch_dev = DynamicCast<satelliteNetDevice>(m_switches.Get(i));
            if (switch_dev)
            {
                switch_dev->SetFlowTable(Allflowtables[i]);
            }
        }
        else
        {
            auto switch_dev = DynamicCast<groundNetDevice>(m_switches.Get(i));
            if (switch_dev)
            {
                switch_dev->SetFlowTable(Allflowtables[i]);
            }
        }
    }
}

void
NoccManagerHelper::UpdateFlowTableForMultiConstellation(
    const std::unordered_map<int, std::vector<int>>& businessPaths)
{
    if (m_switches.GetN() == 0 || m_allNodes.GetN() == 0)
    {
        NS_LOG_WARN("UpdateFlowTableForMultiConstellation: switches/nodes empty, skip.");
        return;
    }
    if (!m_dropbusiness_map)
    {
        NS_LOG_WARN("UpdateFlowTableForMultiConstellation: dropbusiness_map not set, skip.");
        return;
    }

    std::vector<std::vector<std::string>> Allflowtables(m_switches.GetN());
    std::unordered_map<int, int> userPortMap;
    int nextPort = 0;
    std::unordered_map<int, int> gatewayPortMap;
    int nextGatewayPort = 4;

    for (auto& entry : *m_dropbusiness_map)
    {
        entry.second = 0;
    }

    std::ofstream file("path.txt", std::ios::ate);
    for (const auto& [businessId, path] : businessPaths)
    {
        if (path.empty())
        {
            NS_LOG_WARN("业务 ID " << businessId << " 的路径为空。");
            (*m_dropbusiness_map)[static_cast<uint32_t>(businessId)] = 1;
            std::cout << "业务ID: " << businessId << " 被丢弃" << std::endl;
            continue;
        }

        file << "业务ID: " << businessId << " 路径: ";
        for (int node : path)
        {
            file << node << " ";
        }
        file << std::endl;

        for (size_t i = 0; i < path.size() - 1; ++i)
        {
            int currentNodeId = path[i];
            int nextNodeId = path[i + 1];

            if (currentNodeId < 0 || currentNodeId >= static_cast<int>(m_allNodes.GetN()) ||
                nextNodeId < 0 || nextNodeId >= static_cast<int>(m_allNodes.GetN()))
            {
                NS_LOG_WARN("节点ID超出范围: currentNodeId="
                            << currentNodeId << ", nextNodeId=" << nextNodeId
                            << ", m_allNodes.GetN()=" << m_allNodes.GetN());
                continue;
            }

            Ptr<Node> currentNode = m_allNodes.Get(currentNodeId);
            Ptr<Node> nextNode = m_allNodes.Get(nextNodeId);

            if (!currentNode)
            {
                NS_LOG_ERROR("当前节点为空: currentNodeId=" << currentNodeId);
                continue;
            }
            if (!nextNode)
            {
                NS_LOG_ERROR("下一跳节点为空: nextNodeId=" << nextNodeId);
                continue;
            }

            Ptr<Ipv4> currentNodeIpv4 = currentNode->GetObject<Ipv4>();
            Ptr<Ipv4> nextNodeIpv4 = nextNode->GetObject<Ipv4>();

            if (!currentNodeIpv4 || !nextNodeIpv4)
            {
                NS_LOG_WARN("节点缺少IPv4对象: currentNodeId=" << currentNodeId
                                                               << ", nextNodeId=" << nextNodeId);
                continue;
            }

            Ipv4Address dst;
            Ipv4Address gw;
            int outputPort = -1;
            int outputPort_next = -1;

            if (currentNodeId >= m_total_satellites)
            {
                outputPort = 0;
                if (currentNodeId >= m_total_satellites + m_total_users)
                {
                    if (gatewayPortMap.find(currentNodeId) == gatewayPortMap.end())
                    {
                        gatewayPortMap[currentNodeId] = nextGatewayPort;
                        nextGatewayPort = (nextGatewayPort == 4) ? 5 : 4;
                    }
                    outputPort = 0;

                    if (nextNodeIpv4->GetNInterfaces() > 1)
                    {
                        int satelliteReceivePort = gatewayPortMap[currentNodeId];
                        gw = nextNodeIpv4->GetAddress(satelliteReceivePort + 1, 0).GetLocal();
                    }
                    else
                    {
                        NS_LOG_ERROR("信关站IPv4接口数量不足，需要接口1但只有 "
                                     << nextNodeIpv4->GetNInterfaces() << " 个接口");
                        continue;
                    }
                }
                else
                {
                    if (userPortMap.find(currentNodeId) == userPortMap.end())
                    {
                        userPortMap[currentNodeId] = nextPort;
                        nextPort = (nextPort + 1) % 4;
                    }
                    outputPort = 0;

                    if (nextNodeIpv4->GetNInterfaces() > 1)
                    {
                        int satelliteReceivePort = userPortMap[currentNodeId];
                        gw = nextNodeIpv4->GetAddress(satelliteReceivePort + 1, 0).GetLocal();
                    }
                    else
                    {
                        NS_LOG_ERROR("用户IPv4接口数量不足，需要接口1但只有 "
                                     << nextNodeIpv4->GetNInterfaces() << " 个接口");
                        continue;
                    }
                }
            }
            else if (nextNodeId >= m_total_satellites)
            {
                if (nextNodeId >= m_total_satellites + m_total_users)
                {
                    if (gatewayPortMap.find(nextNodeId) == gatewayPortMap.end())
                    {
                        gatewayPortMap[nextNodeId] = nextGatewayPort;
                        nextGatewayPort = (nextGatewayPort == 4) ? 5 : 4;
                    }
                    outputPort = gatewayPortMap[nextNodeId];

                    if (nextNodeIpv4->GetNInterfaces() > 1)
                    {
                        gw = nextNodeIpv4->GetAddress(1, 0).GetLocal();
                        dst = nextNodeIpv4->GetAddress(1, 0).GetLocal();
                    }
                    else
                    {
                        NS_LOG_ERROR("信关站IPv4接口数量不足，需要接口1但只有 "
                                     << nextNodeIpv4->GetNInterfaces() << " 个接口");
                        continue;
                    }
                }
                else
                {
                    if (userPortMap.find(nextNodeId) == userPortMap.end())
                    {
                        userPortMap[nextNodeId] = nextPort;
                        nextPort = (nextPort + 1) % 4;
                    }
                    outputPort = userPortMap[nextNodeId];

                    if (nextNodeIpv4->GetNInterfaces() > 1)
                    {
                        gw = nextNodeIpv4->GetAddress(1, 0).GetLocal();
                        dst = nextNodeIpv4->GetAddress(1, 0).GetLocal();
                    }
                    else
                    {
                        NS_LOG_ERROR("用户IPv4接口数量不足，需要接口1但只有 "
                                     << nextNodeIpv4->GetNInterfaces() << " 个接口");
                        continue;
                    }
                }
            }
            else
            {
                bool neighborPortFound = false;
                if (m_neighborPortMaps && currentNodeId < static_cast<int>(m_neighborPortMaps->size()))
                {
                    const auto& neighborMap = m_neighborPortMaps->at(currentNodeId);
                    auto portIt = neighborMap.find(nextNodeId);
                    if (portIt != neighborMap.end())
                    {
                        outputPort = static_cast<int>(portIt->second) + 6;
                        neighborPortFound = true;

                        if (nextNodeId < static_cast<int>(m_neighborPortMaps->size()))
                        {
                            const auto& neighborMapNext = m_neighborPortMaps->at(nextNodeId);
                            auto portItNext = neighborMapNext.find(currentNodeId);
                            if (portItNext != neighborMapNext.end())
                            {
                                outputPort_next = static_cast<int>(portItNext->second) + 6;
                                int requiredInterface = outputPort_next + 1;
                                if (nextNodeIpv4->GetNInterfaces() > requiredInterface)
                                {
                                    gw = nextNodeIpv4->GetAddress(requiredInterface, 0).GetLocal();
                                }
                                else
                                {
                                    NS_LOG_ERROR("下一跳节点IPv4接口数量不足，需要接口"
                                                 << requiredInterface << "但只有 "
                                                 << nextNodeIpv4->GetNInterfaces() << " 个接口");
                                    continue;
                                }
                            }
                            else
                            {
                                NS_LOG_WARN("未找到下一跳节点的邻居端口映射: nextNodeId="
                                            << nextNodeId << ", currentNodeId=" << currentNodeId);
                                continue;
                            }
                        }
                        else
                        {
                            NS_LOG_WARN("下一跳节点ID超出neighborPortMaps范围: nextNodeId="
                                        << nextNodeId << ", m_neighborPortMaps.size()="
                                        << m_neighborPortMaps->size());
                            continue;
                        }
                    }
                }

                if (neighborPortFound)
                {
                    // 已通过邻居端口映射完成端口选择
                }
                else if (currentNodeId < static_cast<int>(m_portMaps->size()))
                {
                    int currentConstellation = -1;
                    int nextConstellation = -1;
                    int offset = 0;
                    for (int i = 0; i < static_cast<int>(m_constellations.size()); i++)
                    {
                        if (currentNodeId >= offset &&
                            currentNodeId <
                                offset +
                                    m_constellations[i].orbitNum * m_constellations[i].orbitSat)
                        {
                            currentConstellation = i;
                            break;
                        }
                        offset += m_constellations[i].orbitNum * m_constellations[i].orbitSat;
                    }
                    offset = 0;
                    for (int i = 0; i < static_cast<int>(m_constellations.size()); i++)
                    {
                        if (nextNodeId >= offset &&
                            nextNodeId <
                                offset +
                                    m_constellations[i].orbitNum * m_constellations[i].orbitSat)
                        {
                            nextConstellation = i;
                            break;
                        }
                        offset += m_constellations[i].orbitNum * m_constellations[i].orbitSat;
                    }
                    if (currentConstellation != nextConstellation)
                    {
                        NS_LOG_INFO("当前节点和下一跳节点不在同一个星座: currentNodeId="
                                    << currentNodeId << ", nextNodeId=" << nextNodeId);
                        outputPort = 10;
                        int requiredInterface = outputPort + 1;
                        if (nextNodeIpv4->GetNInterfaces() > requiredInterface)
                        {
                            gw = nextNodeIpv4->GetAddress(requiredInterface, 0).GetLocal();
                        }
                        else
                        {
                            NS_LOG_WARN("跨域下一跳IPv4接口数量不足，需要接口"
                                        << requiredInterface << "但只有 "
                                        << nextNodeIpv4->GetNInterfaces() << " 个接口");
                            continue;
                        }
                    }
                    else
                    {
                        Direction direction;
                        Direction direction_next;
                        if (nextNodeId - currentNodeId ==
                                m_constellations[currentConstellation].orbitSat ||
                            nextNodeId - currentNodeId ==
                                -(m_constellations[currentConstellation].orbitNum - 1) *
                                    m_constellations[currentConstellation].orbitSat)
                        {
                            direction = RIGHT;
                            direction_next = LEFT;
                        }
                        else if (nextNodeId - currentNodeId ==
                                     -m_constellations[currentConstellation].orbitSat ||
                                 nextNodeId - currentNodeId ==
                                     (m_constellations[currentConstellation].orbitNum - 1) *
                                         m_constellations[currentConstellation].orbitSat)
                        {
                            direction = LEFT;
                            direction_next = RIGHT;
                        }
                        else if (nextNodeId - currentNodeId == 1 ||
                                 nextNodeId - currentNodeId ==
                                     -m_constellations[currentConstellation].orbitSat + 1)
                        {
                            direction = DOWN;
                            direction_next = UP;
                        }
                        else if (nextNodeId - currentNodeId == -1 ||
                                 nextNodeId - currentNodeId ==
                                     m_constellations[currentConstellation].orbitSat - 1)
                        {
                            direction = UP;
                            direction_next = DOWN;
                        }
                        else
                        {
                            NS_LOG_WARN("无法确定方向: currentNodeId="
                                        << currentNodeId << ", nextNodeId=" << nextNodeId);
                            NS_LOG_WARN("m_nplane: "
                                        << m_constellations[currentConstellation].orbitNum);
                            NS_LOG_WARN("m_nsat_plane: "
                                        << m_constellations[currentConstellation].orbitSat);
                            continue;
                        }

                        const auto& nodePortMap = m_portMaps->at(currentNodeId);
                        auto portIt = nodePortMap.find(direction);
                        if (portIt != nodePortMap.end())
                        {
                            outputPort = static_cast<int>(portIt->second) + 6;
                        }
                        else
                        {
                            NS_LOG_WARN("未找到当前节点的端口映射: currentNodeId="
                                        << currentNodeId << ", direction=" << direction);
                            continue;
                        }

                        if (nextNodeId < static_cast<int>(m_portMaps->size()))
                        {
                            const auto& nodePortMap_next = m_portMaps->at(nextNodeId);
                            auto portIt_next = nodePortMap_next.find(direction_next);
                            if (portIt_next != nodePortMap_next.end())
                            {
                                outputPort_next = static_cast<int>(portIt_next->second) + 6;
                                int requiredInterface = outputPort_next + 1;
                                if (nextNodeIpv4->GetNInterfaces() > requiredInterface)
                                {
                                    gw = nextNodeIpv4->GetAddress(requiredInterface, 0).GetLocal();
                                }
                                else
                                {
                                    NS_LOG_ERROR("下一跳节点IPv4接口数量不足，需要接口"
                                                 << requiredInterface << "但只有 "
                                                 << nextNodeIpv4->GetNInterfaces() << " 个接口");
                                    continue;
                                }
                            }
                            else
                            {
                                NS_LOG_WARN("未找到下一跳节点的端口映射: nextNodeId="
                                            << nextNodeId << ", direction_next=" << direction_next);
                                continue;
                            }
                        }
                        else
                        {
                            NS_LOG_WARN("下一跳节点ID超出portMaps范围: nextNodeId="
                                        << nextNodeId
                                        << ", m_portMaps.size()=" << m_portMaps->size());
                            continue;
                        }
                    }
                }
                else
                {
                    NS_LOG_WARN("当前节点ID超出portMaps范围: currentNodeId="
                                << currentNodeId << ", m_portMaps.size()=" << m_portMaps->size());
                    continue;
                }
            }

            std::ostringstream oss;
            oss << dst << "," << gw << ",0,forward," << outputPort << "," << nextNodeId << ","
                << businessId;
            Allflowtables[currentNodeId].push_back(oss.str());
        }
    }
    file.close();
    NS_LOG_INFO("开始更新每个节点的流表...");
    for (uint32_t i = 0; i < m_switches.GetN(); i++)
    {
        if (i < m_total_satellites)
        {
            auto switch_dev = DynamicCast<satelliteNetDevice>(m_switches.Get(i));
            if (switch_dev)
            {
                switch_dev->SetFlowTable(Allflowtables[i]);
            }
            else
            {
                NS_LOG_WARN("卫星节点 " << i << " 转换失败");
            }
        }
        else
        {
            auto switch_dev = DynamicCast<groundNetDevice>(m_switches.Get(i));
            if (switch_dev)
            {
                switch_dev->SetFlowTable(Allflowtables[i]);
            }
            else
            {
                NS_LOG_WARN("地面节点 " << i << " 转换失败");
            }
        }
    }
    NS_LOG_INFO("流表已根据完整路径更新。");
}

// 等待数据接收的阻塞函数
void
NoccManagerHelper::WaitForDataReceived()
{
    if (MpiInterface::IsEnabled())
    {
        uint32_t systemId = MpiInterface::GetSystemId();
        std::cout << "MPI进程 " << systemId << " 进入 WaitForDataReceived, 时间: "
                  << Simulator::Now().GetSeconds() << " 秒" << std::endl;
        if (systemId == 0)
        {
            // 主进程：等待Python服务器返回数据
            std::unique_lock<std::mutex> lock(m_dataMutex);
            std::cout << "等待Python服务器返回数据..." << std::endl;
            m_dataReceived.wait(lock, [this] { return m_dataReceivedFlag; });
            std::cout << "收到Python服务器数据，继续执行..." << std::endl;
            auto businesses = m_pendingBusinesses;
            m_pendingBusinesses.clear();
            m_dataReceivedFlag = false; // 重置标志
            lock.unlock();
            ProcessReceivedBusinesses(businesses);
            std::cout << "MPI进程 " << systemId << " 完成 ProcessReceivedBusinesses" << std::endl;
        }
        else
        {
            // 非主进程：从文件读取并更新流表
            // 对于网络文件系统，给更多时间让文件同步
            std::cout << "MPI进程 " << systemId << " 等待文件同步业务路径..." << std::endl << std::flush;
            int expectedTimeSec = static_cast<int>(Simulator::Now().GetSeconds());
            std::cout << "MPI进程 " << systemId << " 预期读取时间戳: " << expectedTimeSec << " 秒" 
                      << std::endl << std::flush;
            // 增加初始延迟，给网络文件系统更多时间同步
            ScheduleReadBusinessesFromFile(Seconds(0.5), expectedTimeSec);
            return;
        }
    }
    else
    {
        // 非MPI模式：直接等待Python服务器返回数据
        std::unique_lock<std::mutex> lock(m_dataMutex);
        std::cout << "等待Python服务器返回数据..." << std::endl;
        m_dataReceived.wait(lock, [this] { return m_dataReceivedFlag; });
        std::cout << "收到Python服务器数据，继续执行..." << std::endl;
        auto businesses = m_pendingBusinesses;
        m_pendingBusinesses.clear();
        m_dataReceivedFlag = false; // 重置标志
        lock.unlock();
        ProcessReceivedBusinesses(businesses);
    }
}

void
NoccManagerHelper::WriteBusinessesToFile(
    const std::unordered_map<int, std::vector<int>>& businesses,
    int simTimeSec)
{
    std::string serializedData = SerializeBusinesses(businesses);
    std::string tmpPath = "scratch/mpi_paths.tmp";
    std::string finalPath = "scratch/mpi_paths.txt";

    // 计算预期文件大小（用于验证）
    size_t expectedSize = std::string("time:").length() + 
                          std::to_string(simTimeSec).length() + 1 + // 时间戳 + 换行符
                          serializedData.length() + 1; // 数据 + 换行符

    std::ofstream out(tmpPath, std::ios::trunc | std::ios::binary);
    if (!out.is_open())
    {
        NS_LOG_WARN("WriteBusinessesToFile: failed to open temp file");
        return;
    }
    out << "time:" << simTimeSec << "\n";
    out << serializedData << "\n"; // 确保末尾有换行符
    out.flush();
    
    // 强制同步到磁盘（对网络文件系统很重要）
    if (out.rdbuf())
    {
        out.rdbuf()->pubsync();
    }
    out.close();

    // 验证临时文件大小
    std::error_code ec;
    auto tmpSize = std::filesystem::file_size(tmpPath, ec);
    if (!ec && tmpSize != expectedSize)
    {
        NS_LOG_WARN("WriteBusinessesToFile: temp file size mismatch: expected " 
                    << expectedSize << ", got " << tmpSize);
    }

    // 原子重命名（在网络文件系统上可能不是完全原子的，但通常是最佳实践）
    std::filesystem::rename(tmpPath, finalPath, ec);
    if (ec)
    {
        NS_LOG_WARN("WriteBusinessesToFile: rename failed: " << ec.message());
        return;
    }
    
    // 强制同步文件系统（对网络文件系统很重要）
    #if defined(__unix__) || defined(__linux__) || defined(__APPLE__)
    sync();
    #endif
    
    std::cout << "MPI进程 " << MpiInterface::GetSystemId()
              << " 写入文件完成，数据: " << serializedData 
              << ", 文件大小: " << expectedSize << std::endl << std::flush;
}

void
NoccManagerHelper::ScheduleReadBusinessesFromFile(const Time& delay, int expectedTimeSec)
{
    if (m_fileReadScheduled)
    {
        return;
    }
    m_fileReadScheduled = true;
    Simulator::Schedule(delay, &NoccManagerHelper::ReadBusinessesFromFile, this, expectedTimeSec);
}

void
NoccManagerHelper::ReadBusinessesFromFile(int expectedTimeSec)
{
    m_fileReadScheduled = false;
    uint32_t systemId = MpiInterface::GetSystemId();
    
    if (m_lastFileTime == expectedTimeSec)
    {
        std::cout << "MPI进程 " << systemId << " 已读取过该时间的数据，跳过" 
                  << std::endl << std::flush;
        return;
    }

    // 检查文件是否存在和文件大小（对网络文件系统很重要）
    std::error_code ec;
    if (!std::filesystem::exists("scratch/mpi_paths.txt", ec))
    {
        std::cout << "MPI进程 " << systemId << " 文件不存在，0.2秒后重试..." 
                  << std::endl << std::flush;
        ScheduleReadBusinessesFromFile(Seconds(0.1), expectedTimeSec);
        return;
    }
    
    // 检查文件大小，如果文件太小（小于时间戳行的最小长度），说明文件可能还在写入
    auto fileSize = std::filesystem::file_size("scratch/mpi_paths.txt", ec);
    size_t minExpectedSize = std::string("time:").length() + 
                             std::to_string(expectedTimeSec).length() + 1; // 至少要有时间戳行
    if (!ec && fileSize < minExpectedSize)
    {
        std::cout << "MPI进程 " << systemId << " 文件大小太小 (" << fileSize 
                  << " < " << minExpectedSize << ")，可能还在写入，0.2秒后重试..." 
                  << std::endl << std::flush;
        ScheduleReadBusinessesFromFile(Seconds(0.2), expectedTimeSec);
        return;
    }

    std::ifstream in("scratch/mpi_paths.txt", std::ios::binary);
    if (!in.is_open())
    {
        std::cout << "MPI进程 " << systemId << " 无法打开文件，0.2秒后重试..." 
                  << std::endl << std::flush;
        ScheduleReadBusinessesFromFile(Seconds(0.2), expectedTimeSec);
        return;
    }

    std::string header;
    if (!std::getline(in, header))
    {
        std::cout << "MPI进程 " << systemId << " 无法读取文件头，0.2秒后重试..." 
                  << std::endl << std::flush;
        in.close();
        ScheduleReadBusinessesFromFile(Seconds(0.2), expectedTimeSec);
        return;
    }

    int fileTime = -1;
    if (header.rfind("time:", 0) == 0)
    {
        try
        {
            fileTime = std::stoi(header.substr(5));
        }
        catch (const std::exception&)
        {
            fileTime = -1;
        }
    }

    std::cout << "MPI进程 " << systemId << " 读取到文件时间: " << fileTime 
              << ", 期望时间: " << expectedTimeSec << ", 文件大小: " << fileSize 
              << std::endl << std::flush;

    if (fileTime != expectedTimeSec)
    {
        in.close();
        ScheduleReadBusinessesFromFile(Seconds(0.2), expectedTimeSec);
        return;
    }

    // 读取第二行（业务数据）
    std::string serialized;
    if (!std::getline(in, serialized))
    {
        std::cout << "MPI进程 " << systemId
                  << " 无法读取业务数据行，0.2秒后重试..." << std::endl << std::flush;
        in.close();
        ScheduleReadBusinessesFromFile(Seconds(0.2), expectedTimeSec);
        return;
    }
    in.close();
    
    // 验证数据完整性：如果数据为空或只有业务ID没有路径，则重试
    if (serialized.empty() || (serialized.find(':') != std::string::npos && 
                               serialized.find(';') == std::string::npos))
    {
        std::cout << "MPI进程 " << systemId
                  << " 读取的数据不完整: [" << serialized << "], 长度: " 
                  << serialized.length() << ", 0.2秒后重试..." 
                  << std::endl << std::flush;
        ScheduleReadBusinessesFromFile(Seconds(0.2), expectedTimeSec);
        return;
    }
    
    std::cout << "MPI进程 " << MpiInterface::GetSystemId()
              << " 从文件读取到的原始数据: [" << serialized << "], 长度: " 
              << serialized.length() << std::endl << std::flush;
    
    DeserializeBusinesses(serialized, m_acceptedBusinesses);
    m_lastFileTime = fileTime;
    std::cout << "MPI进程 " << MpiInterface::GetSystemId()
              << " 从文件读取业务路径，共 " << m_acceptedBusinesses.size() << " 条业务"
              << std::endl << std::flush;
    StagePendingBusinesses(m_acceptedBusinesses);
}

bool
NoccManagerHelper::IsAsyncBroadcastInProgress() const
{
    return m_asyncBcastInProgress;
}

bool
NoccManagerHelper::IsAsyncBroadcastDone() const
{
    return m_asyncBcastDone;
}

void
NoccManagerHelper::ClearAsyncBroadcastState()
{
    m_asyncBcastInProgress = false;
    m_asyncBcastDone = false;
    m_asyncBcastPollScheduled = false;
    m_asyncBcastScheduled = false;
    m_asyncBcastStage = AsyncBcastStage::None;
    m_asyncBcastLength = 0;
    m_asyncBcastBuffer.clear();
    m_asyncBcastLenReq = MPI_REQUEST_NULL;
    m_asyncBcastDataReq = MPI_REQUEST_NULL;
}

void
NoccManagerHelper::StartAsyncBroadcast()
{
    if (!MpiInterface::IsEnabled() || m_asyncBcastInProgress)
    {
        return;
    }

    uint32_t systemId = MpiInterface::GetSystemId();
    m_asyncBcastInProgress = true;
    m_asyncBcastDone = false;
    m_asyncBcastScheduled = false;
    m_asyncBcastStage = AsyncBcastStage::Length;
    m_asyncBcastLength = 0;
    m_asyncBcastBuffer.clear();

    if (systemId == 0)
    {
        std::string serializedData = SerializeBusinesses(m_acceptedBusinesses);
        m_asyncBcastLength = static_cast<int>(serializedData.size());
        m_asyncBcastBuffer.assign(serializedData.begin(), serializedData.end());
    }

    MPI_Ibcast(&m_asyncBcastLength,
               1,
               MPI_INT,
               0,
               MpiInterface::GetCommunicator(),
               &m_asyncBcastLenReq);
    ScheduleBroadcastPoll();
}

void
NoccManagerHelper::ScheduleAsyncBroadcast(const Time& delay)
{
    if (!MpiInterface::IsEnabled() || m_asyncBcastInProgress || m_asyncBcastScheduled)
    {
        return;
    }
    m_asyncBcastScheduled = true;
    Simulator::Schedule(delay, &NoccManagerHelper::StartAsyncBroadcast, this);
}

void
NoccManagerHelper::ScheduleBroadcastPoll()
{
    if (m_asyncBcastPollScheduled)
    {
        return;
    }
    m_asyncBcastPollScheduled = true;
    Simulator::Schedule(MilliSeconds(50), &NoccManagerHelper::PollAsyncBroadcast, this);
}

void
NoccManagerHelper::PollAsyncBroadcast()
{
    m_asyncBcastPollScheduled = false;
    if (!MpiInterface::IsEnabled() || !m_asyncBcastInProgress)
    {
        return;
    }

    uint32_t systemId = MpiInterface::GetSystemId();
    int flag = 0;

    if (m_asyncBcastStage == AsyncBcastStage::Length)
    {
        MPI_Test(&m_asyncBcastLenReq, &flag, MPI_STATUS_IGNORE);
        if (!flag)
        {
            ScheduleBroadcastPoll();
            return;
        }

        if (systemId != 0 && m_asyncBcastLength > 0)
        {
            m_asyncBcastBuffer.resize(static_cast<size_t>(m_asyncBcastLength));
        }

        if (m_asyncBcastLength == 0)
        {
            m_asyncBcastStage = AsyncBcastStage::None;
            m_asyncBcastInProgress = false;
            m_asyncBcastDone = true;
            return;
        }

        MPI_Ibcast(m_asyncBcastBuffer.data(),
                   m_asyncBcastLength,
                   MPI_CHAR,
                   0,
                   MpiInterface::GetCommunicator(),
                   &m_asyncBcastDataReq);
        m_asyncBcastStage = AsyncBcastStage::Data;
        ScheduleBroadcastPoll();
        return;
    }

    if (m_asyncBcastStage == AsyncBcastStage::Data)
    {
        MPI_Test(&m_asyncBcastDataReq, &flag, MPI_STATUS_IGNORE);
        if (!flag)
        {
            ScheduleBroadcastPoll();
            return;
        }

        if (systemId != 0)
        {
            std::string serialized(m_asyncBcastBuffer.begin(), m_asyncBcastBuffer.end());
            DeserializeBusinesses(serialized, m_acceptedBusinesses);
            std::cout << "进程 " << systemId << " 接收到广播的业务路径数据，共 "
                      << m_acceptedBusinesses.size() << " 条业务" << std::endl;
            StagePendingBusinesses(m_acceptedBusinesses);
        }

        m_asyncBcastStage = AsyncBcastStage::None;
        m_asyncBcastInProgress = false;
        m_asyncBcastDone = true;
        return;
    }
}

// MPI广播业务路径数据（异步Ibcast）
void
NoccManagerHelper::BroadcastBusinessPaths()
{
    if (MpiInterface::IsEnabled() && MpiInterface::GetSystemId() == 0)
    {
        std::cout << "MPI进程 " << MpiInterface::GetSystemId()
                  << " 启动异步广播, 业务数: " << m_acceptedBusinesses.size() << std::endl;
        StartAsyncBroadcast();
    }
}

// 接收广播的业务路径数据（异步Ibcast）
void
NoccManagerHelper::ReceiveBroadcastBusinessPaths()
{
    if (MpiInterface::IsEnabled() && MpiInterface::GetSystemId() != 0)
    {
        std::cout << "MPI进程 " << MpiInterface::GetSystemId()
                  << " 启动异步接收广播数据" << std::endl;
        ScheduleAsyncBroadcast(Seconds(0.5));
    }
}

void NoccManagerHelper::SendToPythonLBBD(AlgorithmInputDataLBBD inputData,
    const std::string& goServerIp,
    uint16_t ns3ClientPort)
{
    std::string jsonData = nlohmann::json(inputData).dump(4);
    std::cout << "正在向 Python 服务器发送 JSON 数据..." << std::endl;
    std::cout << "尝试连接到 Python 服务器，地址为 " << goServerIp << ":" << ns3ClientPort << std::endl;

    // 记录到交互文件
    if (!m_interactionOutputFile.empty()) {
        std::ofstream out(m_interactionOutputFile, std::ios::app);
        if (out.is_open()) {
            out << "发送算法数据到Python服务器" << std::endl;
            out << "算法类型: " << inputData.Algo_Type << std::endl;
            out << "轨道数: " << inputData.orbitNum << ", 每轨卫星数: " << inputData.orbitSat << std::endl;
            out << "当前时间: " << inputData.CurrentTime << "秒" << std::endl;
            out << "业务数量: " << inputData.Businesses.size() << std::endl;
            out << "图节点数量: " << inputData.Graph.size() << std::endl;
            
            // 记录详细的业务信息
            out << "业务详细信息:" << std::endl;
            out << "发送给Python的业务数量: " << inputData.Businesses.size() << std::endl;
            for (const auto& business : inputData.Businesses) {
                out << "  业务ID: " << business.BusinessID 
                    << ", 源节点: " << business.SourceUserID 
                    << ", 目标节点: " << business.DestinationUserID 
                    << ", 权重: " << business.BusinessWeight 
                    << ", 带宽: " << business.BusinessBandwidth << std::endl;
            }
            
            // 记录图结构信息（仅记录节点数量，不输出详细连接）
            out << "图结构信息: 节点数量=" << inputData.Graph.size() << std::endl;
            out.close();
        }
    }
    
    auto PythonClient = std::make_shared<NrmTcpClient>();
    if (PythonClient->Connect(goServerIp, ns3ClientPort)) {
        if (PythonClient->SendJson(jsonData)) {
            std::cout << "已成功将 InputData JSON 发送到 Python 服务器。" << std::endl;
            // 记录成功信息
            if (!m_interactionOutputFile.empty()) {
                std::ofstream out(m_interactionOutputFile, std::ios::app);
                if (out.is_open()) {
                    out << "算法数据发送成功" << std::endl;
                    out.close();
                }
            }
        } else {
            std::cout << "向 Python 服务器发送 JSON 数据失败。" << std::endl;
            // 记录失败信息
            if (!m_interactionOutputFile.empty()) {
                std::ofstream out(m_interactionOutputFile, std::ios::app);
                if (out.is_open()) {
                    out << "算法数据发送失败" << std::endl;
                    out.close();
                }
            }
        }
        Simulator::Schedule(Seconds(3.0), [PythonClient]() {
            std::cout << "正在关闭与 Python 服务器的客户端连接。" << std::endl;
            PythonClient->Close();
        });
    } else {
        std::cout << "无法连接到 Python 服务器。" << std::endl;
        // 记录连接失败信息
        if (!m_interactionOutputFile.empty()) {
            std::ofstream out(m_interactionOutputFile, std::ios::app);
            if (out.is_open()) {
                out << "无法连接到Python服务器" << std::endl;
                out.close();
            }
        }
    }
}

// 设置交互信息输出文件
void
NoccManagerHelper::SetInteractionOutputFile(const std::string& filePath)
{
    m_interactionOutputFile = filePath;
}

} // namespace ns3
