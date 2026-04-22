#ifndef SATELLITE_HELPER_H
#define SATELLITE_HELPER_H

#include "ns3/net-device-container.h"
#include "ns3/object-factory.h"
#include "ns3/satellite-device.h"
#include "ns3/satellite-interface.h"

#include <string>

namespace ns3
{

class Node;
class AttributeValue;

/**
 * \brief Add capability to switch multiple LAN segments (IEEE 802.1D bridging)
 */
class satelliteHelper
{
  public:
    /*
     * Construct a satelliteHelper
     */
    satelliteHelper();

    /**
     * Set an attribute on each ns3::satelliteNetDevice created by
     * satelliteHelper::Install
     *
     * \param n1 the name of the attribute to set
     * \param v1 the value of the attribute to set
     */
    void SetDeviceAttribute(std::string n1, const AttributeValue& v1);

    /**
     * This method creates an ns3::satelliteNetDevice with the attributes
     * configured by satelliteHelper::SetDeviceAttribute, adds the device
     * to the node, and attaches the given NetDevices as ports of the
     * switch.
     *
     * \param node The node to install the device in
     * \param c Container of NetDevices to add as switch ports
     * \returns A container holding the added net device.
     */
    NetDeviceContainer Install(Ptr<Node> node, NetDeviceContainer c, std::vector<std::string> flowtable, std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac,std::vector<uint32_t>* droppacketcount);

  private:
    ObjectFactory m_deviceFactory; //!< Object factory
};

} // namespace ns3

#endif /* satellite_SWITCH_HELPER_H */
