#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include "ns3/internet-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/fd-net-device-module.h"

#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include <cctype>

using namespace ns3;

static uint64_t g_rxPackets = 0;
static uint64_t g_rxBytes = 0;
static uint32_t g_maxPrintBytes = 256;

static std::string
ToPrintableText(const uint8_t* data, uint32_t len)
{
    std::ostringstream oss;
    for (uint32_t i = 0; i < len; ++i)
    {
        unsigned char c = data[i];
        if (std::isprint(c))
        {
            oss << static_cast<char>(c);
        }
        else
        {
            oss << ".";
        }
    }
    return oss.str();
}

static std::string
ToHex(const uint8_t* data, uint32_t len)
{
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');

    for (uint32_t i = 0; i < len; ++i)
    {
        oss << std::setw(2) << static_cast<uint32_t>(data[i]);
        if (i + 1 < len)
        {
            oss << " ";
        }
    }

    return oss.str();
}

static void
UdpReceiveCallback(Ptr<Socket> socket)
{
    Address from;
    Ptr<Packet> packet;

    while ((packet = socket->RecvFrom(from)))
    {
        g_rxPackets++;
        g_rxBytes += packet->GetSize();

        InetSocketAddress inetFrom = InetSocketAddress::ConvertFrom(from);
        Ipv4Address srcIp = inetFrom.GetIpv4();
        uint16_t srcPort = inetFrom.GetPort();

        uint32_t pktSize = packet->GetSize();

        std::cout << "========== UDP_RX ==========" << std::endl;
        uint32_t rxNodeId = 999999;
        if (socket->GetNode())
        {
            rxNodeId = socket->GetNode()->GetId();
        }

        std::cout << "simTime=" << Simulator::Now().GetSeconds() << "s"
                  << " recvNodeId=" << rxNodeId
                  << " totalRxPackets=" << g_rxPackets
                  << " totalRxBytes=" << g_rxBytes
                  << std::endl;

        std::cout << "from=" << srcIp
                  << ":" << srcPort
                  << " packetSize=" << pktSize << " bytes"
                  << std::endl;

        std::cout << std::endl;
    }
}

int
main(int argc, char* argv[])
{
    std::string deviceName = "enp4s0";

    // 真实网卡侧，也就是 NS-3 节点0在外部真实网络里的 IP。
    // 你需要把它改成和 FPGA / 外部电脑同一网段的空闲 IP。
    std::string emuIp = "192.168.50.100";
    std::string emuMask = "255.255.255.0";

    // NS-3内部 P2P 网段。
    std::string p2pBase = "10.0.0.0";
    std::string p2pMask = "255.255.255.0";

    std::string p2pRate = "1Gbps";
    std::string p2pDelay = "1ms";

    uint16_t listenPort = 6000;
    double stopSeconds = 3600.0;

    CommandLine cmd;
    cmd.AddValue("deviceName", "Linux real/virtual NIC name, e.g. enp4s0", deviceName);
    cmd.AddValue("emuIp", "IPv4 address of ns-3 node0 on the external NIC side", emuIp);
    cmd.AddValue("emuMask", "IPv4 mask of ns-3 node0 on the external NIC side", emuMask);
    cmd.AddValue("p2pBase", "P2P network base address", p2pBase);
    cmd.AddValue("p2pMask", "P2P network mask", p2pMask);
    cmd.AddValue("p2pRate", "P2P data rate", p2pRate);
    cmd.AddValue("p2pDelay", "P2P delay", p2pDelay);
    cmd.AddValue("listenPort", "UDP listen port on ns-3 node1", listenPort);
    cmd.AddValue("maxPrintBytes", "Maximum payload bytes printed as text/hex per packet", g_maxPrintBytes);
    cmd.AddValue("stopSeconds", "Simulation stop time in seconds", stopSeconds);
    cmd.Parse(argc, argv);

    // 和真实网络交互必须实时运行，并计算校验和。
    GlobalValue::Bind("SimulatorImplementationType", StringValue("ns3::RealtimeSimulatorImpl"));
    GlobalValue::Bind("ChecksumEnabled", BooleanValue(true));

    // 节点0要把真实网卡侧收到的包转发到 P2P 链路。
    // 注意：这里不能使用 Config::SetDefault("ns3::Ipv4L3Protocol::IpForward", ...)
    // 因为部分 NS-3 版本没有这个全局属性，后面在接口分配完成后按接口开启转发。

    NodeContainer nodes;
    nodes.Create(2);

    InternetStackHelper internet;
    internet.Install(nodes);

    // 节点0绑定真实/虚拟网卡 enp4s0。
    EmuFdNetDeviceHelper emu;
    emu.SetDeviceName(deviceName);

    // 固定 NS-3 节点0真实网卡侧的 MAC，方便外部 Packet Builder 手工构造二层帧。
    emu.SetAttribute("Address", Mac48AddressValue(Mac48Address("00:0c:29:bc:bd:01")));
    NetDeviceContainer emuDev = emu.Install(nodes.Get(0));

    // 节点0 <-> 节点1 P2P链路。
    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue(p2pRate));
    p2p.SetChannelAttribute("Delay", StringValue(p2pDelay));
    NetDeviceContainer p2pDev = p2p.Install(nodes);

    // 给真实网卡侧分配 IP。
    // Ipv4AddressHelper::SetBase() 需要网络号，不能直接传 192.168.50.100/24 这种主机地址。
    // 因此这里根据 emuIp 和 emuMask 自动计算 network 和 base。
    Ipv4Address emuIpAddress(emuIp.c_str());
    Ipv4Mask emuIpv4Mask(emuMask.c_str());

    uint32_t emuIpRaw = emuIpAddress.Get();
    uint32_t emuMaskRaw = emuIpv4Mask.Get();
    Ipv4Address emuNetworkAddress(emuIpRaw & emuMaskRaw);
    Ipv4Address emuBaseAddress(emuIpRaw & ~emuMaskRaw);

    Ipv4AddressHelper emuAddr;
    emuAddr.SetBase(emuNetworkAddress, emuIpv4Mask, emuBaseAddress);
    Ipv4InterfaceContainer emuIf = emuAddr.Assign(emuDev);

    // 给 P2P 链路分配 IP。
    Ipv4AddressHelper p2pAddr;
    p2pAddr.SetBase(Ipv4Address(p2pBase.c_str()), Ipv4Mask(p2pMask.c_str()));
    Ipv4InterfaceContainer p2pIf = p2pAddr.Assign(p2pDev);

    // 节点0是外部真实网络和 NS-3 P2P 网络之间的路由节点。
    // 对节点0的真实网卡侧接口和 P2P 侧接口开启 IPv4 转发。
    Ptr<Ipv4> node0Ipv4 = nodes.Get(0)->GetObject<Ipv4>();
    node0Ipv4->SetForwarding(emuIf.Get(0).second, true);
    node0Ipv4->SetForwarding(p2pIf.Get(0).second, true);

    Ipv4GlobalRoutingHelper::PopulateRoutingTables();

    InetSocketAddress local = InetSocketAddress(Ipv4Address::GetAny(), listenPort);

    // 诊断接收器1：节点0也监听UDP 6000，用于验证 EmuFdNetDevice 是否能把外部包交给NS-3。
    Ptr<Socket> recvSocketNode0 = Socket::CreateSocket(nodes.Get(0), UdpSocketFactory::GetTypeId());
    if (recvSocketNode0->Bind(local) != 0)
    {
        std::cerr << "ERROR: failed to bind UDP port " << listenPort << " on node0" << std::endl;
        return 1;
    }
    recvSocketNode0->SetRecvCallback(MakeCallback(&UdpReceiveCallback));

    // 正式接收器：节点1监听UDP 6000，用于验证 节点0 -> P2P -> 节点1 的转发。
    Ptr<Socket> recvSocketNode1 = Socket::CreateSocket(nodes.Get(1), UdpSocketFactory::GetTypeId());
    if (recvSocketNode1->Bind(local) != 0)
    {
        std::cerr << "ERROR: failed to bind UDP port " << listenPort << " on node1" << std::endl;
        return 1;
    }
    recvSocketNode1->SetRecvCallback(MakeCallback(&UdpReceiveCallback));

    std::cout << "========== NS-3 P2P EMU UDP RECEIVER ==========" << std::endl;
    std::cout << "real NIC deviceName=" << deviceName << std::endl;
    std::cout << "node0 external emu MAC="
              << Mac48Address::ConvertFrom(emuDev.Get(0)->GetAddress())
              << std::endl;
    std::cout << "node0 external emu IP=" << emuIf.GetAddress(0)
              << " mask=" << emuMask << std::endl;
    std::cout << "node0 p2p IP=" << p2pIf.GetAddress(0) << std::endl;
    std::cout << "node1 p2p IP=" << p2pIf.GetAddress(1) << std::endl;
    std::cout << "node1 UDP listen port=" << listenPort << std::endl;
    std::cout << std::endl;

    std::cout << "External sender should send UDP packet to:" << std::endl;
    std::cout << "  dstIp=" << p2pIf.GetAddress(1)
              << " dstPort=" << listenPort << std::endl;
    std::cout << "External sender route should use next-hop/gateway:" << std::endl;
    std::cout << "  gateway=" << emuIf.GetAddress(0) << std::endl;
    std::cout << "===============================================" << std::endl;
    std::cout << std::endl;

    Simulator::Stop(Seconds(stopSeconds));
    Simulator::Run();

    std::cout << "========== FINAL STATS ==========" << std::endl;
    std::cout << "totalRxPackets=" << g_rxPackets << std::endl;
    std::cout << "totalRxBytes=" << g_rxBytes << std::endl;

    Simulator::Destroy();
    return 0;
}
