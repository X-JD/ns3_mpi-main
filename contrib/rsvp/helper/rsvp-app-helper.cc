/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
#include "rsvp-app-helper.h"

#include "ns3/rsvp-app.h"

namespace ns3
{

RsvpAppHelper::RsvpAppHelper()
{
    m_factory.SetTypeId(RsvpApp::GetTypeId());
}

void
RsvpAppHelper::SetAttribute(std::string name, const AttributeValue& value)
{
    m_factory.Set(name, value);
}

ApplicationContainer
RsvpAppHelper::Install(Ptr<Node> node) const
{
    return ApplicationContainer(InstallPriv(node));
}

ApplicationContainer
RsvpAppHelper::Install(NodeContainer nodes) const
{
    ApplicationContainer apps;
    for (auto i = nodes.Begin(); i != nodes.End(); ++i)
    {
        apps.Add(InstallPriv(*i));
    }
    return apps;
}

Ptr<Application>
RsvpAppHelper::InstallPriv(Ptr<Node> node) const
{
    // helper 只负责对象创建与安装，不改变 RSVP 运行语义。
    Ptr<Application> app = m_factory.Create<Application>();
    node->AddApplication(app);
    return app;
}

} // namespace ns3
