/*
* Copyright (c) 2008 INRIA
*
* This program is free software; you can redistribute it and/or modify
* it under the terms of the GNU General Public License version 2 as
* published by the Free Software Foundation;
*
* This program is distributed in the hope that it will be useful,
* but WITHOUT ANY WARRANTY; without even the implied warranty of
* MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
* GNU General Public License for more details.
*
* You should have received a copy of the GNU General Public License
* along with this program; if not, write to the Free Software
* Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
*
* Author: Mohamed Amine Ismail <amine.ismail@sophia.inria.fr>
*/
#include "my-udp-client-server-helper.h"

#include "ns3/string.h"
#include "ns3/my-udp-client.h"
#include "ns3/my-udp-server.h"
#include "ns3/my-udp-trace-client.h"
#include "ns3/uinteger.h"

namespace ns3
{

MyUdpServerHelper::MyUdpServerHelper()
{
   m_factory.SetTypeId(MyUdpServer::GetTypeId());
}

MyUdpServerHelper::MyUdpServerHelper(uint16_t port)
{
   m_factory.SetTypeId(MyUdpServer::GetTypeId());
   SetAttribute("Port", UintegerValue(port));
}

void
MyUdpServerHelper::SetAttribute(std::string name, const AttributeValue& value)
{
   m_factory.Set(name, value);
}

ApplicationContainer
MyUdpServerHelper::Install(NodeContainer c)
{
   ApplicationContainer apps;
   for (auto i = c.Begin(); i != c.End(); ++i)
   {
       Ptr<Node> node = *i;

       m_server = m_factory.Create<MyUdpServer>();
       node->AddApplication(m_server);
       apps.Add(m_server);
   }
   return apps;
}

Ptr<MyUdpServer>
MyUdpServerHelper::GetServer()
{
   return m_server;
}

MyUdpClientHelper::MyUdpClientHelper()
{
   m_factory.SetTypeId(MyUdpClient::GetTypeId());
}

MyUdpClientHelper::MyUdpClientHelper(Address address, uint16_t port)
{
   m_factory.SetTypeId(MyUdpClient::GetTypeId());
   SetAttribute("RemoteAddress", AddressValue(address));
   SetAttribute("RemotePort", UintegerValue(port));
}

MyUdpClientHelper::MyUdpClientHelper(Address address)
{
   m_factory.SetTypeId(MyUdpClient::GetTypeId());
   SetAttribute("RemoteAddress", AddressValue(address));
}

void
MyUdpClientHelper::SetAttribute(std::string name, const AttributeValue& value)
{
   m_factory.Set(name, value);
}

ApplicationContainer
MyUdpClientHelper::Install(NodeContainer c)
{
   ApplicationContainer apps;
   for (auto i = c.Begin(); i != c.End(); ++i)
   {
       Ptr<Node> node = *i;
       Ptr<MyUdpClient> client = m_factory.Create<MyUdpClient>();
       node->AddApplication(client);
       apps.Add(client);
   }
   return apps;
}

MyUdpTraceClientHelper::MyUdpTraceClientHelper()
{
   m_factory.SetTypeId(MyUdpTraceClient::GetTypeId());
}

MyUdpTraceClientHelper::MyUdpTraceClientHelper(Address address, uint16_t port, std::string filename)
{
   m_factory.SetTypeId(MyUdpTraceClient::GetTypeId());
   SetAttribute("RemoteAddress", AddressValue(address));
   SetAttribute("RemotePort", UintegerValue(port));
   SetAttribute("TraceFilename", StringValue(filename));
}

MyUdpTraceClientHelper::MyUdpTraceClientHelper(Address address, std::string filename)
{
   m_factory.SetTypeId(MyUdpTraceClient::GetTypeId());
   SetAttribute("RemoteAddress", AddressValue(address));
   SetAttribute("TraceFilename", StringValue(filename));
}

void
MyUdpTraceClientHelper::SetAttribute(std::string name, const AttributeValue& value)
{
   m_factory.Set(name, value);
}

ApplicationContainer
MyUdpTraceClientHelper::Install(NodeContainer c)
{
   ApplicationContainer apps;
   for (auto i = c.Begin(); i != c.End(); ++i)
   {
       Ptr<Node> node = *i;
       Ptr<MyUdpTraceClient> client = m_factory.Create<MyUdpTraceClient>();
       node->AddApplication(client);
       apps.Add(client);
   }
   return apps;
}

} // namespace ns3
