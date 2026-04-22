#include "my-routing-protocol-helper.h"

#include "ns3/assert.h"
#include "ns3/ipv4-address.h"
#include "ns3/ipv4-list-routing.h"
#include "ns3/ipv4-route.h"
#include "ns3/ipv4-routing-protocol.h"
#include "ns3/ipv4.h"
#include "ns3/log.h"
#include "ns3/names.h"
#include "ns3/node.h"
#include "ns3/ptr.h"

#include <vector>

namespace ns3
{
NS_LOG_COMPONENT_DEFINE ("MyRoutingProtocolHelper");
MyRoutingProtocolHelper::MyRoutingProtocolHelper ()
{
}

MyRoutingProtocolHelper::MyRoutingProtocolHelper(const MyRoutingProtocolHelper& o)
{
}

Ipv4RoutingHelper*
MyRoutingProtocolHelper::Copy() const
{
    return new MyRoutingProtocolHelper(*this);
}

Ptr<Ipv4RoutingProtocol>
MyRoutingProtocolHelper::Create(Ptr<Node> node) const
{
    return CreateObject<MyRoutingProtocol>();
}

Ptr<MyRoutingProtocol>
MyRoutingProtocolHelper::GetMyRoutingProtocol(Ptr<Ipv4> ipv4) const
{
    NS_LOG_FUNCTION(this);
    Ptr<Ipv4RoutingProtocol> ipv4rp = ipv4->GetRoutingProtocol();
    NS_ASSERT_MSG(ipv4rp, "No routing protocol associated with Ipv4");
    if (DynamicCast<MyRoutingProtocol>(ipv4rp))
    {
        NS_LOG_LOGIC("My routing protocol found as the main IPv4 routing protocol.");
        return DynamicCast<MyRoutingProtocol>(ipv4rp);
    }
    if (DynamicCast<Ipv4ListRouting>(ipv4rp))
    {
        Ptr<Ipv4ListRouting> lrp = DynamicCast<Ipv4ListRouting>(ipv4rp);
        int16_t priority;
        for (uint32_t i = 0; i < lrp->GetNRoutingProtocols(); i++)
        {
            NS_LOG_LOGIC("Searching for my routing protocol in list");
            Ptr<Ipv4RoutingProtocol> temp = lrp->GetRoutingProtocol(i, priority);
            if (DynamicCast<MyRoutingProtocol>(temp))
            {
                NS_LOG_LOGIC("Found my routing protocol in list");
                return DynamicCast<MyRoutingProtocol>(temp);
            }
        }
    }
    NS_LOG_LOGIC("My routing protocol not found");
    return nullptr;
}


}