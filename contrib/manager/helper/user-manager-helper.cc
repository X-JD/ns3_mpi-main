#include "user-manager-helper.h"

#include "my-udp-client-server-helper.h"

#include "ns3/applications-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/traffic-control-module.h"

#include <cmath>
#include <fstream>
#include <random>

namespace ns3
{
NS_LOG_COMPONENT_DEFINE("UserManager");

UserManagerHelper::UserManagerHelper()
{
    this->m_end2end_ratio = 0.5;
    this->m_data_back_ratio = 0.5;
    this->m_total_user = 0;
    this->m_distribution_mode = uniform;
    this->m_gateway_num = 0;
    this->m_nocc_bps = DataRate("100Mbps");
    this->m_min_bps = DataRate("1Mbps");
    this->m_max_bps = DataRate("10Mbps");
    this->m_gateway_min_bps = DataRate("1Mbps");
    this->m_gateway_max_bps = DataRate("10Mbps");
    this->m_nocc_bps = DataRate("100Mbps");
    this->m_start_time = 0;
    this->m_end_time = 0;
    this->m_userLinkRate = DataRate("500Mbps"); // 默认用户链路速率500Mbps
    this->m_user_in_rank.resize(32);
}

void
UserManagerHelper::SetUserNum(double end2end_ratio,
                              double data_back_ratio,//数据回境业务比例
                              uint32_t bus_exp,//业务指数
                              uint32_t total_user,
                              DistributionMode mode)
{
    this->m_end2end_ratio = end2end_ratio;
    this->m_data_back_ratio = data_back_ratio;
    this->m_business_exp = bus_exp;
    this->m_total_user = total_user;
    this->m_distribution_mode = mode;
}

void
UserManagerHelper::SetUserDistribution(uint32_t total_user, DistributionMode mode)
{
    this->m_total_user = total_user;
    this->m_distribution_mode = mode;
}

void
UserManagerHelper::SetGate(double gateway_num, PosList gateway_pos)
{
    this->m_gateway_num = gateway_num;
    this->m_gateway_pos = gateway_pos;
}

void
UserManagerHelper::SetUserBps(DataRate min_bps, DataRate max_bps)
{
    this->m_min_bps = min_bps;
    this->m_max_bps = max_bps;
}

void
UserManagerHelper::SetGatewayBps(DataRate min_bps, DataRate max_bps)
{
    this->m_gateway_min_bps = min_bps;
    this->m_gateway_max_bps = max_bps;
    NS_LOG_INFO("SetGatewayBps: " << min_bps << " " << max_bps);
}

void
UserManagerHelper::SetNOCCBps(DataRate bps)
{
    this->m_nocc_bps = bps;
}

void
UserManagerHelper::SetBusinessTime(double start_time, double end_time)
{
    this->m_start_time = start_time;
    this->m_end_time = end_time;
}

void
UserManagerHelper::SetUserPosList(std::vector<std::vector<double>> posList)
{
    m_user_pos_list = posList;
    m_use_pos_list = true;
}

void
UserManagerHelper::SetUserLinkRate(DataRate rate)
{
    this->m_userLinkRate = rate;
}

NodeContainer
UserManagerHelper::GenerateUser()
{
    NodeContainer user;
    user.Create(this->m_total_user);
    MobilityHelper mobility;
    mobility.SetMobilityModel("ns3::ConstantPositionMobilityModel");
    Ptr<ListPositionAllocator> positionAlloc = CreateObject<ListPositionAllocator>();
    std::ofstream outFile("user_positions.txt");
    if (!outFile.is_open())
    {
        std::cerr << "Failed to open file for writing user positions." << std::endl;
        return user;
    }
    if (m_use_pos_list && m_user_pos_list.size() >= this->m_total_user)
    {
        // 按列表生成
        for (uint32_t i = 0; i < this->m_total_user; i++)
        {
            auto pos = LLAToECEF(m_user_pos_list[i][0], m_user_pos_list[i][1], m_user_pos_list[i][2]);//将经纬度高度转换为ECEF坐标，ECEF坐标指的是地心地固坐标系，原点为地球质心，x轴指向格林尼治子午线与赤道的交点，y轴指向北极，z轴指向地球赤道面与地球自转轴的交点
            std::string name = "user_" + std::to_string(i);
            Ptr<GroundStation> gs;
            double x = pos.x;
            double y = pos.y;
            double z = pos.z;
            gs = CreateObject<GroundStation>(i + 1, name, Vector(x, y, z), 10);//创建地面站对象，并设置地面站ID、名称、位置、最小角度，+1是因为地面站ID从1开始
            user.Get(i)->AggregateObject(gs);
            positionAlloc->Add(Vector(x, y, z));
            outFile << "User " << i << ": (" << x << ", " << y << ", " << z << ")" << std::endl;
        }
    }
    else
    {
        // 随机生成
        randomLLA(-180, 180, -50, 50, 0, 5000);
        for (uint32_t i = 0; i < this->m_total_user; i++)
        {
            std::string name = "user_" + std::to_string(i);
            Ptr<GroundStation> gs;
            double x = m_user_pos[i].x;
            double y = m_user_pos[i].y;
            double z = m_user_pos[i].z;
            gs = CreateObject<GroundStation>(i + 1, name, Vector(x, y, z), 10);
            user.Get(i)->AggregateObject(gs);
            positionAlloc->Add(Vector(x, y, z));
            outFile << "User " << i << ": (" << x << ", " << y << ", " << z << ")" << std::endl;
        }
    }
    mobility.SetPositionAllocator(positionAlloc);
    mobility.Install(user);
    InternetStackHelper stack;
    stack.Install(user);
    NS_LOG_INFO("\n成功创建地面用户！");
    for (uint32_t i = 0; i < this->m_total_user; i++)
    {
        NS_LOG_INFO("Ground Station " << i << " is set at "
                                      << user.Get(i)->GetObject<MobilityModel>()->GetPosition());
    }
    return user;
}

NodeContainer
UserManagerHelper::GenerateGateway()
{
    NodeContainer GatewayStation;
    GatewayStation.Create(this->m_gateway_num);
    Ptr<ListPositionAllocator> positionAlloc = CreateObject<ListPositionAllocator>();
    MobilityHelper mobility;
    mobility.SetMobilityModel("ns3::ConstantPositionMobilityModel");
    for (uint32_t i = 0; i < this->m_gateway_num; i++)
    {
        std::string name = "gateway_" + std::to_string(i);
        Ptr<GroundStation> gs;
        auto pos = LLAToECEF(m_gateway_pos[i].x, m_gateway_pos[i].y, m_gateway_pos[i].z);
        gs = CreateObject<GroundStation>(i + 1, name, pos, 10.0);//10.0是默认最小仰角
        GatewayStation.Get(i)->AggregateObject(gs);
        positionAlloc->Add(pos);
    }
    mobility.SetPositionAllocator(positionAlloc);
    mobility.Install(GatewayStation);
    InternetStackHelper stack;
    stack.Install(GatewayStation);
    NS_LOG_INFO("\n成功创建信关站！");
    for (uint32_t i = 0; i < this->m_gateway_num; i++)
    {
        NS_LOG_INFO("GATEWAY " << i << " is set at "
                               << GatewayStation.Get(i)->GetObject<MobilityModel>()->GetPosition());
    }
    return GatewayStation;
}

NodeContainer
UserManagerHelper::GenerateNOCC(double lon, double lat, double hei)
{
    auto pos = LLAToECEF(lon, lat, hei);
    NodeContainer nocc;
    nocc.Create(1);
    Ptr<ListPositionAllocator> positionAlloc = CreateObject<ListPositionAllocator>();
    positionAlloc->Add(pos);
    MobilityHelper mobility;
    mobility.SetMobilityModel("ns3::ConstantPositionMobilityModel");
    mobility.SetPositionAllocator(positionAlloc);
    mobility.Install(nocc);
    InternetStackHelper stack;
    stack.Install(nocc);
    NS_LOG_INFO("\n成功创建NOCC！");
    NS_LOG_INFO("NOCC is set at " << nocc.Get(0)->GetObject<MobilityModel>()->GetPosition());
    return nocc;
}

NetDeviceContainer
UserManagerHelper::GenerateGSLLink(ns3::NodeContainer satellite,
                                   ns3::NodeContainer user,
                                   ns3::NodeContainer gateway)
{
    GSLHelper gsl;
    gsl.SetDeviceAttribute("DataRate", DataRateValue(DataRate("2000Mbps")));
    gsl.SetChannelAttribute("PropagationSpeed", DoubleValue(299792458.0));
    gsl.SetQueue("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize("100000p")));
    std::vector<std::tuple<int32_t, double>> node_gsl_if_info;
    uint32_t count = satellite.GetN() + user.GetN() + gateway.GetN();
    for (uint32_t i = 0; i < count; i++)
    {
        if (i < satellite.GetN())
        {
            node_gsl_if_info.emplace_back(6, 1.0);//6是每个卫星的设备数,1.0是每个设备的数据速率
        }
        else
        {
            node_gsl_if_info.emplace_back(1, 1.0);//1是每个地面站的设备数,1.0是每个设备的数据速率
        }
    }
    NodeContainer gsnode;
    gsnode.Add(user);
    gsnode.Add(gateway);
    NetDeviceContainer gslDevices = gsl.Install(satellite, gsnode, node_gsl_if_info);

    // 为所有卫星设置downlink队列
    uint32_t queue_pool_size = 200;
    uint32_t queue_max_size = 10000;
    uint32_t slot_size = 150; // us
    uint32_t queue_count = 200;
    for (uint32_t i = 0; i < satellite.GetN(); i++)
    {
        for (uint32_t j = 0; j < 4; j++)
        {
            Ptr<DownlinkQueue<Packet>> downlinkQueue = new DownlinkQueue<Packet>(queue_pool_size,
                                                queue_max_size,
                                                slot_size,
                                                queue_count);
            Ptr<GSLNetDevice> gslNetDevice = DynamicCast<GSLNetDevice>(gslDevices.Get(i * 6 + j));//获取当前卫星的第j个设备
            gslNetDevice->has_downlink_queue = false;
            gslNetDevice->SetDownlinkQueue(downlinkQueue);
            // Simulator::Schedule(Seconds(0),
            //                     &DownlinkQueue<Packet>::GetThisSlotQueueIndexRR,
            //                     gslNetDevice->m_downlinkQueue);
        }
    }

    // 为所有用户设置统一链路速率
    for (uint32_t i = 0; i < user.GetN(); i++)
    {
        Ptr<GSLNetDevice> gslNetDevice =
            DynamicCast<GSLNetDevice>(gslDevices.Get(i + satellite.GetN() * 6));
        if (gslNetDevice)
        {
            gslNetDevice->SetDataRate(m_userLinkRate);
            gslNetDevice->Set_satellite(false);//Set_satellite函数设置设备是否为卫星设备
            // NS_LOG_INFO("用户 " << i << " 链路速率设置为: " << m_userLinkRate);
        }
    }

    // 设置信关站速率随机分布在最大最小之间
    for (uint32_t i = 0; i < gateway.GetN(); i++)
    {
        Ptr<GSLNetDevice> gslNetDevice =
            DynamicCast<GSLNetDevice>(gslDevices.Get(i + satellite.GetN() * 6 + user.GetN()));

        // 确保 m_gateway_max_bps 大于或等于 m_gateway_min_bps
        if (m_gateway_max_bps.GetBitRate() < m_gateway_min_bps.GetBitRate())
        {
            NS_LOG_ERROR("m_gateway_max_bps 小于 m_gateway_min_bps");
            continue;
        }

        // 计算数据速率
        double rate = m_gateway_min_bps.GetBitRate() +
                      (m_gateway_max_bps.GetBitRate() - m_gateway_min_bps.GetBitRate()) * rand() /
                          (RAND_MAX + 1.0);

        // 记录速率值
        NS_LOG_INFO("设置数据速率为: " << rate);

        gslNetDevice->SetDataRate(DataRate(rate));
        gslNetDevice->Set_satellite(false);
    }
    NS_LOG_INFO("成功创建链路！");
    InternetStackHelper stack;
    stack.Install(satellite);
    return gslDevices;
}


NetDeviceContainer
UserManagerHelper::GenerateGSLLink2(ns3::NodeContainer satellite,
                                   ns3::NodeContainer user,
                                   ns3::NodeContainer gateway)
{
    GSLHelper gsl;
    gsl.SetDeviceAttribute("DataRate", DataRateValue(DataRate("2000Mbps")));
    gsl.SetChannelAttribute("PropagationSpeed", DoubleValue(299792458.0));
    gsl.SetQueue("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize("100000p")));
    std::vector<std::tuple<int32_t, double>> node_gsl_if_info;
    uint32_t count = satellite.GetN() + user.GetN() + gateway.GetN();
    for (uint32_t i = 0; i < count; i++)
    {
        if (i < satellite.GetN())
        {
            node_gsl_if_info.emplace_back(1, 1.0);//6是每个卫星的设备数,1.0是每个设备的数据速率
        }
        else
        {
            node_gsl_if_info.emplace_back(1, 1.0);//1是每个地面站的设备数,1.0是每个设备的数据速率
        }
    }
    NodeContainer gsnode;
    gsnode.Add(user);
    gsnode.Add(gateway);
    NetDeviceContainer gslDevices = gsl.Install(satellite, gsnode, node_gsl_if_info);

    // 为所有卫星设置downlink队列
    uint32_t queue_pool_size = 200;
    uint32_t queue_max_size = 10000;
    uint32_t slot_size = 150; // us
    uint32_t queue_count = 200;
    for (uint32_t i = 0; i < satellite.GetN(); i++)
    {
        for (uint32_t j = 0; j < 1; j++)
        {
            Ptr<DownlinkQueue<Packet>> downlinkQueue = new DownlinkQueue<Packet>(queue_pool_size,
                                                queue_max_size,
                                                slot_size,
                                                queue_count);
            Ptr<GSLNetDevice> gslNetDevice = DynamicCast<GSLNetDevice>(gslDevices.Get(i * 1 + j));//获取当前卫星的第j个设备
            gslNetDevice->has_downlink_queue = false;
            gslNetDevice->SetDownlinkQueue(downlinkQueue);
            // Simulator::Schedule(Seconds(0),
            //                     &DownlinkQueue<Packet>::GetThisSlotQueueIndexRR,
            //                     gslNetDevice->m_downlinkQueue);
        }
    }

    // 为所有用户设置统一链路速率
    for (uint32_t i = 0; i < user.GetN(); i++)
    {
        Ptr<GSLNetDevice> gslNetDevice =
            DynamicCast<GSLNetDevice>(gslDevices.Get(i + satellite.GetN() * 1));
        if (gslNetDevice)
        {
            gslNetDevice->SetDataRate(m_userLinkRate);
            gslNetDevice->Set_satellite(false);//Set_satellite函数设置设备是否为卫星设备
            // NS_LOG_INFO("用户 " << i << " 链路速率设置为: " << m_userLinkRate);
        }
    }

    // 设置信关站速率随机分布在最大最小之间
    for (uint32_t i = 0; i < gateway.GetN(); i++)
    {
        Ptr<GSLNetDevice> gslNetDevice =
            DynamicCast<GSLNetDevice>(gslDevices.Get(i + satellite.GetN() * 1 + user.GetN()));

        // 确保 m_gateway_max_bps 大于或等于 m_gateway_min_bps
        if (m_gateway_max_bps.GetBitRate() < m_gateway_min_bps.GetBitRate())
        {
            NS_LOG_ERROR("m_gateway_max_bps 小于 m_gateway_min_bps");
            continue;
        }

        // 计算数据速率
        double rate = m_gateway_min_bps.GetBitRate() +
                      (m_gateway_max_bps.GetBitRate() - m_gateway_min_bps.GetBitRate()) * rand() /
                          (RAND_MAX + 1.0);

        // 记录速率值
        NS_LOG_INFO("设置数据速率为: " << rate);

        gslNetDevice->SetDataRate(DataRate(rate));
        gslNetDevice->Set_satellite(false);
    }
    NS_LOG_INFO("成功创建链路！");
    InternetStackHelper stack;
    stack.Install(satellite);
    return gslDevices;
}

NetDeviceContainer
UserManagerHelper::GenerateGNLink(ns3::NodeContainer gateway, ns3::NodeContainer nocc)
{
    NetDeviceContainer devices;
    PointToPointHelper p2phelper;
    p2phelper.SetDeviceAttribute("DataRate", StringValue("10Gbps"));
    p2phelper.SetQueue("ns3::DropTailQueue", "MaxSize", QueueSizeValue(QueueSize("10000p")));

    auto nocc_pos = nocc.Get(0)->GetObject<MobilityModel>()->GetPosition();

    for (uint32_t i = 0; i < gateway.GetN(); i++)
    {
        auto gateway_pos = gateway.Get(i)->GetObject<MobilityModel>()->GetPosition();
        double distance = CalculateDistance(nocc_pos, gateway_pos);

        // Calculate delay based on distance (assuming speed of light in fiber is roughly 2x10^8
        // m/s)
        std::ostringstream delayStr;
        delayStr << (distance / 300000.0) << "ms"; // convert distance to delay

        // Set channel attribute delay based on distance
        p2phelper.SetChannelAttribute("Delay", StringValue(delayStr.str()));

        // Install devices on the gateway and `nocc`
        NetDeviceContainer linkDevices = p2phelper.Install(gateway.Get(i), nocc.Get(0));
        devices.Add(linkDevices);
    }

    return devices;
}

Ipv4InterfaceContainer
UserManagerHelper::AssignGSLIp(NetDeviceContainer gsl, Ipv4AddressHelper address)
{
    TrafficControlHelper tch_gsl;
    tch_gsl.SetRootQueueDisc("ns3::FifoQueueDisc",//FifoQueueDisc是先进先出队列，当队列满时丢弃新到达的包
                             "MaxSize",
                             QueueSizeValue(QueueSize("1000000p")));
    Ipv4InterfaceContainer gslInterface;
    gslInterface = address.Assign(gsl);

    TrafficControlHelper tch_uninstaller;
    for (uint32_t i = 0; i < gsl.GetN(); i++)
    {
        tch_uninstaller.Uninstall(gsl.Get(i));
    }
    NS_LOG_INFO("成功分配gsl IP！");
    return gslInterface;
}

Ipv4InterfaceContainer
UserManagerHelper::AssignGNLIp(ns3::NetDeviceContainer gnl, ns3::Ipv4AddressHelper address)
{
    Ipv4InterfaceContainer gatewayInterface;
    gatewayInterface = address.Assign(gnl);

    // 添加调试信息
    NS_LOG_INFO("GNL IP分配结果:");
    for (uint32_t i = 0; i < gatewayInterface.GetN(); i++)
    {
        NS_LOG_INFO("  接口 " << i << ": " << gatewayInterface.GetAddress(i));
    }

    NS_LOG_INFO("成功分配信关站和nocc地面IP！");
    return gatewayInterface;
}

// 每个用户多个server，超过server再不区分，每个用户上的所有业务速率相加等于用户带宽
std::pair<ApplicationContainer, ApplicationContainer>
UserManagerHelper::GenerateBusiness(ns3::NodeContainer user,
                                    ns3::NodeContainer gateway,
                                    ns3::NodeContainer nocc)
{
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<> dist(0, 2 * m_business_exp);//生成随机业务数，dist（）是均匀分布，0到2*m_business_exp之间
    uint32_t business_num = 0;

    uint32_t end2end_bus = 0;   // 端到端用户数
    uint32_t data_back_bus = 0; // 数据回境用户数

    ApplicationContainer client_apps;
    ApplicationContainer client_apps_end2end;
    ApplicationContainer client_apps_data_back;
    ApplicationContainer server_apps;

    uint32_t packet_size = 1024;

    // 打开文件用于记录业务信息
    std::ofstream outFile("business_info.txt");
    if (!outFile.is_open())
    {
        std::cerr << "Failed to open file for writing business information." << std::endl;
        return std::make_pair(client_apps, server_apps);
    }

    // 在每个节点上都安装服务器
    for (uint32_t i = 0; i < user.GetN(); i++)
    {
        MyUdpServerHelper server(9);
        server_apps.Add(server.Install(user.Get(i)));//安装服务器应用程序到用户节点
    }
    for (uint32_t i = 0; i < gateway.GetN(); i++)
    {
        MyUdpServerHelper server(9);
        server_apps.Add(server.Install(gateway.Get(i)));//安装服务器应用程序到信关站节点
    }

    uint32_t total_end2end_bus = 0;
    uint32_t total_data_back_bus = 0;

    for (uint32_t i = 0; i < user.GetN(); i++)
    {
        business_num = dist(gen);
        end2end_bus = business_num * this->m_end2end_ratio;
        data_back_bus = business_num - end2end_bus;
        total_end2end_bus += end2end_bus;
        total_data_back_bus += data_back_bus;

        // 获取该用户节点的 GSLNetDevice
        Ptr<GSLNetDevice> gslNetDevice = DynamicCast<GSLNetDevice>(user.Get(i)->GetDevice(1));
        auto bps = gslNetDevice->GetDataRate().GetBitRate();
        double interval = 8.0 * (double)packet_size / (double)bps * business_num;//业务间隔时间

        // 记录用户的带宽和业务信息
        outFile << "User " << i << " Bandwidth: " << bps << " bit/s" << std::endl;
        outFile << "End-to-End Business: " << end2end_bus
                << ", Data Back Business: " << data_back_bus << std::endl;

        for (uint32_t j = 0; j < end2end_bus; j++)
        {
            uint32_t random_user_index = std::rand() % (user.GetN());
            while (random_user_index == i)
            {
                random_user_index = std::rand() % (user.GetN());//生成随机用户索引，随机选择一个用户，不能选择自己
            }

            MyUdpClientHelper client(
                user.Get(random_user_index)->GetObject<Ipv4>()->GetAddress(1, 0).GetLocal(),//获取随机用户的IP地址
                9);
            client.SetAttribute("MaxPackets", UintegerValue(0));
            client.SetAttribute("Interval", TimeValue(MicroSeconds(interval * 1000000)));
            client.SetAttribute("PacketSize", UintegerValue(packet_size));
            client_apps_end2end.Add(client.Install(user.Get(i)));

            // 记录端到端业务信息
            outFile << "  End-to-End: User " << i << " -> User " << random_user_index << std::endl;
        }

        for (uint32_t j = 0; j < data_back_bus; j++)
        {
            int gateway_index = std::rand() % (gateway.GetN() - 1);

            MyUdpClientHelper client(
                gateway.Get(gateway_index)->GetObject<Ipv4>()->GetAddress(1, 0).GetLocal(),
                9);
            client.SetAttribute("MaxPackets", UintegerValue(0));
            client.SetAttribute("Interval", TimeValue(MicroSeconds(interval * 1000000)));
            client.SetAttribute("PacketSize", UintegerValue(packet_size));
            client_apps_data_back.Add(client.Install(user.Get(i)));

            // 记录数据回境业务信息
            outFile << "  Data Back: User " << i << " -> Gateway " << gateway_index << std::endl;
        }
    }

    // 总结业务信息
    outFile << "Total End-to-End Business: " << total_end2end_bus << std::endl;
    outFile << "Total Data Back Business: " << total_data_back_bus << std::endl;

    // 关闭文件
    outFile.close();

    NS_LOG_INFO("业务生成完毕！");
    NS_LOG_INFO("端到端业务数：" << total_end2end_bus);
    NS_LOG_INFO("数据回境业务数：" << total_data_back_bus);

    client_apps.Add(client_apps_end2end);
    client_apps.Add(client_apps_data_back);
    client_apps.Start(Seconds(this->m_start_time));
    client_apps.Stop(Seconds(this->m_end_time));
    server_apps.Start(Seconds(this->m_start_time));
    server_apps.Stop(Seconds(this->m_end_time + 100));

    return std::make_pair(client_apps, server_apps);//返回客户端应用程序和服务器应用程序容器
}

void
UserManagerHelper::randomLLA(double min_lon,
                             double max_lon,
                             double min_lat,
                             double max_lat,
                             double min_alt,
                             double max_alt)
{
    // std::random_device rd;
    std::mt19937 gen(12345);//生成随机数，12345是种子
    std::uniform_real_distribution<> dis_lon(min_lon, max_lon);
    std::uniform_real_distribution<> dis_lat(min_lat, max_lat);
    std::uniform_real_distribution<> dis_alt(min_alt, max_alt);
    for (uint32_t i = 0; i < this->m_total_user; i++)
    {
        double lon = dis_lon(gen);
        double lat = dis_lat(gen);
        double alt = dis_alt(gen);
        m_user_pos.push_back(LLAToECEF(lon, lat, alt));
        NS_LOG_DEBUG("lon:" << lon << " lat:" << lat << " alt:" << alt);
    }
}

std::vector<std::pair<Ipv4Address, Mac48Address>>
UserManagerHelper::PopulateArpCaches(NodeContainer nodes)//填充ARP缓存，ARP缓存是用于存储IP地址到MAC地址的映射表
{
    std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac;
    Ptr<ArpCache> arpAll = CreateObject<ArpCache>();
    arpAll->SetAliveTimeout(Seconds(3600 * 24 * 365)); // Valid one year

    // Satellite ARP entries
    for (uint32_t i = 0; i < nodes.GetN(); i++)
    {
        // Information about all interfaces (TODO: Only needs to be GSL interfaces)
        for (size_t j = 1; j < nodes.Get(i)->GetObject<Ipv4>()->GetNInterfaces(); j++)
        {
            Mac48Address mac48Address = Mac48Address::ConvertFrom(
                nodes.Get(i)->GetObject<Ipv4>()->GetNetDevice(j)->GetAddress());//获取节点的MAC地址
            Ipv4Address ipv4Address = nodes.Get(i)->GetObject<Ipv4>()->GetAddress(j, 0).GetLocal();

            // Add the info of the GSL interface to the cache
            ArpCache::Entry* entry = arpAll->Add(ipv4Address);
            entry->SetMacAddress(mac48Address);

            // Set a pointer to the ARP cache it should use (will be filled at the end of this
            // function, it's only a pointer)
            nodes.Get(i)->GetObject<Ipv4L3Protocol>()->GetInterface(j)->SetAttribute(
                "ArpCache",
                PointerValue(arpAll));
            ip2mac.emplace_back(ipv4Address, mac48Address);
        }
    }
    return ip2mac;
}

Pos
LLAToECEF(double lon, double lat, double alt)
{
    // 判断输入是否合法
    if (lon < -180 || lon > 180 || lat < -90 || lat > 90 || alt < 0)
    {
        std::cout << "Invalid input parameters!" << std::endl;
        exit(1);
    }
    lon = lon * M_PI / 180.0;             // 经度转换为弧度
    lat = lat * M_PI / 180.0;             // 纬度转换为弧度
    const double a = 6378137.0;           // 半长轴
    const double f = 1.0 / 298.257223563; // 扁率
    // const double b = a * (1 - f);         // 半短轴
    const double e2 = 2 * f - f * f; // 第一偏心率平方
    double N = a / std::sqrt(1 - e2 * std::sin(lat) * std::sin(lat));
    double x = (N + alt) * std::cos(lat) * std::cos(lon);
    double y = (N + alt) * std::cos(lat) * std::sin(lon);
    double z = (N * (1 - e2) + alt) * std::sin(lat);
    Pos ECEF = Vector(x, y, z);
    return ECEF;
}

Pos
ECEFToLLA(Pos ECEF)
{
    const double a = 6378137.0;           // 半长轴 (meters)
    const double f = 1.0 / 298.257223563; // 扁率
    const double e2 = 2 * f - f * f;      // 第一偏心率平方
    // const double e = std::sqrt(e2);        // 偏心率
    double lon = std::atan2(ECEF.y, ECEF.x);

    // 计算纬度 (Latitude) 和 高度 (Altitude) 采用迭代法
    double p = std::sqrt(ECEF.x * ECEF.x + ECEF.y * ECEF.y); // 投影到 XY 平面上的距离
    double theta = std::atan2(ECEF.z * a, p * (1 - f));      // 初始估计纬度

    // 初始纬度估计
    double lat =
        std::atan2(ECEF.z + e2 * a * std::sin(theta) * std::sin(theta) * std::sin(theta), p);

    // 使用迭代法调整纬度
    double h = 0; // 高度初始化
    double delta_lat;
    do
    {
        // 计算N (曲率半径)
        double N = a / std::sqrt(1 - e2 * std::sin(lat) * std::sin(lat));

        // 计算高度 h
        h = p / std::cos(lat) - N;

        // 更新纬度的估计
        delta_lat =
            (ECEF.z + e2 * N * std::sin(lat) * std::sin(lat) * std::sin(lat) - h * std::sin(lat)) /
            (p - e2 * N * std::cos(lat) * std::cos(lat));
        lat -= delta_lat; // 更新纬度

    } while (std::abs(delta_lat) > 1e-6); // 收敛条件

    // 返回经纬高（LLA）
    return Pos(lon * 180.0 / M_PI, lat * 180.0 / M_PI, h); // 返回值转换为度
}

std::pair<ApplicationContainer, ApplicationContainer>
UserManagerHelper::UpdateApplications(
    const std::vector<Business>& allBusinesses,
    const std::unordered_map<int, std::vector<int>>& acceptedBusinessPaths,
    const NodeContainer& users,
    const NodeContainer& gateways,
    double startTime,
    double endTime,
    int numSatellites)
{
    // 停止并清空旧应用
    m_currentClients.Stop(Seconds(Simulator::Now().GetSeconds()));
    m_currentServers.Stop(Seconds(Simulator::Now().GetSeconds()));
    m_currentClients = ApplicationContainer();
    m_currentServers = ApplicationContainer();

    std::cout << "Updating applications..." << std::endl;
    std::cout << "Accepted path count: " << acceptedBusinessPaths.size() << std::endl;

    // 用于记录哪些节点已经绑定过服务器
    std::set<Ptr<Node>> serverInstalled;

    for (const auto& entry : acceptedBusinessPaths)
    {
        int businessId = entry.first;
        const Business& b = allBusinesses[businessId];
        Ptr<Node> srcNode = nullptr, dstNode = nullptr;

        if (b.Type == UserToUser)
        {
            srcNode = users.Get(b.SourceUserID);
            dstNode = users.Get(b.DestinationUserID);
        }
        else if (b.Type == UserToGateway)
        {
            srcNode = users.Get(b.SourceUserID);
            dstNode = gateways.Get(b.DestinationUserID - users.GetN() - numSatellites);
        }
        else if (b.Type == GatewayToUser)
        {
            srcNode = gateways.Get(b.SourceUserID - users.GetN() - numSatellites);
            dstNode = users.Get(b.DestinationUserID);
        }

        if (!srcNode || !dstNode)
        {
            NS_LOG_WARN("Invalid src/dst node for Business ID: " << b.BusinessID);
            continue;
        }

        // 如果目标节点未部署过 Server，则部署
        if (serverInstalled.find(dstNode) == serverInstalled.end())
        {
            MyUdpServerHelper server(9);
            m_currentServers.Add(server.Install(dstNode));
            serverInstalled.insert(dstNode);
        }

        // 创建并部署 Client
        Ipv4Address dstAddr = dstNode->GetObject<Ipv4>()->GetAddress(1, 0).GetLocal();
        MyUdpClientHelper client(dstAddr, 9);
        client.SetFlowId(b.BusinessID); // 设置 FlowID

        double interval = 1000 * 8.0 * 1024.0 / (b.RequiredBandwidth * 1e6); // 秒（包大小 1024B）
        client.SetAttribute("MaxPackets", UintegerValue(0));
        client.SetAttribute("Interval", TimeValue(Seconds(interval)));
        client.SetAttribute("PacketSize", UintegerValue(1024));

        m_currentClients.Add(client.Install(srcNode));
    }

    m_currentClients.Start(Seconds(startTime));
    m_currentClients.Stop(Seconds(endTime));
    m_currentServers.Start(Seconds(startTime));
    m_currentServers.Stop(Seconds(endTime + 100)); // 延后关闭 Server 保证最后响应

    return std::make_pair(m_currentClients, m_currentServers);
}

void
UserManagerHelper::SplitUsersByRateClass(const NodeContainer& users,
                                         double highRatio,
                                         double midRatio)
{
    m_highUsers = NodeContainer();
    m_midUsers = NodeContainer();
    m_lowUsers = NodeContainer();

    uint32_t total = users.GetN();
    uint32_t highNum = static_cast<uint32_t>(total * highRatio);
    uint32_t midNum = static_cast<uint32_t>(total * midRatio);
    uint32_t lowNum = total - highNum - midNum;

    std::vector<uint32_t> indices(total);//生成一个序列，从0开始，到total-1结束
    std::iota(indices.begin(), indices.end(), 0);//iota函数是用于生成一个序列，从0开始，到total-1结束

    // 固定随机数种子
    std::mt19937 gen(12345);                           // 使用固定种子
    std::shuffle(indices.begin(), indices.end(), gen); // 使用 std::shuffle 替代 std::random_shuffle,shuffle函数是用于打乱一个序列

    for (uint32_t i = 0; i < highNum; ++i)
        m_highUsers.Add(users.Get(indices[i]));
    for (uint32_t i = highNum; i < highNum + midNum; ++i)
        m_midUsers.Add(users.Get(indices[i]));
    for (uint32_t i = highNum + midNum; i < total; ++i)
        m_lowUsers.Add(users.Get(indices[i]));
}

void
UserManagerHelper::SetUserRateForClass(const NodeContainer& classUsers,
                                       uint32_t minMbps,
                                       uint32_t maxMbps)
{
    uint32_t segments = 5;
    if (maxMbps <= minMbps || (maxMbps - minMbps) < (segments - 1))
    {
        NS_LOG_WARN("无效的速率区间，无法细分为五档。");
        return;
    }

    uint32_t step = (maxMbps - minMbps) / (segments - 1); // 例如 500~800Mbps，step = 75Mbps

    // 固定随机数种子
    std::mt19937 gen(12345);                               // 使用固定种子
    std::uniform_int_distribution<> dist(0, segments - 1); // 生成 0 ~ 4 的随机数

    for (uint32_t i = 0; i < classUsers.GetN(); ++i)
    {
        Ptr<Node> user = classUsers.Get(i);
        Ptr<GSLNetDevice> dev = nullptr;

        for (uint32_t j = 0; j < user->GetNDevices(); ++j)
        {
            dev = DynamicCast<GSLNetDevice>(user->GetDevice(j));
            if (dev)
                break;
        }

        if (!dev)
        {
            NS_LOG_WARN("用户节点 " << user->GetId() << " 未找到 GSLNetDevice");
            continue;
        }

        uint32_t index = dist(gen); // 使用固定种子生成随机数
        uint32_t rate = minMbps + index * step;
        dev->SetDataRate(DataRate(rate * 1000000));
        dev->Set_satellite(false);

        NS_LOG_INFO("用户节点 ID " << user->GetId() << " 设置为 " << rate << " Mbps（第 "
                                   << index + 1 << " 档）");
    }
}

NodeContainer
UserManagerHelper::GetHighUsers() const
{
    return m_highUsers;
}

NodeContainer
UserManagerHelper::GetMidUsers() const
{
    return m_midUsers;
}

NodeContainer
UserManagerHelper::GetLowUsers() const
{
    return m_lowUsers;
}

std::vector<Business>
UserManagerHelper::GenerateRandomBusinesses(uint32_t numBusinesses,
                                            const NodeContainer& users,
                                            const NodeContainer& gateways,
                                            int numSatellites,
                                            double ratioU2U,
                                            double ratioU2G,
                                            double ratioG2U)
{
    NS_LOG_INFO("[业务生成器] 开始生成随机业务，共需生成 " << numBusinesses << " 个业务。");

    std::mt19937 gen(12345); // 固定随机数种子
    std::uniform_real_distribution<> dist(0.0, 1.0);

    std::vector<Business> businesses;

    int numUsers = users.GetN();
    int numGateways = gateways.GetN();
    int gatewayStartID = numSatellites + numUsers;//信关站起始ID

    if (numSatellites <= 0 || numUsers <= 0 || numGateways <= 0 || numBusinesses == 0)
    {
        NS_LOG_WARN("[业务生成器] 输入参数无效，无法生成业务。");
        return businesses;
    }

    double sum = ratioU2U + ratioU2G + ratioG2U;//用户到用户、用户到信关站、信关站到用户的比例之和
    if (std::abs(sum - 1.0) > 1e-6)
    {
        NS_LOG_WARN("[业务生成器] 业务比例参数无效，三者之和应为 1。");
        return businesses;
    }

    // 记录每个用户的链路带宽（Mbps）
    std::vector<double> userBps(numUsers, 0.0);
    for (int i = 0; i < numUsers; ++i)
    {
        Ptr<Node> user = users.Get(i);
        for (uint32_t j = 0; j < user->GetNDevices(); ++j)
        {
            Ptr<GSLNetDevice> dev = DynamicCast<GSLNetDevice>(user->GetDevice(j));
            if (dev)
            {
                userBps[i] = dev->GetDataRate().GetBitRate() / 1e6; // bit/s to Mbps
                break;
            }
        }
    }

    uint32_t businessID = 0;
    uint32_t maxAttempts = numBusinesses * 10;
    uint32_t attempts = 0;

    while (businesses.size() < numBusinesses && attempts++ < maxAttempts)
    {
        double r = dist(gen); // 使用随机数生成器
        BusinessType type;
        if (r < ratioU2U)
            type = UserToUser;
        else if (r < ratioU2U + ratioU2G)
            type = UserToGateway;
        else
            type = GatewayToUser;

        int src = -1, dst = -1;
        double srcRate = 2.5e9, dstRate = 2.5e9;//2.5e9是默认源节点和目标节点的带宽

        if (type == UserToUser)
        {
            src = gen() % numUsers;
            do
                dst = gen() % numUsers;
            while (dst == src);
            srcRate = userBps[src];
            dstRate = userBps[dst];
        }
        else if (type == UserToGateway)
        {
            src = gen() % numUsers;
            dst = gatewayStartID + gen() % numGateways;
            srcRate = userBps[src];
        }
        else if (type == GatewayToUser)
        {
            src = gatewayStartID + gen() % numGateways;
            dst = gen() % numUsers;
            dstRate = userBps[dst];
        }

        double feasibleUp = (type == GatewayToUser) ? 1e9 : srcRate * 0.2;//0.2是上行比例
        double feasibleDown = (type == UserToGateway) ? 1e9 : dstRate * 0.2;//0.2是下行比例

        double bwLimit = std::min(feasibleUp, feasibleDown);
        if (bwLimit < 0.1)
        {
            NS_LOG_WARN("[业务生成器] 业务 ID " << businessID << " 的带宽限制过低，跳过。");
            continue;
        }

        double requiredBw = bwLimit * (0.5 + 0.5 * dist(gen)); // 50% ~ 100%

        double upRatio = (type != GatewayToUser) ? requiredBw / srcRate : 0.0;//上行比例,如果类型不是信关站到用户，则上行比例为所需带宽除以源节点带宽
        double downRatio = (type != UserToGateway) ? requiredBw / dstRate : 0.0;//下行比例,如果类型不是用户到信关站，则下行比例为所需带宽除以目标节点带宽

        Business b = {.BusinessID = static_cast<int>(businessID++),
                      .SourceUserID = src,
                      .DestinationUserID = dst,
                      .RequiredBandwidth = requiredBw,
                      .Weight = static_cast<double>(gen() % 20 + 1),
                      .UplinkRatio = upRatio,//源节点需要提供的带宽占源节点业务总带宽的比例
                      .DownlinkRatio = downRatio,
                      .Type = type};

        businesses.push_back(b);
        NS_LOG_INFO("[业务生成器] 成功生成业务 ID: "
                    << b.BusinessID << "，类型: " << b.Type << "，源节点: " << b.SourceUserID
                    << "，目标节点: " << b.DestinationUserID
                    << "，所需带宽: " << b.RequiredBandwidth << " Mbps。");
    }

    NS_LOG_INFO("[业务生成器] 随机业务生成完成，共生成 " << businesses.size() << " 个业务。");
    return businesses;
}

void
UserManagerHelper::AssignSystemId(NodeContainer& users,
                                  NodeContainer& gateway,
                                  NodeContainer& satellites,
                                  std::unordered_map<int, int> UserToSatelliteMap,
                                  std::unordered_map<int, int> GatewayToSatelliteMap)
{
    for (const auto& [userId, satelliteId] : UserToSatelliteMap)
    {
            Ptr<Node> userNode = users.Get(userId);
            if (userNode)
            {
                uint32_t systemId = satellites.Get(satelliteId)->GetSystemId();//获取卫星的系统ID
                userNode->SetAttribute("SystemId", UintegerValue(systemId));
            }
    }
    for (const auto& [gatewayId, satelliteId] : GatewayToSatelliteMap)
    {
            Ptr<Node> gatewayNode = gateway.Get(gatewayId);
            if (gatewayNode)
            {
                uint32_t systemId = satellites.Get(satelliteId)->GetSystemId();//获取卫星的系统ID
                gatewayNode->SetAttribute("SystemId", UintegerValue(systemId));
            }
    }
    // 清空m_user_in_rank
    m_user_in_rank.clear();
    m_user_in_rank.resize(32);
    // 将用户和信关站按照systemId分组
    for (uint32_t i = 0; i < 32; i++)
    {
        for (uint32_t j = 0; j < users.GetN(); j++)
        {
            if (users.Get(j)->GetSystemId() == i)
            {
                m_user_in_rank[i].push_back(users.Get(j)->GetId());//将用户添加到系统ID对应的组中
            }
        }
        for (uint32_t j = 0; j < gateway.GetN(); j++)
        {
            if (gateway.Get(j)->GetSystemId() == i)
            {
                m_user_in_rank[i].push_back(gateway.Get(j)->GetId());//将信关站添加到系统ID对应的组中
            }
        }
    }
    // 打印全部m_user_in_rank
    for (uint32_t i = 0; i < 32; i++)
    {
        if (m_user_in_rank[i].size() > 0)
        {
            std::cout << "SystemId: " << i << " Users: ";
            for (uint32_t j = 0; j < m_user_in_rank[i].size(); j++)
            {
                std::cout << m_user_in_rank[i][j] << " ";
            }
            std::cout << std::endl;
        }
    }
}

std::vector<std::vector<uint32_t>>
UserManagerHelper::GetUserInRank()
{
    return m_user_in_rank;
}

} // namespace ns3
