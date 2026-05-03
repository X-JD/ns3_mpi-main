/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
#include "rsvp-scenario-helper.h"

#include "rsvp-app-helper.h"

#include "ns3/abort.h"
#include "ns3/application.h"
#include "ns3/integer.h"
#include "ns3/ipv4.h"
#include "ns3/log.h"
#include "ns3/node.h"
#include "ns3/pointer.h"
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-route-provider.h"
#include "ns3/simulator.h"
#include "ns3/uinteger.h"

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("RsvpScenarioHelper");

Ptr<RsvpApp>
RsvpInstallResult::GetApp(Ptr<Node> node) const
{
    if (!node)
    {
        return nullptr;
    }
    return GetApp(node->GetId());
}

Ptr<RsvpApp>
RsvpInstallResult::GetApp(uint32_t nodeId) const
{
    auto it = appsByNodeId.find(nodeId);
    if (it == appsByNodeId.end())
    {
        return nullptr;
    }
    return it->second;
}

RsvpScenarioHelper::RsvpScenarioHelper()
    : m_rsvpPort(5000),
      m_refreshInterval(Seconds(1.0)),
      m_stateTimeout(Seconds(2.5)),
      m_hasDefaultCapacity(false),
      m_defaultCapacity(DataRate("0bps"))
{
}

void
RsvpScenarioHelper::SetRsvpPort(uint16_t port)
{
    m_rsvpPort = port;
    for (auto& [nodeId, app] : m_installResult.appsByNodeId)
    {
        (void)nodeId;
        if (app)
        {
            app->SetAttribute("Port", UintegerValue(port));
        }
    }
}

void
RsvpScenarioHelper::SetRefreshInterval(Time interval)
{
    m_refreshInterval = interval;
    for (auto& [nodeId, app] : m_installResult.appsByNodeId)
    {
        (void)nodeId;
        if (app)
        {
            app->SetAttribute("PathRefreshInterval", TimeValue(interval));
        }
    }
}

void
RsvpScenarioHelper::SetStateTimeout(Time timeout)
{
    m_stateTimeout = timeout;
    for (auto& [nodeId, app] : m_installResult.appsByNodeId)
    {
        (void)nodeId;
        if (app)
        {
            app->SetAttribute("SoftStateTimeout", TimeValue(timeout));
        }
    }
}

void
RsvpScenarioHelper::SetDefaultInterfaceCapacity(DataRate capacity)
{
    m_hasDefaultCapacity = true;
    m_defaultCapacity = capacity;

    const uint32_t defaultKbps = ToKbps(capacity);
    for (auto& [nodeId, app] : m_installResult.appsByNodeId)
    {
        (void)nodeId;
        if (app)
        {
            app->SetTotalCapacity(defaultKbps);
            Ptr<Node> node = app->GetNode();
            Ptr<Ipv4> ipv4 = node ? node->GetObject<Ipv4>() : nullptr;
            if (!ipv4)
            {
                continue;
            }
            for (uint32_t interfaceIndex = 1; interfaceIndex < ipv4->GetNInterfaces();
                 ++interfaceIndex)
            {
                app->SetInterfaceCapacity(interfaceIndex, defaultKbps);
            }
        }
    }
}

void
RsvpScenarioHelper::SetRouteProvider(Ptr<Node> node, Ptr<RsvpRouteProvider> provider)
{
    if (!node)
    {
        return;
    }

    const uint32_t nodeId = node->GetId();
    m_routeProviders[nodeId] = provider;
    ApplyRouteProvider(nodeId, provider);
}

void
RsvpScenarioHelper::SetRouteProviders(const std::map<uint32_t, Ptr<RsvpRouteProvider>>& providers)
{
    for (const auto& [nodeId, provider] : providers)
    {
        m_routeProviders[nodeId] = provider;
        ApplyRouteProvider(nodeId, provider);
    }
}

RsvpInstallResult
RsvpScenarioHelper::Install(NodeContainer nodes)
{
    m_installResult.apps = ApplicationContainer();
    m_installResult.appsByNodeId.clear();

    RsvpAppHelper helper;
    helper.SetAttribute("Port", UintegerValue(m_rsvpPort));
    helper.SetAttribute("PathRefreshInterval", TimeValue(m_refreshInterval));
    helper.SetAttribute("SoftStateTimeout", TimeValue(m_stateTimeout));

    const ApplicationContainer apps = helper.Install(nodes);
    m_installResult.apps = apps;

    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<Node> node = nodes.Get(i);
        if (!node)
        {
            continue;
        }

        const uint32_t nodeId = node->GetId();
        Ptr<RsvpApp> app = DynamicCast<RsvpApp>(m_installResult.apps.Get(i));
        NS_ABORT_MSG_IF(!app, "RsvpScenarioHelper install result is not RsvpApp");

        // 第一阶段 helper 默认按 transit 节点安装，再由会话配置显式声明 sender/receiver。
        app->SetRole(RsvpApp::ROUTER);

        if (m_hasDefaultCapacity)
        {
            const uint32_t defaultKbps = ToKbps(m_defaultCapacity);
            app->SetTotalCapacity(defaultKbps);
            Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
            if (ipv4)
            {
                for (uint32_t interfaceIndex = 1; interfaceIndex < ipv4->GetNInterfaces();
                     ++interfaceIndex)
                {
                    app->SetInterfaceCapacity(interfaceIndex, defaultKbps);
                }
            }
        }

        m_installResult.appsByNodeId[nodeId] = app;

        auto providerIt = m_routeProviders.find(nodeId);
        if (providerIt != m_routeProviders.end())
        {
            app->SetRouteProvider(providerIt->second);
        }

        ApplyInterfaceCapacities(nodeId);
    }

    for (const auto& [sessionId, session] : m_sessions)
    {
        (void)sessionId;
        ApplySessionConfig(session);
    }

    return m_installResult;
}

void
RsvpScenarioHelper::SetInterfaceCapacity(Ptr<Node> node, uint32_t interfaceIndex, DataRate capacity)
{
    if (!node)
    {
        return;
    }
    SetInterfaceCapacity(node->GetId(), interfaceIndex, capacity);
}

void
RsvpScenarioHelper::SetInterfaceCapacity(uint32_t nodeId, uint32_t interfaceIndex, DataRate capacity)
{
    m_interfaceCapacities[nodeId][interfaceIndex] = capacity;

    Ptr<RsvpApp> app = GetApp(nodeId);
    if (app)
    {
        app->SetInterfaceCapacity(interfaceIndex, ToKbps(capacity));
    }
}

void
RsvpScenarioHelper::AddUnicastSession(uint32_t sessionId,
                                       Ptr<Node> sender,
                                       Ptr<Node> receiver,
                                       DataRate reservedRate)
{
    NS_ABORT_MSG_IF(!sender, "AddUnicastSession sender is null");
    NS_ABORT_MSG_IF(!receiver, "AddUnicastSession receiver is null");

    SessionRuntime runtime;
    runtime.sessionId = sessionId;
    runtime.sender = sender;
    runtime.receiver = receiver;
    runtime.reservedRate = reservedRate;

    m_sessions[sessionId] = runtime;
    ApplySessionConfig(runtime);
}

void
RsvpScenarioHelper::AddUnicastSession(const RsvpSessionConfig& config)
{
    AddUnicastSession(config.sessionId, config.sender, config.receiver, config.reservedRate);

    if (!config.startTime.IsZero())
    {
        ScheduleSessionStart(config.sessionId, config.startTime);
    }
    if (config.enablePathTear && !config.stopTime.IsZero())
    {
        SchedulePathTear(config.sessionId, config.stopTime);
    }
}

void
RsvpScenarioHelper::ScheduleSessionStart(uint32_t sessionId, Time startTime)
{
    auto it = m_sessions.find(sessionId);
    NS_ABORT_MSG_IF(it == m_sessions.end(), "ScheduleSessionStart missing session config");

    const SessionRuntime session = it->second;
    Ptr<RsvpApp> senderApp = GetApp(session.sender);
    NS_ABORT_MSG_IF(!senderApp, "ScheduleSessionStart sender app is not installed");

    Simulator::Schedule(startTime, &RsvpApp::StartPathRefresh, senderApp, sessionId);
}

void
RsvpScenarioHelper::SchedulePathTear(uint32_t sessionId, Time tearTime)
{
    auto it = m_sessions.find(sessionId);
    NS_ABORT_MSG_IF(it == m_sessions.end(), "SchedulePathTear missing session config");

    const SessionRuntime session = it->second;
    Ptr<RsvpApp> senderApp = GetApp(session.sender);
    NS_ABORT_MSG_IF(!senderApp, "SchedulePathTear sender app is not installed");

    const Time disableTime = (tearTime > MilliSeconds(100)) ? (tearTime - MilliSeconds(100)) : Seconds(0);

    Simulator::Schedule(disableTime, &RsvpApp::StopPathRefresh, senderApp, sessionId);
    Simulator::Schedule(tearTime,
                        static_cast<void (RsvpApp::*)(uint32_t)>(&RsvpApp::SendPathTear),
                        senderApp,
                        sessionId);
}

Ptr<RsvpApp>
RsvpScenarioHelper::GetApp(Ptr<Node> node) const
{
    if (!node)
    {
        return nullptr;
    }
    return GetApp(node->GetId());
}

Ptr<RsvpApp>
RsvpScenarioHelper::GetApp(uint32_t nodeId) const
{
    return m_installResult.GetApp(nodeId);
}

uint32_t
RsvpScenarioHelper::ToKbps(DataRate rate)
{
    const uint64_t bitRate = rate.GetBitRate();
    NS_ABORT_MSG_IF(bitRate == 0, "RSVP helper requires positive rate");
    return static_cast<uint32_t>((bitRate + 999) / 1000);
}

Ipv4Address
RsvpScenarioHelper::GetPrimaryIpv4Address(Ptr<Node> node)
{
    if (!node)
    {
        return Ipv4Address::GetAny();
    }

    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    if (!ipv4)
    {
        return Ipv4Address::GetAny();
    }

    for (uint32_t interfaceIndex = 1; interfaceIndex < ipv4->GetNInterfaces(); ++interfaceIndex)
    {
        const uint32_t addressCount = ipv4->GetNAddresses(interfaceIndex);
        for (uint32_t addressIndex = 0; addressIndex < addressCount; ++addressIndex)
        {
            const Ipv4Address local = ipv4->GetAddress(interfaceIndex, addressIndex).GetLocal();
            if (local != Ipv4Address::GetAny() && local != Ipv4Address::GetLoopback())
            {
                return local;
            }
        }
    }

    return Ipv4Address::GetAny();
}

void
RsvpScenarioHelper::ApplySessionConfig(const SessionRuntime& session)
{
    Ptr<RsvpApp> senderApp = GetApp(session.sender);
    Ptr<RsvpApp> receiverApp = GetApp(session.receiver);
    if (!senderApp || !receiverApp)
    {
        return;
    }

    const Ipv4Address senderAddress = GetPrimaryIpv4Address(session.sender);
    const Ipv4Address receiverAddress = GetPrimaryIpv4Address(session.receiver);
    const uint32_t requestedKbps = ToKbps(session.reservedRate);

    NS_ABORT_MSG_IF(senderAddress == Ipv4Address::GetAny(), "Sender has no primary IPv4 address");
    NS_ABORT_MSG_IF(receiverAddress == Ipv4Address::GetAny(), "Receiver has no primary IPv4 address");

    senderApp->AddSenderSession(session.sessionId, senderAddress, receiverAddress, requestedKbps);
    receiverApp->AddReceiverReservation(session.sessionId,
                                        senderAddress,
                                        receiverAddress,
                                        requestedKbps);

    // 第一阶段保持与现有 RsvpApp 兼容：即使配置了 route provider，
    // 仍为可解析到 receiver 的节点补齐 downstream，保证 ResvErr/PathTear 回退路径可用。
    for (const auto& [nodeId, app] : m_installResult.appsByNodeId)
    {
        (void)nodeId;
        if (!app)
        {
            continue;
        }
        Ptr<RsvpRouteProvider> provider = app->GetRouteProvider();
        if (!provider)
        {
            continue;
        }
        const auto route = provider->Lookup(receiverAddress);
        if (route.found && route.nextHop != Ipv4Address::GetAny())
        {
            app->SetDownstreamAddress(route.nextHop);
        }
    }

    senderApp->SetSessionId(session.sessionId);
    senderApp->SetReceiverAddress(receiverAddress);
    receiverApp->SetSessionId(session.sessionId);
    receiverApp->SetRequestedBandwidth(requestedKbps);
}

void
RsvpScenarioHelper::ApplyRouteProvider(uint32_t nodeId, Ptr<RsvpRouteProvider> provider)
{
    Ptr<RsvpApp> app = GetApp(nodeId);
    if (!app)
    {
        return;
    }
    app->SetRouteProvider(provider);
}

void
RsvpScenarioHelper::ApplyInterfaceCapacities(uint32_t nodeId)
{
    auto nodeIt = m_interfaceCapacities.find(nodeId);
    if (nodeIt == m_interfaceCapacities.end())
    {
        return;
    }

    Ptr<RsvpApp> app = GetApp(nodeId);
    if (!app)
    {
        return;
    }

    for (const auto& [interfaceIndex, capacity] : nodeIt->second)
    {
        app->SetInterfaceCapacity(interfaceIndex, ToKbps(capacity));
    }
}

} // namespace ns3
