#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include "ns3/internet-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/applications-module.h"

#include <iostream>
#include <string>
#include <vector>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE("UdpPayloadMinimal");

static std::string g_expectedPayload;
static bool g_payloadOk = false;

static void
ReceivePacket(Ptr<Socket> socket)
{
    Address from;

    while (Ptr<Packet> packet = socket->RecvFrom(from))
    {
        uint32_t size = packet->GetSize();

        std::vector<uint8_t> buffer(size + 1, 0);
        packet->CopyData(buffer.data(), size);

        std::string receivedPayload(reinterpret_cast<char*>(buffer.data()), size);

        std::cout << "Receiver got UDP packet" << std::endl;
        std::cout << "Payload size: " << size << " bytes" << std::endl;
        std::cout << "Payload text: [" << receivedPayload << "]" << std::endl;
        std::cout << "Expected text: [" << g_expectedPayload << "]" << std::endl;

        if (receivedPayload == g_expectedPayload)
        {
            std::cout << "CHECK RESULT: OK, payload is correct." << std::endl;
            g_payloadOk = true;
        }
        else
        {
            std::cout << "CHECK RESULT: ERROR, payload is different." << std::endl;
            g_payloadOk = false;
        }
    }
}

static void
SendPacket(Ptr<Socket> socket, std::string payload)
{
    Ptr<Packet> packet;

    if (payload.empty())
    {
        packet = Create<Packet>();
    }
    else
    {
        packet = Create<Packet>(
            reinterpret_cast<const uint8_t*>(payload.data()),
            payload.size()
        );
    }

    std::cout << "Sender sends UDP packet" << std::endl;
    std::cout << "Payload size: " << payload.size() << " bytes" << std::endl;
    std::cout << "Payload text: [" << payload << "]" << std::endl;

    socket->Send(packet);
}

int
main(int argc, char* argv[])
{
    std::string payload = "hello-ns3-udp-payload";
    uint16_t port = 9000;

    CommandLine cmd;
    cmd.AddValue("payload", "UDP payload string to send", payload);
    cmd.AddValue("port", "UDP destination port", port);
    cmd.Parse(argc, argv);

    g_expectedPayload = payload;

    NodeContainer nodes;
    nodes.Create(2);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
    p2p.SetChannelAttribute("Delay", StringValue("2ms"));

    NetDeviceContainer devices = p2p.Install(nodes);

    InternetStackHelper internet;
    internet.Install(nodes);

    Ipv4AddressHelper ipv4;
    ipv4.SetBase("10.1.1.0", "255.255.255.0");
    Ipv4InterfaceContainer interfaces = ipv4.Assign(devices);

    Ptr<Socket> recvSocket = Socket::CreateSocket(
        nodes.Get(1),
        UdpSocketFactory::GetTypeId()
    );

    InetSocketAddress localAddress = InetSocketAddress(Ipv4Address::GetAny(), port);
    recvSocket->Bind(localAddress);
    recvSocket->SetRecvCallback(MakeCallback(&ReceivePacket));

    Ptr<Socket> sendSocket = Socket::CreateSocket(
        nodes.Get(0),
        UdpSocketFactory::GetTypeId()
    );

    InetSocketAddress remoteAddress = InetSocketAddress(interfaces.GetAddress(1), port);
    sendSocket->Connect(remoteAddress);

    Simulator::Schedule(Seconds(1.0), &SendPacket, sendSocket, payload);

    Simulator::Stop(Seconds(2.0));
    Simulator::Run();
    Simulator::Destroy();

    if (g_payloadOk)
    {
        std::cout << "Final result: PASS" << std::endl;
        return 0;
    }
    else
    {
        std::cout << "Final result: FAIL" << std::endl;
        return 1;
    }
}
