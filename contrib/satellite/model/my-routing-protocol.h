#ifndef MY_ROUTING_PROTOCOL_H
#define MY_ROUTING_PROTOCOL_H

#include "flowtable.h"

#include "ns3/ipv4-header.h"
#include "ns3/ipv4-routing-protocol.h"
#include "ns3/ipv4-static-routing.h"
#include "ns3/ipv4.h"
#include "ns3/ipv4-address.h"
#include "ns3/ptr.h"
#include "ns3/socket.h"

#include <atomic>
#include <list>
#include <stdint.h>
#include <utility>

namespace ns3
{

class Packet;
class NetDevice;
class Ipv4Interface;
class Ipv4Address;
class Ipv4Header;
class Node;

class flowtable;


class MyRoutingProtocol : public Ipv4RoutingProtocol
{
    public:
    struct OspfIoCounters
    {
        uint64_t ospfRouteOutputCalled{0};
        uint64_t ospfRouteOutputSuccess{0};
        uint64_t ospfRouteOutputFailed{0};
        uint64_t ospfRouteInputDelivered{0};
        uint64_t ospfRouteInputDropped{0};
    };

    static TypeId GetTypeId();  
    static OspfIoCounters GetOspfIoCounters();
    MyRoutingProtocol();

    Ptr<Ipv4Route> RouteOutput(Ptr<Packet> p,
                               const Ipv4Header& header,
                               Ptr<NetDevice> oif,
                               Socket::SocketErrno& sockerr) override;

    bool RouteInput(Ptr<const Packet> p,
                    const Ipv4Header& header,
                    Ptr<const NetDevice> idev,
                    const UnicastForwardCallback& ucb,
                    const MulticastForwardCallback& mcb,
                    const LocalDeliverCallback& lcb,
                    const ErrorCallback& ecb) override;
    
    void NotifyInterfaceUp(uint32_t interface) override {};
    void NotifyInterfaceDown(uint32_t interface) override {};
    void NotifyAddAddress(uint32_t interface, Ipv4InterfaceAddress address) override {};
    void NotifyRemoveAddress(uint32_t interface, Ipv4InterfaceAddress address) override {};
    void SetIpv4(Ptr<Ipv4> ipv4) override;
    void PrintRoutingTable(Ptr<OutputStreamWrapper> stream,
                           Time::Unit unit = Time::S) const override {};

    // Set/get the Ipv4StaticRouting fallback (with OSPF routes) for non-flowId traffic.
    void SetStaticRoutingFallback(Ptr<Ipv4StaticRouting> staticRouting);
    Ptr<Ipv4StaticRouting> GetStaticRoutingFallback() const;

    private:
    Ptr<Ipv4> m_ipv4;
    Ptr<Ipv4StaticRouting> m_staticRoutingFallback;
    static bool IsOspfControlPacket(const Ipv4Header& header);
    static std::atomic<uint64_t> s_ospfRouteOutputCalled;
    static std::atomic<uint64_t> s_ospfRouteOutputSuccess;
    static std::atomic<uint64_t> s_ospfRouteOutputFailed;
    static std::atomic<uint64_t> s_ospfRouteInputDelivered;
    static std::atomic<uint64_t> s_ospfRouteInputDropped;

};


}




#endif
