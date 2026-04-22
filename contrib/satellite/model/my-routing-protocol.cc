#include "my-routing-protocol.h"
#include "satellite-device.h"
#include "ground-device.h"

#include "ns3/ipv4-route.h"
#include "ns3/ipv4-routing-table-entry.h"
#include "ns3/log.h"
#include "ns3/names.h"
#include "ns3/node.h"
#include "ns3/output-stream-wrapper.h"
#include "ns3/packet.h"
#include "ns3/simulator.h"

#include <iomanip>

using std::make_pair;

namespace ns3
{
    
NS_LOG_COMPONENT_DEFINE("MyRoutingProtocol");
NS_OBJECT_ENSURE_REGISTERED(MyRoutingProtocol);
TypeId MyRoutingProtocol::GetTypeId()
{
    static TypeId tid = TypeId("ns3::MyRoutingProtocol")
                            .SetParent<Ipv4RoutingProtocol>()
                            .SetGroupName("satellite")
                            .AddConstructor<MyRoutingProtocol>();
    return tid;
}

MyRoutingProtocol::MyRoutingProtocol()
    : m_ipv4(nullptr)
{
    NS_LOG_FUNCTION(this);
}

Ptr<Ipv4Route>
MyRoutingProtocol::RouteOutput(Ptr<Packet> p, const Ipv4Header& header, Ptr<NetDevice> oif,
                               Socket::SocketErrno& sockerr)
{
    NS_LOG_FUNCTION(this << header << oif);
    // Ipv4Address destination = header.GetDestination();
    // std::cout << "MyRoutingProtocol::RouteOutput" << std::endl;
    Ptr<Ipv4Route> rtentry = nullptr;
    Ptr<Node> node = m_ipv4->GetObject<Node>();
    Ipv4Header newHeader = header;
    newHeader.SetSource(m_ipv4->GetAddress(1, 0).GetLocal()); 
    newHeader.SetPayloadSize(p->GetSize());

    Ptr<Packet> packet = p->Copy();
    packet->AddHeader(newHeader);
    uint32_t deviceCount = node->GetNDevices();
    uint32_t lastIndex = deviceCount - 1;
    // std::cout << lastIndex << std::endl;
    Ptr<NetDevice> netDev = node->GetDevice(lastIndex);
    Ptr<groundNetDevice> groundDev = DynamicCast<groundNetDevice>(netDev);
    if (groundDev != nullptr)
    {
        Ptr<Packet> pakt = packet->Copy();
        Ptr<Ipv4Route> rt = groundDev->SearchRoute(pakt);
        rtentry = rt;
        // groundDev->RunThroughFlowTable(pakt);
    }
    else
    {
        Ptr<satelliteNetDevice> satDev = DynamicCast<satelliteNetDevice>(netDev);
        if (satDev != nullptr)
        {
            Ptr<Packet> pakt = packet->Copy();
            Ptr<Ipv4Route> rt = satDev->SearchRoute(pakt);
            rtentry = rt;
            // groundDev->RunThroughFlowTable(pakt);
        }
    }
    return rtentry;
}

bool
MyRoutingProtocol::RouteInput(Ptr<const Packet> p,
                              const Ipv4Header& ipHeader,
                              Ptr<const NetDevice> idev,
                              const UnicastForwardCallback& ucb,
                              const MulticastForwardCallback& mcb,
                              const LocalDeliverCallback& lcb,
                              const ErrorCallback& ecb)
{
    NS_LOG_FUNCTION(this << p << ipHeader << ipHeader.GetSource() << ipHeader.GetDestination()
                         << idev << &ucb << &mcb << &lcb << &ecb);

    NS_ASSERT(m_ipv4);
    // Check if input device supports IP
    NS_ASSERT(m_ipv4->GetInterfaceForDevice(idev) >= 0);//GetInterfaceForDevice()函数，如果设备支持IP，则返回设备对应的接口索引，否则返回-1。
    uint32_t iif = m_ipv4->GetInterfaceForDevice(idev);//获取设备对应的接口索引
    // std::cout << ipHeader.GetDestination() << std::endl;
    // std::cout << m_ipv4->GetAddress(iif, 0).GetLocal() << std::endl;
    if (m_ipv4->IsDestinationAddress(ipHeader.GetDestination(), iif))//IsDestinationAddress()函数用于判断目标地址是否在本地网络中。
    {
        if (!lcb.IsNull())
        {
            NS_LOG_LOGIC("Local delivery to " << ipHeader.GetDestination());
            // std::cout << ipHeader.GetDestination() << std::endl;
            lcb(p, ipHeader, iif);
            return true;
        }
        else
        {
            return false;
        }
    }  
    else  
        return true;//如果目标地址不在本地网络中，则返回true，表示需要继续路由。
}

void
MyRoutingProtocol::SetIpv4(Ptr<Ipv4> ipv4)
{
    NS_LOG_FUNCTION(this << ipv4);
    NS_ASSERT(!m_ipv4 && ipv4);
    m_ipv4 = ipv4;
}

}
