#ifndef GROUND_HELPER_H
#define GROUND_HELPER_H

#include "ns3/net-device-container.h"
#include "ns3/object-factory.h"
#include "ns3/ground-device.h"
#include "ns3/satellite-interface.h"

#include <string>

namespace ns3
{

class Node;
class AttributeValue;

/**
 * \brief Add capability to switch multiple LAN segments (IEEE 802.1D bridging)
 */
class groundHelper
{
  public:
    /*
     * Construct a groundHelper
     */
    groundHelper();

    /**
     * Set an attribute on each ns3::groundNetDevice created by
     * groundHelper::Install
     *
     * \param n1 the name of the attribute to set
     * \param v1 the value of the attribute to set
     */
    void SetDeviceAttribute(std::string n1, const AttributeValue& v1);

    /**
     * This method creates an ns3::groundNetDevice with the attributes
     * configured by groundHelper::SetDeviceAttribute, adds the device
     * to the node, and attaches the given NetDevices as ports of the
     * switch.
     *
     * \param node The node to install the device in
     * \param c Container of NetDevices to add as switch ports
     * \returns A container holding the added net device.
     */
    NetDeviceContainer Install(Ptr<Node> node, NetDeviceContainer c, std::vector<std::string> flowtable, NodeContainer All_Nodes, std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac);

  private:
    ObjectFactory m_deviceFactory; //!< Object factory
};

} // namespace ns3

#endif /* ground_SWITCH_HELPER_H */
