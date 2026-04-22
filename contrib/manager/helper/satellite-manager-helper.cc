//
// Created by kuxia on 24-11-7.
//

#include "satellite-manager-helper.h"

#include <sstream>

namespace ns3
{
NS_LOG_COMPONENT_DEFINE("SatelliteManager");
SatelliteManagerHelper::SatelliteManagerHelper()
{
    next_system_id = 0;
}

SatelliteManagerHelper::~SatelliteManagerHelper()
{
}

NodeContainer
SatelliteManagerHelper::GenerateSat(std::string TLE)
{
    NodeContainer Satellites;
    int count = 0;
    std::ifstream TLE_file(TLE);
    if (!TLE_file)
    {
        std::cout << "Failed to open file." << std::endl;
        return Satellites;
    }

    std::string line1;
    std::string line2;
    while (std::getline(TLE_file, line1) && std::getline(TLE_file, line2))
    {
        count++;
    }
    TLE_file.clear();
    TLE_file.seekg(0L, std::ios::beg);//将文件指针移动到文件开头
    Satellites.Create(count);
    MobilityHelper mobility;

    count = 0;
    while (std::getline(TLE_file, line1) && std::getline(TLE_file, line2))
    {
        Ptr<Satellite> satellite = CreateObject<Satellite>();
        satellite->SetTleInfo(line1, line2);
        mobility.SetMobilityModel("ns3::SatellitePositionMobilityModel",
                                  "SatellitePositionHelper",
                                  SatellitePositionHelperValue(SatellitePositionHelper(satellite)));
        mobility.Install(Satellites.Get(count));
        count++;
    }
    InternetStackHelper stack;
    stack.Install(Satellites);//安装互联网栈

    TLE_file.close();
    return Satellites;
}
//device顺序改成左右上下：先device再channel，原来的
NetDeviceContainer
SatelliteManagerHelper::GenerateLink(NodeContainer sat, uint32_t orbitNum, uint32_t satNum, uint32_t F)
{
    if (sat.GetN() != orbitNum * satNum)
    {
        NS_FATAL_ERROR(
            "The number of satellites is not equal to the number of satellites in each orbit.");
    }
    PointToPointHelper isl_helper;
    isl_helper.SetDeviceAttribute("DataRate", StringValue("10Gbps"));
    isl_helper.SetChannelAttribute("Delay", StringValue("100ms"));
    isl_helper.SetQueue("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize("10000p")));//droptail队列指的是丢弃队列，当队列满时丢弃新到达的包，10000p表示10000个包
    NetDeviceContainer isl_Devices;
    for (uint32_t i = 0; i < orbitNum; i++)
    {
        for (uint32_t j = 0; j < satNum; j++)
        {
//            isl_Devices.Add(isl_helper.Install(sat.Get(i * orbitNum + j),
//                                                    sat.Get(i * orbitNum + (j + 1) % satNum)));
            isl_Devices.Add(isl_helper.InstallDevices(sat.Get(i*satNum+j)));
            isl_Devices.Add(isl_helper.InstallDevices(sat.Get(i*satNum+j)));
            isl_Devices.Add(isl_helper.InstallDevices(sat.Get(i*satNum+j)));
            isl_Devices.Add(isl_helper.InstallDevices(sat.Get(i*satNum+j)));//每个卫星安装四个设备，分别是右、上、左、下
        }
    }
    int n = 0;
    for (uint32_t i = 0; i < orbitNum; i++){
        for(uint32_t j = 0; j < satNum; j++){
            uint32_t index = i * satNum + j;
            uint32_t isl_dev1_R = index * 4 + 1;//右设备索引
            uint32_t isl_dev1_U = index * 4 + 2;//上设备索引

            uint32_t Rindex;//右设备要连接的卫星索引
            uint32_t Uindex = i* satNum + (j +satNum- 1) % satNum;//上设备要连接的卫星索引
            if(i == orbitNum -1){
                Rindex = (i + 1 )% orbitNum * satNum + (j + F)% satNum;//最后一个轨道面+F
            }
            else{
                Rindex = (i + 1 )% orbitNum * satNum + j;
            }
            uint32_t isl_dev2_L = Rindex * 4 + 0;//待连接的卫星的左设备索引
            uint32_t isl_dev3_D = Uindex * 4 + 3;//待连接的卫星的下设备索引
            Ptr<PointToPointNetDevice> rdev1 = DynamicCast<PointToPointNetDevice>(isl_Devices.Get(isl_dev1_R));
            Ptr<PointToPointNetDevice> udev1 = DynamicCast<PointToPointNetDevice>(isl_Devices.Get(isl_dev1_U));
            Ptr<PointToPointNetDevice> ldev2 = DynamicCast<PointToPointNetDevice>(isl_Devices.Get(isl_dev2_L));
            Ptr<PointToPointNetDevice> ddev3 = DynamicCast<PointToPointNetDevice>(isl_Devices.Get(isl_dev3_D));
            isl_helper.AttachChannel(rdev1,ldev2);
            isl_helper.AttachChannel(udev1,ddev3);
            n = n+2;//连接了两对设备
        }
    }
    InternetStackHelper stack;
    stack.Install(sat);
    return isl_Devices;
}
NetDeviceContainer
SatelliteManagerHelper::GenerateLink(NodeContainer sat,ConstellationConfig& constellation)
{
    if (sat.GetN() != constellation.orbitNum * constellation.orbitSat)
    {
        NS_FATAL_ERROR(
            "The number of satellites is not equal to the number of satellites in each orbit.");
    }
    PointToPointHelper isl_helper;
    isl_helper.EnableDistanceBasedDelay();
    isl_helper.SetDeviceAttribute("DataRate", DataRateValue(constellation.commParams.islRate));
    isl_helper.SetChannelAttribute("Delay", StringValue("1ms"));
    isl_helper.SetQueue("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize("100000p")));
    NetDeviceContainer isl_Devices;

    for (uint32_t i = 0; i < constellation.orbitNum; i++)
    {
        for (uint32_t j = 0; j < constellation.orbitSat; j++)
        {
//            isl_Devices.Add(isl_helper.Install(sat.Get(i * orbitNum + j),
//                                                    sat.Get(i * orbitNum + (j + 1) % satNum)));
            if(constellation.orbitSat > 1 && constellation.ISL_Inner_Orbit)//面内卫星数大于1且面内链路为真
            {
                isl_Devices.Add(isl_helper.Install(sat.Get(i*constellation.orbitSat+j),sat.Get(i*constellation.orbitSat+(j+1)%constellation.orbitSat)));
                uint32_t nodeIdA = sat.Get(i*constellation.orbitSat+j)->GetId();
                uint32_t nodeIdB = sat.Get(i*constellation.orbitSat+(j+1)%constellation.orbitSat)->GetId();
                EnsurePortMapsSize(nodeIdA);
                EnsurePortMapsSize(nodeIdB);
                EnsureNeighborPortMapsSize(nodeIdA);
                EnsureNeighborPortMapsSize(nodeIdB);
                uint32_t portA = m_portMaps[nodeIdA].size();
                uint32_t portB = m_portMaps[nodeIdB].size();
                m_portMaps[nodeIdA][DOWN] = portA;
                m_portMaps[nodeIdB][UP] = portB;
                m_neighborPortMaps[nodeIdA][nodeIdB] = portA;
                m_neighborPortMaps[nodeIdB][nodeIdA] = portB;
            }
            
            if(constellation.orbitNum > 1 && constellation.ISL_Inter_Orbit)//轨道数大于1且轨道间链路为真
            {
                isl_Devices.Add(isl_helper.Install(sat.Get(i*constellation.orbitSat+j),sat.Get((i+1)%constellation.orbitNum*constellation.orbitSat+j)));
                uint32_t nodeIdA = sat.Get(i*constellation.orbitSat+j)->GetId();
                uint32_t nodeIdB = sat.Get((i+1)%constellation.orbitNum*constellation.orbitSat+j)->GetId();
                EnsurePortMapsSize(nodeIdA);
                EnsurePortMapsSize(nodeIdB);
                EnsureNeighborPortMapsSize(nodeIdA);
                EnsureNeighborPortMapsSize(nodeIdB);
                uint32_t portA = m_portMaps[nodeIdA].size();
                uint32_t portB = m_portMaps[nodeIdB].size();
                m_portMaps[nodeIdA][RIGHT] = portA;
                m_portMaps[nodeIdB][LEFT] = portB;
                m_neighborPortMaps[nodeIdA][nodeIdB] = portA;
                m_neighborPortMaps[nodeIdB][nodeIdA] = portB;
            }
        }
    }
    InternetStackHelper stack;
    stack.Install(sat);
    return isl_Devices;
}
NetDeviceContainer
SatelliteManagerHelper::Generate8Link(NodeContainer sat, uint32_t orbitNum = 8, uint32_t satNum = 1)
{
    if (sat.GetN() != orbitNum * satNum)
    {
        NS_FATAL_ERROR(
            "The number of satellites is not equal to the number of satellites in each orbit.");
    }
    PointToPointHelper isl_helper;
    isl_helper.SetDeviceAttribute("DataRate", StringValue("100Mbps"));
    isl_helper.SetChannelAttribute("Delay", StringValue("100ms"));
    isl_helper.SetQueue("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize("10000p")));
    NetDeviceContainer isl_Devices;
    for (uint32_t i = 0; i < orbitNum; i++)
    {
            isl_Devices.Add(isl_helper.Install(sat.Get(i),
                                               sat.Get((i+1)% 8)));

    }
    InternetStackHelper stack;
    stack.Install(sat);
    return isl_Devices;
}
Ipv4InterfaceContainer
SatelliteManagerHelper::AssignISLIP(NetDeviceContainer isl, Ipv4AddressHelper address)
{
    Ipv4InterfaceContainer islInterface;
    islInterface = address.Assign(isl);
    NS_LOG_INFO("成功分配isl IP！");
    
    return islInterface;
}
void
SatelliteManagerHelper::AssignSystemId(NodeContainer sat,uint32_t orbitnum,uint32_t satnum_per_orbit,uint32_t systemnum,uint32_t system_id_offset)
{
    uint32_t satnum_in_one_system = orbitnum * satnum_per_orbit / systemnum;//每个系统中的卫星数,这里的系统指的是按照轨道数和面内卫星数分割的子网
    uint32_t origin_system_id = next_system_id ; // 记录原始系统ID，用于后续比较
    for(uint32_t i = 0; i < sat.GetN(); i++)
    {
        sat.Get(i)->SetAttribute("SystemId", UintegerValue(next_system_id + system_id_offset));
        if((i+1) % satnum_in_one_system == 0)
            next_system_id++;
    }

    if(next_system_id == origin_system_id + uint32_t(sat.GetN()/satnum_in_one_system))
    {
        NS_LOG_INFO("系统ID分配成功！");
    }
    else if(next_system_id == origin_system_id + uint32_t(sat.GetN()/satnum_in_one_system) - 1)
    {
        // 可能存在最后一个子网卫星数不足的情况，需要手动更改下一个待分配的系统ID
        next_system_id++;
        NS_LOG_INFO("系统ID分配成功！");
    }
    else
    {
        NS_LOG_ERROR("系统ID分配失败！");
    }

    // for(uint32_t i = 0; i < sat.GetN(); i++)
    // {
    //     uint32_t system_id = (i % satnum_per_orbit) / (satnum_per_orbit / systemnum);
    //     sat.Get(i)->SetAttribute("SystemId", UintegerValue(system_id));

    // }
    
}

NetDeviceContainer
SatelliteManagerHelper::GenerateSGW(NodeContainer sat, CrossDomainGateway crossGateway)//生成跨星座网关设备
{
    NetDeviceContainer sgw_Devices;
    PointToPointHelper isl_helper;
    for(uint32_t i = 0; i < crossGateway.positions.size(); i++)
    {
        isl_helper.SetDeviceAttribute("DataRate", DataRateValue(crossGateway.bandwidths[i]));
        sgw_Devices.Add(isl_helper.InstallDevices(sat.Get(crossGateway.positions[i])));
    }
    return sgw_Devices;
}

NetDeviceContainer
SatelliteManagerHelper::GenerateSGWFromFile(NodeContainer sat, std::string sgw_file, int line_index)
{
    std::ifstream file(sgw_file);
    std::string line;
    std::vector<std::vector<int>> sgw_positions;

    if (!file.is_open())
    {
        std::cerr << "无法打开文件: " << sgw_file << std::endl;
        return NetDeviceContainer();
    }

    while (std::getline(file, line))
    {
        std::vector<int> row;
        std::istringstream iss(line);
        int value;
        while (iss >> value)
        {
            row.push_back(value);
        }
        if (!row.empty())
        {
            sgw_positions.push_back(row);
        }
    }

    file.close();

    if (line_index < 0 || line_index >= static_cast<int>(sgw_positions.size()))
    {
        std::cerr << "行索引超出范围: " << line_index << std::endl;
        return NetDeviceContainer();
    }

    NetDeviceContainer sgw_Devices;
    PointToPointHelper isl_helper;
    isl_helper.SetDeviceAttribute("DataRate", StringValue("1Gbps"));
    isl_helper.SetChannelAttribute("Delay", StringValue("100ms"));
    isl_helper.SetQueue("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize("10000p")));
    isl_helper.EnableDistanceBasedDelay();

    const std::vector<int>& positions = sgw_positions[line_index];
    for (int position : positions)
    {
        if (position >= 0 && position < static_cast<int>(sat.GetN()))
        {
            sgw_Devices.Add(isl_helper.InstallDevices(sat.Get(position)));
            NS_LOG_INFO("创建SGW设备连接到卫星 " << position);
        }
        else
        {
            NS_LOG_WARN("SGW位置 " << position << " 超出卫星范围，跳过");
        }
    }

    return sgw_Devices;
}

NetDeviceContainer
SatelliteManagerHelper::GenerateSGWFromFile(
    NodeContainer sat,
    std::string sgw_file,
    int line_index,
    const std::vector<std::pair<uint32_t, uint32_t>>& connections)
{
    std::ifstream file(sgw_file);
    std::string line;
    std::vector<std::vector<int>> sgw_positions;
    std::unordered_map<uint32_t, uint32_t> sgw_port_index;
    std::unordered_map<uint32_t, uint32_t> sgw_port_count;

    if (!file.is_open())
    {
        std::cerr << "无法打开文件: " << sgw_file << std::endl;
        return NetDeviceContainer();
    }

    while (std::getline(file, line))
    {
        std::vector<int> row;
        std::istringstream iss(line);
        int value;
        while (iss >> value)
        {
            row.push_back(value);
        }
        if (!row.empty())
        {
            sgw_positions.push_back(row);
        }
    }

    file.close();

    if (line_index < 0 || line_index >= static_cast<int>(sgw_positions.size()))
    {
        std::cerr << "行索引超出范围: " << line_index << std::endl;
        return NetDeviceContainer();
    }

    NetDeviceContainer sgw_Devices;
    PointToPointHelper isl_helper;
    isl_helper.SetDeviceAttribute("DataRate", StringValue("1Gbps"));
    isl_helper.SetChannelAttribute("Delay", StringValue("100ms"));
    isl_helper.SetQueue("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize("10000p")));
    isl_helper.EnableDistanceBasedDelay();

    const std::vector<int>& positions = sgw_positions[line_index];
    for (int position : positions)
    {
        if (position >= 0 && position < static_cast<int>(sat.GetN()))
        {
            sgw_Devices.Add(isl_helper.InstallDevices(sat.Get(position)));
            uint32_t nodeId = sat.Get(position)->GetId();
            EnsurePortMapsSize(nodeId);
            EnsureNeighborPortMapsSize(nodeId);
            uint32_t base = m_portMaps[nodeId].size();
            uint32_t count = sgw_port_count[nodeId];
            sgw_port_index[nodeId] = base + count;
            sgw_port_count[nodeId] = count + 1;
            NS_LOG_INFO("创建SGW设备连接到卫星 " << position);
        }
        else
        {
            NS_LOG_WARN("SGW位置 " << position << " 超出卫星范围，跳过");
        }
    }

    for (const auto& connection : connections)
    {
        uint32_t sat1_id = connection.first;
        uint32_t sat2_id = connection.second;
        if (sat1_id < sat.GetN() && sat2_id < sat.GetN())
        {
            Ptr<Node> node1 = sat.Get(sat1_id);
            Ptr<Node> node2 = sat.Get(sat2_id);

            Ptr<PointToPointNetDevice> device1 = nullptr;
            for (int i = node1->GetNDevices() - 1; i >= 0; i--)
            {
                Ptr<NetDevice> device = node1->GetDevice(i);
                device1 = DynamicCast<PointToPointNetDevice>(device);
                if (device1)
                {
                    break;
                }
            }

            Ptr<PointToPointNetDevice> device2 = nullptr;
            for (int i = node2->GetNDevices() - 1; i >= 0; i--)
            {
                Ptr<NetDevice> device = node2->GetDevice(i);
                device2 = DynamicCast<PointToPointNetDevice>(device);
                if (device2)
                {
                    break;
                }
            }

            if (device1 && device2)
            {
                isl_helper.AttachChannel(device1, device2);
                uint32_t nodeId1 = node1->GetId();
                uint32_t nodeId2 = node2->GetId();
                auto it1 = sgw_port_index.find(nodeId1);
                auto it2 = sgw_port_index.find(nodeId2);
                if (it1 != sgw_port_index.end() && it2 != sgw_port_index.end())
                {
                    EnsureNeighborPortMapsSize(nodeId1);
                    EnsureNeighborPortMapsSize(nodeId2);
                    m_neighborPortMaps[nodeId1][nodeId2] = it1->second;
                    m_neighborPortMaps[nodeId2][nodeId1] = it2->second;
                }
                NS_LOG_INFO("建立SGW连接: 卫星 " << sat1_id << " <-> 卫星 " << sat2_id);
            }
            else
            {
                NS_LOG_WARN("无法建立SGW连接: 卫星 " << sat1_id << " <-> 卫星 "
                             << sat2_id << " - 缺少 p2p 设备");
            }
        }
        else
        {
            NS_LOG_WARN("SGW连接关系中的卫星ID无效: " << sat1_id << " <-> " << sat2_id);
        }
    }

    return sgw_Devices;
}

std::vector<std::map<Direction, uint32_t>>
SatelliteManagerHelper::GetPortMaps()
{
    return m_portMaps;
}

std::vector<std::unordered_map<uint32_t, uint32_t>>
SatelliteManagerHelper::GetNeighborPortMaps()
{
    return m_neighborPortMaps;
}

void
SatelliteManagerHelper::EnsurePortMapsSize(uint32_t nodeId)
{
    if (m_portMaps.size() <= nodeId)
    {
        m_portMaps.resize(nodeId + 1);
    }
}

void
SatelliteManagerHelper::EnsureNeighborPortMapsSize(uint32_t nodeId)
{
    if (m_neighborPortMaps.size() <= nodeId)
    {
        m_neighborPortMaps.resize(nodeId + 1);
    }
}

void
SatelliteManagerHelper::GenerateSGWLink(NodeContainer sat, Graph graph)
{
    // 创建 PointToPointHelper 用于管理链路
    PointToPointHelper p2pHelper;
    p2pHelper.SetDeviceAttribute("DataRate", StringValue("10Gbps"));
    p2pHelper.SetChannelAttribute("Delay", StringValue("100ms"));
    p2pHelper.SetQueue("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize("10000p")));
    
    // 遍历图中的所有节点
    for (int nodeId = 0; nodeId < graph.size(); nodeId++)
    {
        // 获取当前节点的所有邻居
        const auto& neighbors = graph.getNeighbors(nodeId);
        
        for (const auto& neighbor : neighbors)
        {
            int neighborId = neighbor.first;
            double distance = neighbor.second;
            
            // 避免重复连接（只处理 nodeId < neighborId 的情况）
            if (nodeId >= neighborId)
            {
                continue;
            }
            
            // 检查节点ID是否在卫星节点范围内
            if (nodeId < static_cast<int>(sat.GetN()) && neighborId < static_cast<int>(sat.GetN()))
            {
                // 获取对应的卫星节点
                Ptr<Node> nodeA = sat.Get(nodeId);
                Ptr<Node> nodeB = sat.Get(neighborId);
                
                // 查找节点A的最后一个 PointToPointNetDevice
                Ptr<PointToPointNetDevice> deviceA = nullptr;
                for (int i = nodeA->GetNDevices() - 1; i >= 0; i--)//从后往前遍历节点A的设备
                {
                    Ptr<NetDevice> device = nodeA->GetDevice(i);
                    deviceA = DynamicCast<PointToPointNetDevice>(device);//将设备转换为PointToPointNetDevice，是因为只有PointToPointNetDevice才能建立连接
                    if (deviceA)//如果找到了最后一个p2p设备，则跳出循环
                    {
                        break; 
                    }
                }
                
                // 查找节点B的最后一个 PointToPointNetDevice
                Ptr<PointToPointNetDevice> deviceB = nullptr;
                for (int i = nodeB->GetNDevices() - 1; i >= 0; i--)
                {
                    Ptr<NetDevice> device = nodeB->GetDevice(i);
                    deviceB = DynamicCast<PointToPointNetDevice>(device);
                    if (deviceB)
                    {
                        break; // 找到最后一个 p2p 设备
                    }
                }
                
                // 如果两个节点都有 p2p 设备，则建立连接
                if (deviceA && deviceB)
                {
                    // 检查设备是否已经连接到通道
                    if (deviceA->GetChannel() || deviceB->GetChannel())
                    {
                        NS_LOG_INFO("设备已连接，将创建新通道覆盖旧连接");
                    }
                    
                    // 使用 AttachChannel 方法连接两个设备
                    // 如果设备已经连接，AttachChannel 会创建新的通道并覆盖旧的连接
                    p2pHelper.AttachChannel(deviceA, deviceB);
                    
                    NS_LOG_INFO("建立卫星链路: 卫星 " << nodeId << " <-> 卫星 " << neighborId 
                               << " (距离: " << distance << "m)");
                }
                else
                {
                    NS_LOG_WARN("无法建立卫星链路: 卫星 " << nodeId << " <-> 卫星 " << neighborId 
                               << " - 缺少 p2p 设备");
                }
            }
        }
    }
    
    NS_LOG_INFO("完成卫星链路建立，基于图的邻接表");
}

} // namespace ns3
