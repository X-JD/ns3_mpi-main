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
#include <vector>
#include <utility>

#include"ns3/mpi-interface.h"
using namespace ns3;
int main(int argc, char *argv[]) {
    LogComponentEnable ("UdpEchoClientApplication", LOG_LEVEL_INFO);
    LogComponentEnable ("UdpEchoServerApplication", LOG_LEVEL_INFO);
    // LogComponentEnable ("GSLNetDevice", LOG_LEVEL_INFO);
    MpiInterface::Enable (&argc, &argv);
    GlobalValue::Bind ("SimulatorImplementationType",
                       StringValue ("ns3::DistributedSimulatorImpl"));

    uint32_t systemId = MpiInterface::GetSystemId();
    uint32_t systemCount = MpiInterface::GetSize();
    
    std::cout << "Starting simulation" << std::endl;
    std::cout << "MPI Rank: " << systemId << " / Total MPI processes: " << systemCount << std::endl;
    
    NodeContainer nodes;
    nodes.Create (3);
    
    // 根据MPI进程数自动选择模式
    if (systemCount == 1)
    {
        // 单进程模式：所有节点在rank 0
        std::cout << "单进程模式：所有节点在同一个MPI进程上" << std::endl;
        nodes.Get (0)->SetAttribute ("SystemId", UintegerValue (0));
        nodes.Get (1)->SetAttribute ("SystemId", UintegerValue (0));
        nodes.Get (2)->SetAttribute ("SystemId", UintegerValue (0));
    }
    else if (systemCount >= 3)
    {
        // 分布式模式：每个节点在不同的MPI进程上
        std::cout << "分布式模式：每个节点在不同的MPI进程上" << std::endl;
        std::cout << "  节点0 -> MPI rank 0" << std::endl;
        std::cout << "  节点1 -> MPI rank 1" << std::endl;
        std::cout << "  节点2 -> MPI rank 2" << std::endl;
        nodes.Get (0)->SetAttribute ("SystemId", UintegerValue (0));
        nodes.Get (1)->SetAttribute ("SystemId", UintegerValue (1));
        nodes.Get (2)->SetAttribute ("SystemId", UintegerValue (2));
    }
    else
    {
        // 2个进程的情况：所有节点在rank 0（避免跨进程通信问题）
        std::cout << "警告：检测到" << systemCount << "个MPI进程，但只需要1个或3个" << std::endl;
        std::cout << "将所有节点设置为SystemId=0（在rank 0上）" << std::endl;
        nodes.Get (0)->SetAttribute ("SystemId", UintegerValue (0));
        nodes.Get (1)->SetAttribute ("SystemId", UintegerValue (0));
        nodes.Get (2)->SetAttribute ("SystemId", UintegerValue (0));
    }

    MobilityHelper mobility;
    mobility.SetMobilityModel ("ns3::ConstantPositionMobilityModel");
    mobility.Install (nodes);
  
    nodes.Get (0)->GetObject<MobilityModel> ()->SetPosition (Vector (0.0, 0.0, 0.0));
    nodes.Get (1)->GetObject<MobilityModel> ()->SetPosition (Vector (300000.0, 0.0, 0.0));  // 300 km
    nodes.Get (2)->GetObject<MobilityModel> ()->SetPosition (Vector (300000.0, 0.0, 0.0));  // 600 km

    NodeContainer satellite;
    satellite.Add(nodes.Get(0));

    NodeContainer user;
    user.Add(nodes.Get(1));

    NodeContainer gateway;
    gateway.Add(nodes.Get(2));

    UserManagerHelper userMgr;
    std::cout << "22222222" << std::endl;
    NetDeviceContainer gsl = userMgr.GenerateGSLLink2(satellite, user, gateway);
    

    InternetStackHelper stack;
    stack.Install(nodes);

    Ipv4AddressHelper address;
    address.SetBase("10.1.0.0", "255.255.0.0");
    Ipv4InterfaceContainer gslIf = userMgr.AssignGSLIp(gsl, address);

    // 打印地址分配信息用于调试
    std::cout << "GSL接口地址分配：" << std::endl;
    std::cout << "  卫星(节点0)地址: " << gslIf.GetAddress(0) << std::endl;
    std::cout << "  用户(节点1)地址: " << gslIf.GetAddress(1) << std::endl;
    std::cout << "  网关(节点2)地址: " << gslIf.GetAddress(2) << std::endl;

    std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac = userMgr.PopulateArpCaches(nodes);
    Ipv4GlobalRoutingHelper::PopulateRoutingTables();  // 填充路由表，这对跨节点通信很重要
    
    std::cout << "11111111" << std::endl;
    UdpEchoServerHelper server (9);
    ApplicationContainer serverApps = server.Install (nodes.Get (2));
    serverApps.Start (Seconds (1.0));
    serverApps.Stop (Seconds (10.0));
    
    if (systemId == 1) {
        UdpEchoClientHelper client (gslIf.GetAddress (2), 9);  // 网关地址（索引2：卫星=0, 用户=1, 网关=2）
        client.SetAttribute ("MaxPackets", UintegerValue (1));
        client.SetAttribute ("Interval", TimeValue (Seconds (1.0)));
        client.SetAttribute ("PacketSize", UintegerValue (64));
        ApplicationContainer clientApps = client.Install (nodes.Get (1));
        clientApps.Start (Seconds (2.0));
        clientApps.Stop (Seconds (10.0));
    }
    if (systemId == 0) {
        UdpEchoClientHelper client (gslIf.GetAddress (2), 9);  // 网关地址（索引2：卫星=0, 用户=1, 网关=2）
        client.SetAttribute ("MaxPackets", UintegerValue (1));
        client.SetAttribute ("Interval", TimeValue (Seconds (1.0)));
        client.SetAttribute ("PacketSize", UintegerValue (64));
        ApplicationContainer clientApps = client.Install (nodes.Get (0));
        clientApps.Start (Seconds (2.0));
        clientApps.Stop (Seconds (10.0));
    }
    Simulator::Stop (Seconds (10.0));
    Simulator::Run ();
    Simulator::Destroy ();

    MpiInterface::Disable ();
    return 0;
}