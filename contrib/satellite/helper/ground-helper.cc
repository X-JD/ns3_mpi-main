#include "ground-helper.h"

#include "ns3/flowtable.h"
#include "ns3/log.h"
#include "ns3/names.h"
#include "ns3/node.h"
#include "ns3/ground-device.h"
#include "ns3/satellite-interface.h"

#include <utility>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("groundHelper");

groundHelper::groundHelper()
{
    NS_LOG_FUNCTION_NOARGS();
    m_deviceFactory.SetTypeId("ns3::groundNetDevice");
}

void
groundHelper::SetDeviceAttribute(std::string n1, const AttributeValue& v1)
{
    NS_LOG_FUNCTION_NOARGS();
    m_deviceFactory.Set(n1, v1);
}

NetDeviceContainer
groundHelper::Install(Ptr<Node> node, NetDeviceContainer c, std::vector<std::string> flowtable, NodeContainer All_Nodes, std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac)
{
    NS_LOG_FUNCTION_NOARGS();
    NS_LOG_INFO("**** Install switch device on node " << node->GetId());

    NetDeviceContainer devs;
    Ptr<groundNetDevice> dev = m_deviceFactory.Create<groundNetDevice>();
    devs.Add(dev);
    node->AddDevice(dev);
    dev->All_Nodes = All_Nodes;
    dev->SetIp2MacMappings(std::move(ip2mac));
    for (NetDeviceContainer::Iterator i = c.Begin(); i != c.End(); ++i)
    {
        NS_LOG_INFO("**** Add SwitchPort " << *i);
        dev->AddSwitchPort(*i);
    }
    dev->SetFlowTable(flowtable);
    NS_LOG_INFO("**** Ground device installed on node " << node->GetId());
    return devs;
}
} // namespace ns3
