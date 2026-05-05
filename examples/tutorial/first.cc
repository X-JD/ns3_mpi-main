/*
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

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/flow-monitor-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"

#include <functional>

// Default Network Topology
//
//       10.1.1.0
// n0 -------------- n1
//    point-to-point
//

using namespace ns3;

NS_LOG_COMPONENT_DEFINE("FirstScriptExample");
int count = 0;

int
main(int argc, char* argv[])
{
    CommandLine cmd(__FILE__);
    cmd.Parse(argc, argv);

    Time::SetResolution(Time::NS);
    LogComponentEnable("UdpClient", LOG_LEVEL_INFO);
    LogComponentEnable("UdpServer", LOG_LEVEL_INFO);

    NodeContainer nodes;
    nodes.Create(2);

    PointToPointHelper pointToPoint;
    pointToPoint.SetDeviceAttribute("DataRate", StringValue("5Mbps"));
    pointToPoint.SetChannelAttribute("Delay", StringValue("2ms"));

    NetDeviceContainer devices;
    devices.Add(pointToPoint.InstallDevices(nodes.Get(0)));
    devices.Add(pointToPoint.InstallDevices(nodes.Get(1)));
    auto dev1 = DynamicCast<PointToPointNetDevice>(devices.Get(0));
    auto dev2 = DynamicCast<PointToPointNetDevice>(devices.Get(1));
    pointToPoint.AttachChannel(dev1, dev2);
    void MacTxCallback(Ptr<const Packet> packet);
    //    dev1->TraceConnectWithoutContext("MacTx",
    //    MakeCallback(std::bind(&MacTxCallback,std::placeholders::_1,0)));
    InternetStackHelper stack;
    stack.Install(nodes);

    Ipv4AddressHelper address;
    address.SetBase("10.1.1.0", "255.255.255.0");

    Ipv4InterfaceContainer interfaces = address.Assign(devices);

    UdpServerHelper echoServer(9);

    ApplicationContainer serverApps = echoServer.Install(nodes.Get(1));
    serverApps.Start(Seconds(0.0));
    serverApps.Stop(Seconds(10000000.0));

    // UdpEchoServerHelper echoServer1(9);

    // ApplicationContainer serverApps1 = echoServer1.Install(nodes.Get(0));
    // serverApps1.Start(Seconds(1.0));
    // serverApps1.Stop(Seconds(10.0));

    UdpClientHelper echoClient(interfaces.GetAddress(1), 9);
    echoClient.SetAttribute("MaxPackets", UintegerValue(5));
    echoClient.SetAttribute("Interval", TimeValue(Seconds(1)));
    echoClient.SetAttribute("PacketSize", UintegerValue(1024));

    ApplicationContainer clientApps = echoClient.Install(nodes.Get(0));
    //    Ptr<UdpClient> client = DynamicCast<UdpClient>(clientApps.Get(0));
    //    std::string context = "Hello World";
    //    auto x = &context;
    //    void changecontext(std::string* context,Ptr<UdpClient>client);
    //    Simulator::Schedule(Seconds(0.0), &changecontext, x, client);
    //    client->SetStartTime(Seconds(0));
    //    client->SetStopTime(Seconds(10));

    // UdpEchoClientHelper echoClient1(interfaces.GetAddress(0), 9);
    // echoClient1.SetAttribute("MaxPackets", UintegerValue(1));
    // echoClient1.SetAttribute("Interval", TimeValue(Seconds(1)));
    // echoClient1.SetAttribute("PacketSize", UintegerValue(1024));

    // ApplicationContainer clientApps1 = echoClient1.Install(nodes.Get(1));
    // clientApps1.Start(Seconds(3.0));
    // clientApps1.Stop(Seconds(10.0));

    clientApps.Start(Seconds(0.0));
    clientApps.Stop(Seconds(10.0));

    //    void MacRxCallback(
    //    std::string context,Ptr<const Packet>packet);
    //    Config::Connect(
    //    "/NodeList/*/DeviceList/*/$ns3::PointToPointNetDevice/MacRx",
    //    MakeCallback(&MacRxCallback));

    //    Ptr<FlowMonitor> flowMonitor;
    //    FlowMonitorHelper flowHelper;
    //    flowMonitor = flowHelper.InstallAll();
    //
    Simulator::Stop(Seconds(10.0));
    Simulator::Run();
    //  Ptr<Ipv4> ipv4 = nodes.Get(0)->GetObject<Ipv4>();
    //     Ptr<ArpCache> arpCache = ipv4->GetObject<ArpCache>();

    //     std::cout << "ARP Cache for Node 0:" << std::endl;
    //     if (arpCache)
    //     {
    //         // 遍历ARP缓存条目
    //         for (auto it = arpCache->Begin(); it != arpCache->End(); ++it)
    //         {
    //             Ipv4Address ip = it->first;
    //             Mac48Address mac = it->second;
    //             std::cout << "IP Address: " << ip << ", MAC Address: " << mac << std::endl;
    //         }
    //         {
    //             Ipv4Address ip = entry.first;
    //             Mac48Address mac = entry.second;
    //             std::cout << "IP Address: " << ip << ", MAC Address: " << mac << std::endl;
    //         }
    //     }
    //     else
    //     {
    //         std::cout << "No ARP cache found." << std::endl;
    //     }
    Simulator::Destroy();
    std::cout << count << std::endl;
    // flowMonitor->SerializeToXmlFile("111.xml", true, true);
    return 0;
}

void
MacRxCallback(std::string context, Ptr<const Packet> packet)
{
    // NS_LOG_UNCOND(
    // "+"<<
    // Simulator::Now().GetSeconds ()<<""<<
    // packet->GetSize ()<<""<<
    // context);
    uint8_t buffer[1024];
    packet->CopyData(buffer, 1024);
    std::cout << "Size of packet: " << packet->GetSize() << std::endl;
    for (uint32_t i = 0; i < packet->GetSize(); i++)
    {
        std::cout << buffer[i];
    }
    std::cout << std::endl;
}

void
changecontext(std::string* context, Ptr<UdpClient> client)
{
    context->append("1");
    std::cout << "context: " << *context << " " << Simulator::Now() << std::endl;
    client->SetFill(*context);
    Simulator::Schedule(Seconds(1.0), &changecontext, context, client);
}

void
MacTxCallback(Ptr<const Packet> packet, int x)
{
    count++;
}