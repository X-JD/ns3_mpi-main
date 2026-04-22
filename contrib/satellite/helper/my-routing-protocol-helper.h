#ifndef MY_ROUTING_PROTOCOL_HELPER_H
#define MY_ROUTING_PROTOCOL_HELPER_H

#include "ns3/ipv4-routing-helper.h"
#include "ns3/ipv4-address.h"
#include "ns3/my-routing-protocol.h"
#include "ns3/ipv4.h"
#include "ns3/net-device-container.h"
#include "ns3/net-device.h"
#include "ns3/node-container.h"
#include "ns3/node.h"
#include "ns3/ptr.h"

namespace ns3
{

class MyRoutingProtocolHelper : public Ipv4RoutingHelper
{
  public:
  MyRoutingProtocolHelper();

  MyRoutingProtocolHelper(const MyRoutingProtocolHelper& o);

  MyRoutingProtocolHelper& operator=(const MyRoutingProtocolHelper&) = delete;
  
  Ipv4RoutingHelper* Copy() const override;
  
  Ptr<Ipv4RoutingProtocol> Create(Ptr<Node> node) const override;

  Ptr<MyRoutingProtocol> GetMyRoutingProtocol(Ptr<Ipv4> ipv4) const;
};



}


#endif