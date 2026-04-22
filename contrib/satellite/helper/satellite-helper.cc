#include "satellite-helper.h"

#include "ns3/flowtable.h"
#include "ns3/log.h"
#include "ns3/names.h"
#include "ns3/node.h"
#include "ns3/satellite-device.h"
#include "ns3/satellite-interface.h"

#include <utility>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("satelliteHelper");

satelliteHelper::satelliteHelper()
{
    NS_LOG_FUNCTION_NOARGS();
    m_deviceFactory.SetTypeId("ns3::satelliteNetDevice");
}

void
satelliteHelper::SetDeviceAttribute(std::string n1, const AttributeValue& v1)
{
    NS_LOG_FUNCTION_NOARGS();
    m_deviceFactory.Set(n1, v1);
}

NetDeviceContainer
satelliteHelper::Install(Ptr<Node> node, NetDeviceContainer c, std::vector<std::string> flowtable, std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac,std::vector<uint32_t>* droppacketcount)
{
    NS_LOG_FUNCTION_NOARGS();
    NS_LOG_INFO("**** Install switch device on node " << node->GetId());

    NetDeviceContainer devs;
    Ptr<satelliteNetDevice> dev = m_deviceFactory.Create<satelliteNetDevice>();
    devs.Add(dev);
    node->AddDevice(dev);
    dev->SetIp2MacMappings(std::move(ip2mac));
    for (NetDeviceContainer::Iterator i = c.Begin(); i != c.End(); ++i)
    {
        NS_LOG_INFO("**** Add SwitchPort " << *i);
        dev->AddSwitchPort(*i);
    }
    dev->SetFlowTable(flowtable);
    dev->SetDropPacketCount(droppacketcount);
    NS_LOG_INFO("**** Satellite device installed on node " << node->GetId());
    return devs;
}
} // namespace ns3
