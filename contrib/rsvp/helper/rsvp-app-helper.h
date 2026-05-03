/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
#ifndef RSVP_APP_HELPER_H
#define RSVP_APP_HELPER_H

#include "ns3/application-container.h"
#include "ns3/node-container.h"
#include "ns3/object-factory.h"

#include <string>

namespace ns3
{

class AttributeValue;
class Node;

/**
 * \ingroup applications
 * \brief RsvpApp 安装辅助器。
 *
 * 仅封装对象工厂与批量安装，不引入额外 RSVP 语义。
 */
class RsvpAppHelper
{
  public:
    RsvpAppHelper();

    /**
     * \brief 设置将应用于新建 RsvpApp 的属性。
     */
    void SetAttribute(std::string name, const AttributeValue& value);

    /**
     * \brief 安装到单个节点。
     */
    ApplicationContainer Install(Ptr<Node> node) const;
    /**
     * \brief 安装到节点容器。
     */
    ApplicationContainer Install(NodeContainer nodes) const;

  private:
    Ptr<Application> InstallPriv(Ptr<Node> node) const;

    ObjectFactory m_factory;
};

} // namespace ns3

#endif /* RSVP_APP_HELPER_H */
