/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
#include "rsvp-app.h"

#include "ospf-rsvp-route-provider.h"
#include "rsvp-qos-forwarder.h"
#include "rsvp-qos-state.h"
#include "rsvp-route-provider.h"
#include "rsvp-header.h"
#include "rsvp-verify-log.h"
#include "ns3/rsvp-mr-path-installer.h"

#include "ns3/boolean.h"
#include "ns3/data-rate.h"
#include "ns3/inet-socket-address.h"
#include "ns3/ipv4.h"
#include "ns3/log.h"
#include "ns3/node-list.h"
#include "ns3/packet.h"
#include "ns3/simulator.h"
#include "ns3/socket.h"
#include "ns3/uinteger.h"
#include "ns3/udp-socket-factory.h"

#include <algorithm>
#include <iomanip>
#include <sstream>

namespace ns3
{

namespace
{

const char*
GetResvErrReason(uint8_t errorCode)
{
    if (errorCode == RsvpHeader::ADMISSION_CONTROL_FAILURE)
    {
        return "AdmissionRejected";
    }
    if (errorCode == RsvpHeader::NO_PATH_INFORMATION)
    {
        return "NoPathInformation";
    }
    if (errorCode == RsvpHeader::NO_SENDER_INFORMATION)
    {
        return "NoSenderInformation";
    }
    if (errorCode == RsvpHeader::UNKNOWN_OBJECT_CLASS)
    {
        return "UnknownObjectClass";
    }
    if (errorCode == RsvpHeader::UNKNOWN_OBJECT_CTYPE)
    {
        return "UnknownObjectCType";
    }
    if (errorCode == RsvpHeader::RSVP_SYSTEM_ERROR)
    {
        return "RsvpSystemError";
    }
    return "Unknown";
}

bool
ContainsSessionId(const std::vector<uint32_t>& sessions, uint32_t sessionId)
{
    return std::find(sessions.begin(), sessions.end(), sessionId) != sessions.end();
}

void
EraseSessionId(std::vector<uint32_t>& sessions, uint32_t sessionId)
{
    sessions.erase(std::remove(sessions.begin(), sessions.end(), sessionId), sessions.end());
}

std::vector<Ptr<RsvpQosForwarder>>
CollectAllQosForwarders()
{
    std::vector<Ptr<RsvpQosForwarder>> forwarders;
    const uint32_t nodeCount = NodeList::GetNNodes();
    for (uint32_t i = 0; i < nodeCount; ++i)
    {
        Ptr<Node> node = NodeList::GetNode(i);
        if (!node)
        {
            continue;
        }
        for (uint32_t appIndex = 0; appIndex < node->GetNApplications(); ++appIndex)
        {
            Ptr<RsvpQosForwarder> forwarder = DynamicCast<RsvpQosForwarder>(node->GetApplication(appIndex));
            if (forwarder)
            {
                forwarders.push_back(forwarder);
            }
        }
    }
    return forwarders;
}

} // namespace

NS_LOG_COMPONENT_DEFINE("RsvpApp");

NS_OBJECT_ENSURE_REGISTERED(RsvpApp);

uint32_t
RsvpApp::MakeMrSubSessionId(uint32_t baseSessionId, uint32_t pathId)
{
    return baseSessionId * 100u + pathId;
}

uint64_t
RsvpApp::MakeMrKey(uint32_t groupId, uint32_t pathId)
{
    return (static_cast<uint64_t>(groupId) << 32) | static_cast<uint64_t>(pathId);
}

uint64_t
RsvpApp::MakeMrInstallKey(uint32_t baseSessionId, uint32_t groupId) const
{
    return (static_cast<uint64_t>(baseSessionId) << 32) | static_cast<uint64_t>(groupId);
}

TypeId
RsvpApp::GetTypeId(void)
{
    static TypeId tid =
        TypeId("ns3::RsvpApp")
            .SetParent<Application>()
            .SetGroupName("Applications")
            .AddConstructor<RsvpApp>()
            .AddAttribute("Enabled",
                          "Enable or disable the RSVP application.",
                          BooleanValue(true),
                          MakeBooleanAccessor(&RsvpApp::m_enabled),
                          MakeBooleanChecker())
            .AddAttribute("Port",
                          "UDP port used by RSVP control messages.",
                          UintegerValue(5000),
                          MakeUintegerAccessor(&RsvpApp::m_port),
                          MakeUintegerChecker<uint16_t>())
            .AddAttribute("SessionId",
                          "Session identifier carried in RSVP headers.",
                          UintegerValue(1),
                          MakeUintegerAccessor(&RsvpApp::m_sessionId),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("RequestedBandwidth",
                          "Requested bandwidth carried in RESV messages.",
                          UintegerValue(3),
                          MakeUintegerAccessor(&RsvpApp::m_requestedBandwidth),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("TotalCapacity",
                          "Total admission capacity at router role.",
                          UintegerValue(5),
                          MakeUintegerAccessor(&RsvpApp::m_totalCapacity),
                          MakeUintegerChecker<uint32_t>(1))
            .AddAttribute("PathRefreshInterval",
                          "Periodic PATH send interval.",
                          TimeValue(Seconds(1.0)),
                          MakeTimeAccessor(&RsvpApp::m_pathInterval),
                          MakeTimeChecker())
            .AddAttribute("SoftStateTimeout",
                          "Timeout before PATH/RESV state expires.",
                          TimeValue(Seconds(2.5)),
                          MakeTimeAccessor(&RsvpApp::m_softStateTimeout),
                          MakeTimeChecker())
            .AddAttribute("SoftStateCheckInterval",
                          "Periodic interval for soft state timeout checks.",
                          TimeValue(Seconds(0.5)),
                          MakeTimeAccessor(&RsvpApp::m_softStateCheckInterval),
                          MakeTimeChecker())
            .AddAttribute("AutoTeardownOnReject",
                          "Automatically trigger ResvTear after first AdmissionRejected ResvErr.",
                          BooleanValue(false),
                          MakeBooleanAccessor(&RsvpApp::m_autoTeardownOnReject),
                          MakeBooleanChecker())
            .AddAttribute("EnablePathRefresh",
                          "Enable or disable periodic PATH refresh sending.",
                          BooleanValue(true),
                          MakeBooleanAccessor(&RsvpApp::SetPathRefreshEnabled,
                                              &RsvpApp::GetPathRefreshEnabled),
                          MakeBooleanChecker())
            .AddAttribute("EnableMrRsvp",
                          "Enable or disable MR-RSVP control-plane expansion.",
                          BooleanValue(false),
                          MakeBooleanAccessor(&RsvpApp::SetEnableMrRsvp,
                                              &RsvpApp::GetEnableMrRsvp),
                          MakeBooleanChecker())
            .AddAttribute("MrGroupId",
                          "MR-RSVP group identifier.",
                          UintegerValue(1001),
                          MakeUintegerAccessor(&RsvpApp::SetMrGroupId, &RsvpApp::GetMrGroupId),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("MrTargetPathCount",
                          "Target ECMP path count for MR-RSVP.",
                          UintegerValue(3),
                          MakeUintegerAccessor(&RsvpApp::SetMrTargetPathCount,
                                               &RsvpApp::GetMrTargetPathCount),
                          MakeUintegerChecker<uint32_t>(1))
            .AddAttribute("MrMinActivePaths",
                          "Minimum established MR subpaths for activating MR group.",
                          UintegerValue(1),
                          MakeUintegerAccessor(&RsvpApp::SetMrMinActivePaths,
                                               &RsvpApp::GetMrMinActivePaths),
                          MakeUintegerChecker<uint32_t>(1))
            .AddAttribute("MrStrictPathCount",
                          "If true, fail MR setup when ECMP count is below MrTargetPathCount.",
                          BooleanValue(false),
                          MakeBooleanAccessor(&RsvpApp::SetMrStrictPathCount,
                                              &RsvpApp::GetMrStrictPathCount),
                          MakeBooleanChecker())
            .AddAttribute("PadMissingMrPathsWithPrimary",
                          "When true, allow synthetic MR paths by duplicating pathId=1 to fill missing pathIds.",
                          BooleanValue(false),
                          MakeBooleanAccessor(&RsvpApp::SetPadMissingMrPathsWithPrimary,
                                              &RsvpApp::GetPadMissingMrPathsWithPrimary),
                          MakeBooleanChecker())
            .AddAttribute("MrSetupMode",
                          "MR-RSVP setup mode: 0=INSTALL_ONLY (direct install), 1=SIGNAL_PER_PATH (per-subpath signaling).",
                          UintegerValue(0),
                          MakeUintegerAccessor(&RsvpApp::m_mrSetupMode),
                          MakeUintegerChecker<uint32_t>(0, 1));
    return tid;
}

RsvpApp::RsvpApp()
    : m_running(false),
      m_enabled(true),
      m_role(SENDER),
      m_socket(nullptr),
      m_port(5000),
      m_pathInterval(Seconds(1.0)),
      m_softStateCheckInterval(Seconds(0.5)),
      m_softStateTimeout(Seconds(2.5)),
      m_sessionId(1),
      m_pathRefreshEnabled(true),
      m_enableMrRsvp(false),
      m_mrGroupId(1001),
      m_mrTargetPathCount(3),
      m_mrMinActivePaths(1),
      m_mrStrictPathCount(false),
      m_padMissingMrPathsWithPrimary(false),
      m_mrSetupMode(INSTALL_ONLY),
      m_requestedBandwidth(3),
      m_totalCapacity(5),
      m_reservedCapacity(0),
      m_upstreamAddress(Ipv4Address::GetAny()),
      m_downstreamAddress(Ipv4Address::GetAny()),
      m_receiverAddress(Ipv4Address::GetAny()),
      m_receivedPathErrCount(0),
      m_lastPathErrCode(RsvpHeader::NO_ERROR),
      m_lastPathErrValue(0),
      m_lastPathErrNode(Ipv4Address::GetAny()),
      m_lastPathErrSessionId(0),
      m_autoTeardownOnReject(false),
      m_parseErrorPathErrSentCount(0),
      m_parseErrorResvErrSentCount(0),
      m_qosForwarder(nullptr),
      m_qosState(nullptr),
      m_routeProvider(nullptr)
{
    NS_LOG_FUNCTION(this);
}

RsvpApp::~RsvpApp()
{
    NS_LOG_FUNCTION(this);
}

void
RsvpApp::SetRole(Role role)
{
    m_role = role;
}

void
RsvpApp::SetSessionId(uint32_t sessionId)
{
    m_sessionId = sessionId;
}

void
RsvpApp::SetUpstreamAddress(Ipv4Address address)
{
    m_upstreamAddress = address;
}

void
RsvpApp::SetDownstreamAddress(Ipv4Address address)
{
    m_downstreamAddress = address;
}

void
RsvpApp::SetReceiverAddress(Ipv4Address address)
{
    m_receiverAddress = address;
}

void
RsvpApp::SetPathIntervalMs(uint32_t intervalMs)
{
    m_pathInterval = MilliSeconds(intervalMs);
}

uint32_t
RsvpApp::GetPathIntervalMs() const
{
    return static_cast<uint32_t>(m_pathInterval.GetMilliSeconds());
}

bool
RsvpApp::GetPathRefreshEnabled() const
{
    return m_pathRefreshEnabled;
}

bool
RsvpApp::GetEnableMrRsvp() const
{
    return m_enableMrRsvp;
}

void
RsvpApp::SetEnableMrRsvp(bool enabled)
{
    m_enableMrRsvp = enabled;
}

uint32_t
RsvpApp::GetMrGroupId() const
{
    return m_mrGroupId;
}

void
RsvpApp::SetMrGroupId(uint32_t groupId)
{
    m_mrGroupId = groupId;
}

uint32_t
RsvpApp::GetMrTargetPathCount() const
{
    return m_mrTargetPathCount;
}

void
RsvpApp::SetMrTargetPathCount(uint32_t pathCount)
{
    m_mrTargetPathCount = std::max<uint32_t>(1u, pathCount);
}

uint32_t
RsvpApp::GetMrMinActivePaths() const
{
    return m_mrMinActivePaths;
}

void
RsvpApp::SetMrMinActivePaths(uint32_t minActivePaths)
{
    m_mrMinActivePaths = std::max<uint32_t>(1u, minActivePaths);
}

bool
RsvpApp::GetMrStrictPathCount() const
{
    return m_mrStrictPathCount;
}

void
RsvpApp::SetMrStrictPathCount(bool strictPathCount)
{
    m_mrStrictPathCount = strictPathCount;
}

bool
RsvpApp::GetPadMissingMrPathsWithPrimary() const
{
    return m_padMissingMrPathsWithPrimary;
}

void
RsvpApp::SetPadMissingMrPathsWithPrimary(bool enabled)
{
    m_padMissingMrPathsWithPrimary = enabled;
}

RsvpApp::MrSetupMode
RsvpApp::GetMrSetupMode() const
{
    return m_mrSetupMode;
}

void
RsvpApp::SetMrSetupMode(MrSetupMode mode)
{
    m_mrSetupMode = mode;
}

std::string
RsvpApp::NowString() const
{
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(3) << Simulator::Now().GetSeconds() << "s";
    return oss.str();
}

void
RsvpApp::SetPathRefreshEnabled(bool enabled)
{
    m_pathRefreshEnabled = enabled;

    if (!m_running)
    {
        return;
    }

    if (!enabled)
    {
        if (m_pathEvent.IsRunning())
        {
            Simulator::Cancel(m_pathEvent);
        }
        for (auto& entry : m_senderSessions)
        {
            entry.second.active = false;
            if (entry.second.pathRefreshEvent.IsRunning())
            {
                Simulator::Cancel(entry.second.pathRefreshEvent);
            }
        }
    }
    else
    {
        if (m_role == SENDER && !m_pathEvent.IsRunning())
        {
            m_pathEvent = Simulator::Schedule(Seconds(0.0),
                                              static_cast<void (RsvpApp::*)()>(&RsvpApp::SendPath),
                                              this);
        }
        for (auto& entry : m_senderSessions)
        {
            if (entry.second.active && !entry.second.pathRefreshEvent.IsRunning())
            {
                entry.second.pathRefreshEvent = Simulator::Schedule(Seconds(0.0),
                                                                    &RsvpApp::RunPathRefresh,
                                                                    this,
                                                                    entry.first);
            }
        }
    }
}

void
RsvpApp::SetRequestedBandwidth(uint32_t requestedBandwidth)
{
    m_requestedBandwidth = requestedBandwidth;
}

void
RsvpApp::SetTotalCapacity(uint32_t totalCapacity)
{
    m_totalCapacity = totalCapacity;
}

void
RsvpApp::SetInterfaceCapacity(uint32_t interfaceIndex, uint32_t capacityKbps)
{
    m_interfaceCapacitiesKbps[interfaceIndex] = capacityKbps;
    if (m_interfaceReservedKbps.find(interfaceIndex) == m_interfaceReservedKbps.end())
    {
        m_interfaceReservedKbps[interfaceIndex] = 0;
    }
}

uint32_t
RsvpApp::GetInterfaceCapacity(uint32_t interfaceIndex) const
{
    auto it = m_interfaceCapacitiesKbps.find(interfaceIndex);
    if (it == m_interfaceCapacitiesKbps.end())
    {
        return 0;
    }
    return it->second;
}

uint32_t
RsvpApp::GetInterfaceReservedBandwidth(uint32_t interfaceIndex) const
{
    auto it = m_interfaceReservedKbps.find(interfaceIndex);
    if (it == m_interfaceReservedKbps.end())
    {
        return 0;
    }
    return it->second;
}

uint32_t
RsvpApp::GetInterfaceAvailableBandwidth(uint32_t interfaceIndex) const
{
    const uint32_t capacity = GetInterfaceCapacity(interfaceIndex);
    const uint32_t reserved = GetInterfaceReservedBandwidth(interfaceIndex);
    if (reserved >= capacity)
    {
        return 0;
    }
    return capacity - reserved;
}

bool
RsvpApp::HasInterfaceReservation(uint32_t interfaceIndex, uint32_t sessionId) const
{
    auto interfaceIt = m_interfaceSessionReservationsKbps.find(interfaceIndex);
    if (interfaceIt == m_interfaceSessionReservationsKbps.end())
    {
        return false;
    }
    return interfaceIt->second.find(sessionId) != interfaceIt->second.end();
}

void
RsvpApp::SetQosForwarder(Ptr<RsvpQosForwarder> forwarder)
{
    m_qosForwarder = forwarder;
    if (!m_qosForwarder || m_role != ROUTER)
    {
        return;
    }

    for (const auto& state : m_resvStates)
    {
        if (state.reservedBandwidth > 0)
        {
            if (state.receiver != Ipv4Address::GetAny())
            {
                m_qosForwarder->RegisterSessionReceiver(state.sessionId, state.receiver);
            }
            if (state.usesInterfaceAdmission)
            {
                Ipv4Address nextHop = Ipv4Address::GetAny();
                auto pathStateIt = std::find_if(
                    m_pathStates.begin(),
                    m_pathStates.end(),
                    [&state](const PathState& pathState) { return pathState.sessionId == state.sessionId; });
                if (pathStateIt != m_pathStates.end())
                {
                    nextHop = pathStateIt->downstreamNextHop;
                }
                m_qosForwarder->AddProtectedSession(state.sessionId,
                                                    state.reservedBandwidth,
                                                    state.outgoingInterface,
                                                    nextHop,
                                                    true);
            }
            else
            {
                m_qosForwarder->AddProtectedSession(state.sessionId, state.reservedBandwidth);
            }
        }
    }

    for (const auto& state : m_pathStates)
    {
        if (!state.mrEnabled || state.mrGroupId == 0 || state.mrPathId == 0 ||
            state.downstreamNextHop == Ipv4Address::GetAny())
        {
            continue;
        }
        m_qosForwarder->RegisterMrPath(state.mrGroupId, state.mrPathId, state.downstreamNextHop);
    }
    for (const auto& entry : m_mrSenderPathNextHop)
    {
        const uint32_t groupId = static_cast<uint32_t>(entry.first >> 32);
        const uint32_t pathId = static_cast<uint32_t>(entry.first & 0xFFFFFFFFu);
        if (entry.second != Ipv4Address::GetAny())
        {
            m_qosForwarder->RegisterMrPath(groupId, pathId, entry.second);
        }
    }
}

void
RsvpApp::SetQosState(Ptr<RsvpQosState> qosState)
{
    m_qosState = qosState;

    if (!m_qosState || m_role != ROUTER)
    {
        return;
    }

    for (const auto& state : m_resvStates)
    {
        if (state.reservedBandwidth == 0)
        {
            continue;
        }

        if (!state.usesInterfaceAdmission || state.outgoingInterface == RSVP_INVALID_INTERFACE)
        {
            continue;
        }

        const DataRate rate(static_cast<uint64_t>(state.reservedBandwidth) * 1000ull);
        Ipv4Address senderAddr = Ipv4Address::GetAny();
        auto pathIt = std::find_if(m_pathStates.begin(), m_pathStates.end(),
                                   [&](const PathState& ps) { return ps.sessionId == state.sessionId; });
        if (pathIt != m_pathStates.end())
        {
            senderAddr = pathIt->sender;
        }

        m_qosState->AddOrUpdateReservation(state.outgoingInterface,
                                           state.sessionId,
                                           rate,
                                           senderAddr,
                                           state.receiver,
                                           state.mrGroupId,
                                           state.mrPathId);

        // VERIFICATION LOG: QoS state installation
        if (RsvpVerifyLog::IsRsvpControlEnabled())
        {
            if (RsvpVerifyLog::IsRsvpControlEnabled())
            {
                std::cout << "[VERIFY-QOS-STATE-INSTALL] time=" << Simulator::Now().GetSeconds()
                          << " nodeId=" << GetNode()->GetId()
                          << " interface=" << state.outgoingInterface
                          << " childSessionId=" << state.sessionId
                          << " pathId=" << state.mrPathId
                          << " rate=" << rate << std::endl;
            }
        }
    }
}

Ptr<RsvpQosState>
RsvpApp::GetQosState() const
{
    return m_qosState;
}

void
RsvpApp::SetRouteProvider(Ptr<RsvpRouteProvider> provider)
{
    m_routeProvider = provider;
}

Ptr<RsvpRouteProvider>
RsvpApp::GetRouteProvider() const
{
    return m_routeProvider;
}

void
RsvpApp::AddSenderSession(uint32_t sessionId,
                          Ipv4Address senderAddress,
                          Ipv4Address receiverAddress,
                          uint32_t requestedBandwidthKbps)
{
    auto it = m_senderSessions.find(sessionId);
    if (it != m_senderSessions.end())
    {
        NS_LOG_WARN(NowString() << " Overwrite sender session config: session=" << sessionId);
        if (it->second.pathRefreshEvent.IsRunning())
        {
            Simulator::Cancel(it->second.pathRefreshEvent);
        }
    }

    SenderSessionConfig config;
    config.sessionId = sessionId;
    config.senderAddress = senderAddress;
    config.receiverAddress = receiverAddress;
    config.requestedBandwidthKbps = requestedBandwidthKbps;
    config.active = false;
    m_senderSessions[sessionId] = config;
}

void
RsvpApp::AddReceiverReservation(uint32_t sessionId,
                                Ipv4Address senderAddress,
                                Ipv4Address receiverAddress,
                                uint32_t requestedBandwidthKbps)
{
    auto it = m_receiverReservations.find(sessionId);
    if (it != m_receiverReservations.end())
    {
        NS_LOG_WARN(NowString() << " Overwrite receiver reservation config: session=" << sessionId);
    }

    ReceiverReservationConfig config;
    config.sessionId = sessionId;
    config.senderAddress = senderAddress;
    config.receiverAddress = receiverAddress;
    config.requestedBandwidthKbps = requestedBandwidthKbps;
    m_receiverReservations[sessionId] = config;
}

bool
RsvpApp::HasSenderSession(uint32_t sessionId) const
{
    return m_senderSessions.find(sessionId) != m_senderSessions.end();
}

bool
RsvpApp::HasReceiverReservation(uint32_t sessionId) const
{
    return m_receiverReservations.find(sessionId) != m_receiverReservations.end();
}

void
RsvpApp::StartPathRefresh(uint32_t sessionId)
{
    auto* config = FindSenderSessionConfig(sessionId);
    if (!config)
    {
        NS_LOG_WARN(NowString() << " StartPathRefresh ignored: missing sender session config session="
                                << sessionId);
        return;
    }

    config->active = true;
    if (m_running && !config->pathRefreshEvent.IsRunning())
    {
        config->pathRefreshEvent = Simulator::Schedule(Seconds(0.0),
                                                       &RsvpApp::RunPathRefresh,
                                                       this,
                                                       sessionId);
    }
}

void
RsvpApp::StopPathRefresh(uint32_t sessionId)
{
    auto* config = FindSenderSessionConfig(sessionId);
    if (!config)
    {
        return;
    }

    config->active = false;
    if (config->pathRefreshEvent.IsRunning())
    {
        Simulator::Cancel(config->pathRefreshEvent);
    }
}

RsvpApp::SenderSessionConfig*
RsvpApp::FindSenderSessionConfig(uint32_t sessionId)
{
    auto it = m_senderSessions.find(sessionId);
    if (it == m_senderSessions.end())
    {
        return nullptr;
    }
    return &it->second;
}

const RsvpApp::SenderSessionConfig*
RsvpApp::FindSenderSessionConfig(uint32_t sessionId) const
{
    auto it = m_senderSessions.find(sessionId);
    if (it == m_senderSessions.end())
    {
        return nullptr;
    }
    return &it->second;
}

const RsvpApp::ReceiverReservationConfig*
RsvpApp::FindReceiverReservationConfig(uint32_t sessionId) const
{
    auto it = m_receiverReservations.find(sessionId);
    if (it == m_receiverReservations.end())
    {
        return nullptr;
    }
    return &it->second;
}

RsvpApp::DownstreamRouteDecision
RsvpApp::ResolveDownstreamRoute(Ipv4Address destination, const std::string& context) const
{
    // RSVP 不负责路径计算。本函数只消费 RouteProvider 给出的下一跳，
    // 若 provider 不可用或查询失败，再回退到静态 downstream 地址。
    // 该设计用于隔离"控制面状态机"与"具体路由协议实现"。
    DownstreamRouteDecision decision;
    const Ipv4Address fallback = m_downstreamAddress;
    const Ipv4Address zero("0.0.0.0");
    decision.nextHop = fallback;

    if (!m_routeProvider)
    {
        decision.found = (fallback != Ipv4Address::GetAny() && fallback != zero);
        return decision;
    }

    if (destination == Ipv4Address::GetAny())
    {
        NS_LOG_WARN(NowString() << " RSVP " << context
                                << " route provider skipped (receiver is unset), fallback downstream="
                                << fallback);
        decision.found = (fallback != Ipv4Address::GetAny() && fallback != zero);
        return decision;
    }

    const auto route = m_routeProvider->Lookup(destination);
    if (!route.found)
    {
        NS_LOG_WARN(NowString() << " RSVP " << context
                                << " route provider miss for receiver=" << destination
                                << ", fallback downstream=" << fallback);
        decision.found = (fallback != Ipv4Address::GetAny() && fallback != zero);
        return decision;
    }

    if (route.nextHop == Ipv4Address::GetAny() || route.nextHop == zero)
    {
        NS_LOG_WARN(NowString() << " RSVP " << context
                                << " route provider returned invalid nextHop for receiver="
                                << destination << ", fallback downstream=" << fallback);
        decision.found = (fallback != Ipv4Address::GetAny() && fallback != zero);
        return decision;
    }

    NS_LOG_INFO(NowString() << " RSVP " << context
                            << " route provider selected nextHop=" << route.nextHop
                            << " receiver=" << destination);
    decision.nextHop = route.nextHop;
    decision.usedRouteProvider = true;
    decision.interfaceIndex = route.interfaceIndex;
    decision.metric = route.metric;
    decision.found = true;
    return decision;
}

Ipv4Address
RsvpApp::ResolveDownstreamNextHop(Ipv4Address destination,
                                  const std::string& context,
                                  bool* usedRouteProvider) const
{
    const auto decision = ResolveDownstreamRoute(destination, context);
    if (usedRouteProvider)
    {
        *usedRouteProvider = decision.usedRouteProvider;
    }
    return decision.found ? decision.nextHop : Ipv4Address::GetAny();
}

Ipv4Address
RsvpApp::ResolvePathTearNextHop(const RsvpHeader& header, const std::string& context) const
{
    const Ipv4Address zero("0.0.0.0");
    const auto pathStateIt = std::find_if(m_pathStates.begin(),
                                          m_pathStates.end(),
                                          [&header](const PathState& state) {
                                              return state.sessionId == header.GetSessionId() &&
                                                     state.sender == header.GetSender();
                                          });

    if (pathStateIt != m_pathStates.end())
    {
        if (pathStateIt->downstreamNextHop != Ipv4Address::GetAny() &&
            pathStateIt->downstreamNextHop != zero)
        {
            NS_LOG_INFO(NowString() << " PATH_TEAR " << context << " uses PathState nextHop="
                                    << pathStateIt->downstreamNextHop
                                    << " session=" << header.GetSessionId());
            return pathStateIt->downstreamNextHop;
        }
        NS_LOG_WARN(NowString() << " PATH_TEAR " << context
                                << " has invalid PathState nextHop for session="
                                << header.GetSessionId());
    }
    else
    {
        NS_LOG_WARN(NowString() << " PATH_TEAR " << context
                                << " has no PathState nextHop for session="
                                << header.GetSessionId());
    }

    Ipv4Address receiverAddress = header.GetReceiver();
    if (receiverAddress == Ipv4Address::GetAny())
    {
        receiverAddress = ResolveReceiverAddressForSession(header.GetSessionId());
    }

    const auto decision = ResolveDownstreamRoute(receiverAddress, context);
    if (!decision.found || decision.nextHop == Ipv4Address::GetAny() || decision.nextHop == zero)
    {
        NS_LOG_WARN(NowString() << " PATH_TEAR " << context
                                << " cannot resolve downstream nextHop for receiver="
                                << receiverAddress << " session=" << header.GetSessionId()
                                << " downstream=" << m_downstreamAddress);
        return Ipv4Address::GetAny();
    }

    NS_LOG_INFO(NowString() << " PATH_TEAR " << context
                            << " fallback resolve nextHop=" << decision.nextHop
                            << " receiver=" << receiverAddress
                            << " usedRouteProvider="
                            << (decision.usedRouteProvider ? "true" : "false")
                            << " fallbackDownstream=" << m_downstreamAddress);
    return decision.nextHop;
}

Ipv4Address
RsvpApp::ResolveUpstreamPreviousHop(const RsvpHeader& header, const std::string& context) const
{
    const Ipv4Address fallback = m_upstreamAddress;
    const Ipv4Address zero("0.0.0.0");

    auto it = std::find_if(m_pathStates.begin(),
                           m_pathStates.end(),
                           [&header](const PathState& state) {
                               return state.sessionId == header.GetSessionId() &&
                                      state.sender == header.GetSender();
                           });

    if (it != m_pathStates.end())
    {
        if (it->previousHop != Ipv4Address::GetAny() && it->previousHop != zero)
        {
            NS_LOG_INFO(NowString() << " RESV " << context << " uses PathState previousHop="
                                    << it->previousHop << " session=" << header.GetSessionId());
            return it->previousHop;
        }
        NS_LOG_WARN(NowString() << " RESV " << context
                                << " has invalid PathState previousHop for session="
                                << header.GetSessionId() << ", fallback upstream=" << fallback);
    }
    else
    {
        NS_LOG_WARN(NowString() << " RESV " << context
                                << " has no PathState previousHop for session="
                                << header.GetSessionId() << ", fallback upstream=" << fallback);
    }

    if (fallback != Ipv4Address::GetAny() && fallback != zero)
    {
        return fallback;
    }
    return Ipv4Address::GetAny();
}

bool
RsvpApp::IsLocalAddress(Ipv4Address address) const
{
    if (address == Ipv4Address::GetAny() || address == Ipv4Address::GetLoopback())
    {
        return false;
    }

    Ptr<Ipv4> ipv4 = GetNode()->GetObject<Ipv4>();
    if (!ipv4)
    {
        return false;
    }

    for (uint32_t interface = 1; interface < ipv4->GetNInterfaces(); ++interface)
    {
        const uint32_t nAddresses = ipv4->GetNAddresses(interface);
        for (uint32_t addrIndex = 0; addrIndex < nAddresses; ++addrIndex)
        {
            if (ipv4->GetAddress(interface, addrIndex).GetLocal() == address)
            {
                return true;
            }
        }
    }
    return false;
}

bool
RsvpApp::IsSessionSender(const RsvpHeader& header) const
{
    if (IsLocalAddress(header.GetSender()))
    {
        return true;
    }

    const auto* senderConfig = FindSenderSessionConfig(header.GetSessionId());
    if (senderConfig)
    {
        if (senderConfig->senderAddress != Ipv4Address::GetAny() &&
            IsLocalAddress(senderConfig->senderAddress))
        {
            return true;
        }
        return true;
    }

    if (m_role == SENDER)
    {
        const Ipv4Address localAddress = GetNodePrimaryAddress();
        if (localAddress == Ipv4Address::GetAny())
        {
            return header.GetSessionId() == m_sessionId;
        }
        return header.GetSessionId() == m_sessionId && header.GetSender() == localAddress;
    }

    return false;
}

bool
RsvpApp::IsSessionReceiver(const RsvpHeader& header) const
{
    if (IsLocalAddress(header.GetReceiver()))
    {
        return true;
    }

    const auto* receiverConfig = FindReceiverReservationConfig(header.GetSessionId());
    if (receiverConfig)
    {
        if (receiverConfig->receiverAddress == Ipv4Address::GetAny())
        {
            return true;
        }
        if (IsLocalAddress(receiverConfig->receiverAddress))
        {
            if (header.GetReceiver() == Ipv4Address::GetAny() ||
                header.GetReceiver() == receiverConfig->receiverAddress)
            {
                return true;
            }
        }
    }

    if (m_role == RECEIVER)
    {
        const Ipv4Address localAddress = GetNodePrimaryAddress();
        if (header.GetReceiver() != Ipv4Address::GetAny() && IsLocalAddress(header.GetReceiver()))
        {
            return true;
        }
        if (m_receiverAddress != Ipv4Address::GetAny() && IsLocalAddress(m_receiverAddress))
        {
            if (header.GetReceiver() == Ipv4Address::GetAny() || header.GetReceiver() == m_receiverAddress)
            {
                return true;
            }
        }
        return header.GetReceiver() != Ipv4Address::GetAny() && header.GetReceiver() == localAddress;
    }

    return false;
}

Ipv4Address
RsvpApp::ResolveSenderAddressForSession(uint32_t sessionId) const
{
    const auto* config = FindSenderSessionConfig(sessionId);
    if (config && config->senderAddress != Ipv4Address::GetAny())
    {
        return config->senderAddress;
    }
    return GetNodePrimaryAddress();
}

Ipv4Address
RsvpApp::ResolveReceiverAddressForSession(uint32_t sessionId) const
{
    const auto* senderConfig = FindSenderSessionConfig(sessionId);
    if (senderConfig && senderConfig->receiverAddress != Ipv4Address::GetAny())
    {
        return senderConfig->receiverAddress;
    }

    const auto* receiverConfig = FindReceiverReservationConfig(sessionId);
    if (receiverConfig && receiverConfig->receiverAddress != Ipv4Address::GetAny())
    {
        return receiverConfig->receiverAddress;
    }

    return m_receiverAddress;
}

uint32_t
RsvpApp::ResolveRequestedBandwidthForSession(uint32_t sessionId) const
{
    const auto* receiverConfig = FindReceiverReservationConfig(sessionId);
    if (receiverConfig)
    {
        return receiverConfig->requestedBandwidthKbps;
    }

    const auto* senderConfig = FindSenderSessionConfig(sessionId);
    if (senderConfig && senderConfig->requestedBandwidthKbps > 0)
    {
        return senderConfig->requestedBandwidthKbps;
    }

    return m_requestedBandwidth;
}

bool
RsvpApp::ResolveNodeIdByAddress(Ipv4Address address, uint32_t& nodeId) const
{
    if (address == Ipv4Address::GetAny() || address == Ipv4Address::GetLoopback())
    {
        return false;
    }

    const uint32_t nodeCount = NodeList::GetNNodes();
    for (uint32_t i = 0; i < nodeCount; ++i)
    {
        Ptr<Node> node = NodeList::GetNode(i);
        if (!node)
        {
            continue;
        }
        Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
        if (!ipv4)
        {
            continue;
        }

        for (uint32_t ifIndex = 0; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
        {
            for (uint32_t addrIndex = 0; addrIndex < ipv4->GetNAddresses(ifIndex); ++addrIndex)
            {
                if (ipv4->GetAddress(ifIndex, addrIndex).GetLocal() == address)
                {
                    nodeId = node->GetId();
                    return true;
                }
            }
        }
    }
    return false;
}

bool
RsvpApp::IsOspfMrProviderAvailable() const
{
    if (!m_routeProvider)
    {
        return false;
    }
    return DynamicCast<OspfRsvpRouteProvider>(m_routeProvider) != nullptr;
}

void
RsvpApp::CacheInstalledMrPaths(uint32_t baseSessionId,
                               uint32_t groupId,
                               const std::vector<uint32_t>& pathIds)
{
    std::vector<uint32_t> cached;
    cached.reserve(pathIds.size());
    for (uint32_t pathId : pathIds)
    {
        if (pathId == 0)
        {
            continue;
        }
        if (std::find(cached.begin(), cached.end(), pathId) == cached.end())
        {
            cached.push_back(pathId);
        }
    }
    std::sort(cached.begin(), cached.end());
    m_mrInstalledPathIdsBySessionGroup[MakeMrInstallKey(baseSessionId, groupId)] = cached;
}

void
RsvpApp::CleanupMrPathsForSession(uint32_t baseSessionId, uint32_t groupId)
{
    if (baseSessionId == 0)
    {
        return;
    }

    const uint32_t effectiveGroupId = (groupId == 0) ? m_mrGroupId : groupId;
    const uint64_t installKey = MakeMrInstallKey(baseSessionId, effectiveGroupId);

    std::vector<uint32_t> pathIds;
    auto it = m_mrInstalledPathIdsBySessionGroup.find(installKey);
    if (it != m_mrInstalledPathIdsBySessionGroup.end())
    {
        pathIds = it->second;
        m_mrInstalledPathIdsBySessionGroup.erase(it);
    }

    for (const auto& state : m_pathStates)
    {
        if (!state.mrEnabled || state.baseSessionId != baseSessionId ||
            state.mrGroupId != effectiveGroupId || state.mrPathId == 0)
        {
            continue;
        }
        if (std::find(pathIds.begin(), pathIds.end(), state.mrPathId) == pathIds.end())
        {
            pathIds.push_back(state.mrPathId);
        }
    }

    for (const auto& state : m_resvStates)
    {
        if (!state.mrEnabled || state.baseSessionId != baseSessionId ||
            state.mrGroupId != effectiveGroupId || state.mrPathId == 0)
        {
            continue;
        }
        if (std::find(pathIds.begin(), pathIds.end(), state.mrPathId) == pathIds.end())
        {
            pathIds.push_back(state.mrPathId);
        }
    }

    for (const auto& entry : m_mrSenderPathNextHop)
    {
        const uint32_t entryGroupId = static_cast<uint32_t>(entry.first >> 32);
        const uint32_t entryPathId = static_cast<uint32_t>(entry.first & 0xFFFFFFFFu);
        if (entryGroupId != effectiveGroupId || entryPathId == 0)
        {
            continue;
        }
        if (std::find(pathIds.begin(), pathIds.end(), entryPathId) == pathIds.end())
        {
            pathIds.push_back(entryPathId);
        }
    }

    std::sort(pathIds.begin(), pathIds.end());

    if (pathIds.empty())
    {
        m_mrInstallAttemptedKeys.erase(installKey);
        return;
    }

    const auto forwarders = CollectAllQosForwarders();
    for (uint32_t pathId : pathIds)
    {
        m_mrSenderPathNextHop.erase(MakeMrKey(effectiveGroupId, pathId));

        const uint32_t childSessionId = MakeMrSubSessionId(baseSessionId, pathId);
        for (const auto& forwarder : forwarders)
        {
            if (!forwarder)
            {
                continue;
            }
            forwarder->UnregisterMrPath(effectiveGroupId, pathId);
            forwarder->RemoveProtectedSession(childSessionId);
            forwarder->UnregisterSessionReceiver(childSessionId);
        }
    }

    m_mrInstallAttemptedKeys.erase(installKey);
}

bool
RsvpApp::BuildAndInstallMrPathsFromRouteProvider(uint32_t baseSessionId,
                                                 uint32_t groupId,
                                                 bool forceReinstall)
{
    if (!m_enableMrRsvp || m_role != SENDER || baseSessionId == 0)
    {
        return false;
    }

    Ptr<OspfRsvpRouteProvider> ospfProvider = DynamicCast<OspfRsvpRouteProvider>(m_routeProvider);
    if (!ospfProvider)
    {
        return false;
    }

    const uint32_t effectiveGroupId = (groupId == 0) ? m_mrGroupId : groupId;
    const uint64_t installKey = MakeMrInstallKey(baseSessionId, effectiveGroupId);
    auto cachedIt = m_mrInstalledPathIdsBySessionGroup.find(installKey);
    const bool hasInstalledPaths =
        (cachedIt != m_mrInstalledPathIdsBySessionGroup.end() && !cachedIt->second.empty());
    if (!forceReinstall && hasInstalledPaths)
    {
        return true;
    }
    if (!forceReinstall &&
        m_mrInstallAttemptedKeys.find(installKey) != m_mrInstallAttemptedKeys.end())
    {
        return false;
    }

    if (!ContainsSessionId(m_establishedReservations, baseSessionId))
    {
        NS_LOG_WARN(NowString() << " Skip MR auto-install: base reservation is not established"
                                << " baseSession=" << baseSessionId);
        return false;
    }

    const Ipv4Address receiverAddress = ResolveReceiverAddressForSession(baseSessionId);
    uint32_t dstNodeId = 0;
    if (!ResolveNodeIdByAddress(receiverAddress, dstNodeId))
    {
        NS_LOG_WARN(NowString() << " MR auto-install failed: receiver address cannot resolve node id"
                                << " baseSession=" << baseSessionId
                                << " receiver=" << receiverAddress);
        return false;
    }

    Ptr<Node> node = GetNode();
    if (!node)
    {
        NS_LOG_WARN(NowString() << " MR auto-install failed: sender node is null"
                                << " baseSession=" << baseSessionId);
        return false;
    }
    const uint32_t srcNodeId = node->GetId();
    const uint32_t requestedPathCount = std::max<uint32_t>(1u, std::min<uint32_t>(3u, m_mrTargetPathCount));
    const uint32_t minInstalledPaths = m_mrStrictPathCount ? requestedPathCount : m_mrMinActivePaths;

    if (forceReinstall || hasInstalledPaths)
    {
        // Re-install should not leave stale mrPath/child-session forwarding state.
        CleanupMrPathsForSession(baseSessionId, effectiveGroupId);
    }
    m_mrInstallAttemptedKeys.insert(installKey);

    const bool buildOk = ospfProvider->BuildMrPaths(srcNodeId, dstNodeId, requestedPathCount);
    if (!buildOk)
    {
        NS_LOG_WARN(NowString() << " MR auto-install: BuildMrPaths not fully satisfied"
                                << " src=" << srcNodeId << " dst=" << dstNodeId
                                << " requestedPathCount=" << requestedPathCount);
    }

    const MrPathInstallResult install = InstallMrPathTableToForwarders(ospfProvider,
                                                                        srcNodeId,
                                                                        dstNodeId,
                                                                        baseSessionId,
                                                                        effectiveGroupId,
                                                                        requestedPathCount,
                                                                        m_mrStrictPathCount,
                                                                        minInstalledPaths,
                                                                        m_padMissingMrPathsWithPrimary);
    if (!install.success)
    {
        NS_LOG_WARN(NowString() << " MR auto-install failed: baseSession=" << baseSessionId
                                << " group=" << effectiveGroupId
                                << " requestedPathCount=" << requestedPathCount
                                << " minInstalledPaths=" << minInstalledPaths
                                << " padMissingMrPathsWithPrimary="
                                << (m_padMissingMrPathsWithPrimary ? "true" : "false")
                                << " strictPathCount=" << (m_mrStrictPathCount ? "true" : "false")
                                << " reason=" << install.reason);
        return false;
    }

    CacheInstalledMrPaths(baseSessionId, effectiveGroupId, install.installedPathIds);
    for (uint32_t pathId : install.installedPathIds)
    {
        const auto entries = ospfProvider->GetMrPathEntries(srcNodeId, dstNodeId, pathId);
        if (!entries.empty())
        {
            m_mrSenderPathNextHop[MakeMrKey(effectiveGroupId, pathId)] = entries.front().nextHopAddress;
        }
    }

    NS_LOG_INFO(NowString() << " MR auto-install success: baseSession=" << baseSessionId
                            << " group=" << effectiveGroupId
                            << " requestedPathCount=" << requestedPathCount
                            << " installedPathCount=" << install.installedPathCount
                            << " realDistinctPathCount=" << install.realDistinctPathCount
                            << " syntheticPathCount=" << install.syntheticPathCount);
    return true;
}

bool
RsvpApp::TryInstallMrPathsFromRouteProvider(uint32_t baseSessionId)
{
    return BuildAndInstallMrPathsFromRouteProvider(baseSessionId, m_mrGroupId, false);
}

bool
RsvpApp::ReinstallMrPathsForSession(uint32_t baseSessionId, uint32_t groupId)
{
    const uint32_t effectiveGroupId = (groupId == 0) ? m_mrGroupId : groupId;
    const bool ok = BuildAndInstallMrPathsFromRouteProvider(baseSessionId, effectiveGroupId, true);
    NS_LOG_INFO(NowString() << " Explicit MR reinstall result: baseSession=" << baseSessionId
                            << " group=" << effectiveGroupId
                            << " success=" << (ok ? "true" : "false"));
    return ok;
}

void
RsvpApp::SendPathTear()
{
    SendPathTear(m_sessionId);
}

void
RsvpApp::SendPathTear(uint32_t sessionId)
{
    NS_LOG_FUNCTION(this << sessionId);

    if (!m_running)
    {
        return;
    }

    if (m_enableMrRsvp && sessionId == m_sessionId)
    {
        const auto pathIds = GetMrEstablishedPathIds(sessionId, m_mrGroupId);
        if (pathIds.empty())
        {
            NS_LOG_INFO(NowString() << " MR path set is empty; fallback to base PathTear"
                                    << " session=" << sessionId);
        }
        else
        {
            for (uint32_t pathId : pathIds)
            {
                Ipv4Address nextHop = Ipv4Address::GetAny();
                if (!LookupMrDownstreamNextHop(m_mrGroupId, pathId, nextHop) ||
                    nextHop == Ipv4Address::GetAny())
                {
                    continue;
                }

                RsvpHeader header;
                header.SetMessageType(RsvpHeader::PATH_TEAR);
                header.SetSessionId(MakeMrSubSessionId(sessionId, pathId));
                header.SetSender(ResolveSenderAddressForSession(sessionId));
                header.SetReceiver(ResolveReceiverAddressForSession(sessionId));
                header.SetRequestedBandwidth(0);
                header.SetErrorCode(RsvpHeader::NO_ERROR);
                header.SetMrEnabled(true);
                header.SetMrGroupId(m_mrGroupId);
                header.SetMrPathCount(m_mrTargetPathCount);
                header.SetMrPathId(pathId);
                header.SetMrMode(RsvpHeader::MR_MODE_DUPLICATE);

                SendWithHeader(header, nextHop);
            }
            for (uint32_t pathId : pathIds)
            {
                ReleaseSessionState(MakeMrSubSessionId(sessionId, pathId), true);
            }
            CleanupMrPathsForSession(sessionId, m_mrGroupId);
            return;
        }
    }

    const Ipv4Address receiverAddress = ResolveReceiverAddressForSession(sessionId);
    if (receiverAddress == Ipv4Address::GetAny())
    {
        NS_LOG_INFO(NowString() << " Sender missing downstream/receiver address; PathTear not sent");
        return;
    }

    const Ipv4Address nextHop = ResolveDownstreamNextHop(receiverAddress, "PathTear");
    if (nextHop == Ipv4Address::GetAny())
    {
        NS_LOG_INFO(NowString() << " Sender missing downstream address; PathTear not sent");
        return;
    }

    RsvpHeader header;
    header.SetMessageType(RsvpHeader::PATH_TEAR);
    header.SetSessionId(sessionId);
    header.SetSender(ResolveSenderAddressForSession(sessionId));
    header.SetReceiver(receiverAddress);
    header.SetRequestedBandwidth(0);
    header.SetErrorCode(RsvpHeader::NO_ERROR);

    ReleaseSessionState(sessionId, true);
    SendWithHeader(header, nextHop);
    NS_LOG_INFO(NowString() << " Sender sent PathTear: session=" << sessionId
                            << " nextHop=" << nextHop);
}

void
RsvpApp::SendResvTear()
{
    TriggerResvTear(m_sessionId);
}

void
RsvpApp::TriggerResvTear(uint32_t sessionId)
{
    NS_LOG_FUNCTION(this);

    if (!m_running)
    {
        return;
    }

    if (m_upstreamAddress == Ipv4Address::GetAny())
    {
        NS_LOG_INFO(NowString() << " Receiver missing upstream address; ResvTear not sent");
        return;
    }

    NS_LOG_INFO(NowString() << " Receiver abandoning reservation: session=" << sessionId);

    RsvpHeader header;
    header.SetMessageType(RsvpHeader::RESV_TEAR);
    header.SetSessionId(sessionId);
    header.SetSender(Ipv4Address::GetAny());
    header.SetReceiver(GetNodePrimaryAddress());
    header.SetRequestedBandwidth(0);
    header.SetErrorCode(RsvpHeader::NO_ERROR);

    RemoveResvState(sessionId, false);
    SendWithHeader(header, m_upstreamAddress);
    NS_LOG_INFO(NowString() << " Receiver sent ResvTear: session=" << sessionId);
}

bool
RsvpApp::HasPathState(uint32_t sessionId) const
{
    for (const auto& state : m_pathStates)
    {
        if (state.sessionId == sessionId)
        {
            return true;
        }
    }
    return false;
}

bool
RsvpApp::HasResvState(uint32_t sessionId) const
{
    for (const auto& state : m_resvStates)
    {
        if (state.sessionId == sessionId)
        {
            return true;
        }
    }
    return false;
}

bool
RsvpApp::HasEstablishedReservation(uint32_t sessionId) const
{
    return ContainsSessionId(m_establishedReservations, sessionId);
}

bool
RsvpApp::HasReceivedResvErr(uint32_t sessionId) const
{
    return ContainsSessionId(m_receivedResvErrSessions, sessionId);
}

uint32_t
RsvpApp::GetPathErrCount() const
{
    return m_receivedPathErrCount;
}

uint8_t
RsvpApp::GetLastPathErrCode() const
{
    return m_lastPathErrCode;
}

uint16_t
RsvpApp::GetLastPathErrValue() const
{
    return m_lastPathErrValue;
}

Ipv4Address
RsvpApp::GetLastPathErrNode() const
{
    return m_lastPathErrNode;
}

uint32_t
RsvpApp::GetLastPathErrSessionId() const
{
    return m_lastPathErrSessionId;
}

bool
RsvpApp::HasTriggeredAutoTeardown(uint32_t sessionId) const
{
    return ContainsSessionId(m_autoTeardownSessions, sessionId);
}

uint32_t
RsvpApp::GetParseErrorPathErrSentCount() const
{
    return m_parseErrorPathErrSentCount;
}

uint32_t
RsvpApp::GetParseErrorResvErrSentCount() const
{
    return m_parseErrorResvErrSentCount;
}

uint32_t
RsvpApp::GetReservedCapacity() const
{
    return m_reservedCapacity;
}

uint32_t
RsvpApp::GetMrEstablishedPathCount(uint32_t baseSessionId, uint32_t groupId) const
{
    return static_cast<uint32_t>(GetMrEstablishedPathIds(baseSessionId, groupId).size());
}

std::vector<uint32_t>
RsvpApp::GetMrEstablishedPathIds(uint32_t baseSessionId, uint32_t groupId) const
{
    const uint32_t effectiveGroupId = (groupId == 0) ? m_mrGroupId : groupId;
    const uint64_t installKey = MakeMrInstallKey(baseSessionId, effectiveGroupId);
    auto cachedIt = m_mrInstalledPathIdsBySessionGroup.find(installKey);
    if (cachedIt != m_mrInstalledPathIdsBySessionGroup.end())
    {
        return cachedIt->second;
    }

    std::vector<uint32_t> pathIds;
    for (const auto& state : m_resvStates)
    {
        if (!state.mrEnabled || state.baseSessionId != baseSessionId ||
            state.mrGroupId != effectiveGroupId)
        {
            continue;
        }
        if (!ContainsSessionId(m_establishedReservations, state.sessionId))
        {
            continue;
        }
        if (std::find(pathIds.begin(), pathIds.end(), state.mrPathId) == pathIds.end())
        {
            pathIds.push_back(state.mrPathId);
        }
    }
    std::sort(pathIds.begin(), pathIds.end());
    return pathIds;
}

bool
RsvpApp::LookupMrDownstreamNextHop(uint32_t groupId, uint32_t pathId, Ipv4Address& nextHop) const
{
    nextHop = Ipv4Address::GetAny();
    const auto it = m_mrSenderPathNextHop.find(MakeMrKey(groupId, pathId));
    if (it != m_mrSenderPathNextHop.end())
    {
        nextHop = it->second;
        return true;
    }

    const auto pathStateIt = FindMrPathState(groupId, pathId);
    if (pathStateIt == m_pathStates.end())
    {
        return false;
    }
    if (pathStateIt->downstreamNextHop == Ipv4Address::GetAny())
    {
        return false;
    }
    nextHop = pathStateIt->downstreamNextHop;
    return true;
}

void
RsvpApp::DoDispose()
{
    NS_LOG_FUNCTION(this);

    if (m_pathEvent.IsRunning())
    {
        Simulator::Cancel(m_pathEvent);
    }
    for (auto& entry : m_senderSessions)
    {
        if (entry.second.pathRefreshEvent.IsRunning())
        {
            Simulator::Cancel(entry.second.pathRefreshEvent);
        }
    }
    if (m_softStateCheckEvent.IsRunning())
    {
        Simulator::Cancel(m_softStateCheckEvent);
    }

    if (m_socket)
    {
        m_socket->Close();
        m_socket = nullptr;
    }

    m_pathStates.clear();
    m_resvStates.clear();
    m_establishedReservations.clear();
    m_receivedResvErrSessions.clear();
    m_receivedPathErrCount = 0;
    m_lastPathErrCode = RsvpHeader::NO_ERROR;
    m_lastPathErrValue = 0;
    m_lastPathErrNode = Ipv4Address::GetAny();
    m_lastPathErrSessionId = 0;
    m_autoTeardownSessions.clear();
    m_interfaceCapacitiesKbps.clear();
    m_interfaceReservedKbps.clear();
    m_interfaceSessionReservationsKbps.clear();
    m_senderSessions.clear();
    m_receiverReservations.clear();
    m_mrSenderPathNextHop.clear();
    m_mrInstalledPathIdsBySessionGroup.clear();
    m_mrInstallAttemptedKeys.clear();
    m_qosForwarder = nullptr;
    m_routeProvider = nullptr;

    Application::DoDispose();
}

void
RsvpApp::StartApplication()
{
    NS_LOG_FUNCTION(this);

    if (!m_enabled)
    {
        NS_LOG_INFO(NowString() << " RsvpApp is disabled; skipping start");
        return;
    }

    if (m_running)
    {
        return;
    }

    m_running = true;

    if (!m_socket)
    {
        m_socket = Socket::CreateSocket(GetNode(), UdpSocketFactory::GetTypeId());

        // All roles (SENDER, ROUTER, RECEIVER) bind to RSVP port
        // SENDER needs to receive RESV messages on this port
        if (m_socket->Bind(InetSocketAddress(Ipv4Address::GetAny(), m_port)) < 0)
        {
            NS_LOG_ERROR("RsvpApp bind failed on node " << GetNode()->GetId());
            m_running = false;
            return;
        }

        // Enable socket to receive packets sent to any interface address on this node
        m_socket->SetAllowBroadcast(true);
        m_socket->SetRecvPktInfo(true);

        m_socket->SetRecvCallback(MakeCallback(&RsvpApp::HandleRead, this));

        // VERIFICATION LOG: RSVP app started and socket bound
        std::string roleStr = (m_role == SENDER) ? "SENDER" : (m_role == RECEIVER) ? "RECEIVER" : "ROUTER";
        Address boundAddr;
        m_socket->GetSockName(boundAddr);
        uint16_t boundPort = 0;
        if (InetSocketAddress::IsMatchingType(boundAddr))
        {
            boundPort = InetSocketAddress::ConvertFrom(boundAddr).GetPort();
        }
        if (RsvpVerifyLog::IsRsvpControlEnabled())
        {
            std::cout << "[VERIFY-RSVP-START] time=" << Simulator::Now().GetSeconds()
                      << " node=" << GetNode()->GetId()
                      << " role=" << roleStr
                      << " boundPort=" << boundPort
                      << " rsvpPort=" << m_port
                      << " sessionId=" << m_sessionId
                      << " enableMrRsvp=" << (m_enableMrRsvp ? "true" : "false")
                      << " mrSetupMode=" << (m_mrSetupMode == SIGNAL_PER_PATH ? "SIGNAL_PER_PATH" : "INSTALL_ONLY")
                      << std::endl;
        }
    }

    ScheduleSoftStateCheck();

    if (m_role == SENDER && m_pathRefreshEnabled)
    {
        m_pathEvent = Simulator::Schedule(Seconds(0.0),
                                          static_cast<void (RsvpApp::*)()>(&RsvpApp::SendPath),
                                          this);
    }

    if (m_pathRefreshEnabled)
    {
        for (auto& entry : m_senderSessions)
        {
            if (entry.second.active)
            {
                entry.second.pathRefreshEvent = Simulator::Schedule(Seconds(0.0),
                                                                    &RsvpApp::RunPathRefresh,
                                                                    this,
                                                                    entry.first);
            }
        }
    }
}

void
RsvpApp::StopApplication()
{
    NS_LOG_FUNCTION(this);

    if (!m_running)
    {
        return;
    }

    m_running = false;

    if (m_pathEvent.IsRunning())
    {
        Simulator::Cancel(m_pathEvent);
    }
    for (auto& entry : m_senderSessions)
    {
        if (entry.second.pathRefreshEvent.IsRunning())
        {
            Simulator::Cancel(entry.second.pathRefreshEvent);
        }
    }
    if (m_softStateCheckEvent.IsRunning())
    {
        Simulator::Cancel(m_softStateCheckEvent);
    }

    if (m_socket)
    {
        m_socket->Close();
        m_socket = nullptr;
    }
}

void
RsvpApp::HandleRead(Ptr<Socket> socket)
{
    NS_LOG_FUNCTION(this << socket);

    Address from;
    Ptr<Packet> packet;
    while ((packet = socket->RecvFrom(from)))
    {
        if (packet->GetSize() == 0)
        {
            continue;
        }

        // VERIFICATION LOG: Packet received at socket level
        Ipv4Address fromAddr = Ipv4Address::GetAny();
        if (InetSocketAddress::IsMatchingType(from))
        {
            fromAddr = InetSocketAddress::ConvertFrom(from).GetIpv4();
        }
        if (RsvpVerifyLog::IsHighFreqEnabled())
        {
            if (RsvpVerifyLog::IsHighFreqEnabled())
            {
                std::cout << "[VERIFY-RSVP-RECV] time=" << Simulator::Now().GetSeconds()
                          << " node=" << GetNode()->GetId()
                          << " fromAddr=" << fromAddr
                          << " packetSize=" << packet->GetSize()
                          << std::endl;
            }
        }

        RsvpHeader header;
        if (packet->GetSize() < RsvpHeader::COMMON_HEADER_SIZE)
        {
            continue;
        }
        const uint32_t consumed = packet->RemoveHeader(header);
        Ipv4Address previousHop = Ipv4Address::GetAny();
        if (InetSocketAddress::IsMatchingType(from))
        {
            previousHop = InetSocketAddress::ConvertFrom(from).GetIpv4();
        }

        if (consumed == 0 || !header.IsValid())
        {
            NS_LOG_WARN(NowString() << " Drop malformed RSVP message"
                                    << " parseError="
                                    << static_cast<uint32_t>(header.GetParseError())
                                    << " parseErrorCode="
                                    << static_cast<uint32_t>(header.GetParseErrorCode())
                                    << " parseErrorValue=" << header.GetParseErrorValue());
            HandleParseErrorFeedback(header, previousHop);
            continue;
        }

        // VERIFICATION LOG: Header parsed successfully
        std::string msgTypeStr;
        switch (header.GetMessageType())
        {
        case RsvpHeader::PATH: msgTypeStr = "PATH"; break;
        case RsvpHeader::RESV: msgTypeStr = "RESV"; break;
        case RsvpHeader::PATH_ERR: msgTypeStr = "PATH_ERR"; break;
        case RsvpHeader::RESV_ERR: msgTypeStr = "RESV_ERR"; break;
        case RsvpHeader::PATH_TEAR: msgTypeStr = "PATH_TEAR"; break;
        case RsvpHeader::RESV_TEAR: msgTypeStr = "RESV_TEAR"; break;
        default: msgTypeStr = "UNKNOWN"; break;
        }
        if (RsvpVerifyLog::IsHighFreqEnabled())
        {
            std::cout << "[VERIFY-RSVP-HEADER] time=" << Simulator::Now().GetSeconds()
                      << " node=" << GetNode()->GetId()
                      << " messageType=" << msgTypeStr
                      << " sessionId=" << header.GetSessionId()
                      << " mrEnabled=" << (header.GetMrEnabled() ? "true" : "false")
                      << " baseSessionId=" << (header.GetSessionId() / 100)
                      << " mrGroupId=" << header.GetMrGroupId()
                      << " pathId=" << header.GetMrPathId()
                      << " pathCount=" << header.GetMrPathCount()
                      << std::endl;
        }

        HandleIncomingHeader(header, previousHop);
    }
}

void
RsvpApp::HandleParseErrorFeedback(const RsvpHeader& header, Ipv4Address sourceAddress)
{
    if (!ShouldSendParseErrorFeedback(header, sourceAddress))
    {
        return;
    }

    if (header.GetMessageType() == RsvpHeader::PATH)
    {
        SendPathErrForParseError(header, sourceAddress);
        return;
    }

    if (header.GetMessageType() == RsvpHeader::RESV)
    {
        SendResvErrForParseError(header, sourceAddress);
    }
}

bool
RsvpApp::ShouldSendParseErrorFeedback(const RsvpHeader& header, Ipv4Address sourceAddress) const
{
    if (!m_socket || sourceAddress == Ipv4Address::GetAny())
    {
        return false;
    }

    const uint8_t parseErrorCode = header.GetParseErrorCode();
    if (parseErrorCode != RsvpHeader::UNKNOWN_OBJECT_CLASS &&
        parseErrorCode != RsvpHeader::UNKNOWN_OBJECT_CTYPE)
    {
        return false;
    }

    // 仅对 malformed Path/Resv 反馈，避免 Tear/Error 报文触发错误风暴。
    // 这是 RFC2205 error feedback 的最小接入，不包含完整 multicast/blockade 传播逻辑。
    return header.GetMessageType() == RsvpHeader::PATH || header.GetMessageType() == RsvpHeader::RESV;
}

void
RsvpApp::SendPathErrForParseError(const RsvpHeader& invalidHeader, Ipv4Address sourceAddress)
{
    if (sourceAddress == Ipv4Address::GetAny())
    {
        return;
    }

    // 简化 PathErr 路由：回送到收包 sourceAddress。
    // 未实现 RFC2205 完整的 PHOP 状态驱动逐跳错误回传。
    RsvpHeader pathErrHeader;
    pathErrHeader.SetMessageType(RsvpHeader::PATH_ERR);
    pathErrHeader.SetSessionId(invalidHeader.GetSessionId());
    pathErrHeader.SetSender(invalidHeader.GetSender());
    pathErrHeader.SetReceiver(invalidHeader.GetReceiver());
    pathErrHeader.SetProtocolId(invalidHeader.GetProtocolId());
    pathErrHeader.SetDestinationPort(invalidHeader.GetDestinationPort());
    pathErrHeader.SetRequestedBandwidth(invalidHeader.GetRequestedBandwidth());
    pathErrHeader.SetErrorCode(invalidHeader.GetParseErrorCode());
    pathErrHeader.SetErrorValue(invalidHeader.GetParseErrorValue());
    pathErrHeader.SetErrorFlags(0);
    pathErrHeader.SetErrorNodeAddress(GetNodePrimaryAddress());
    SendWithHeader(pathErrHeader, sourceAddress);
    ++m_parseErrorPathErrSentCount;

    NS_LOG_INFO(NowString() << " Sent PathErr for parse error"
                            << " errorCode="
                            << static_cast<uint32_t>(invalidHeader.GetParseErrorCode())
                            << " errorValue=" << invalidHeader.GetParseErrorValue()
                            << " to=" << sourceAddress
                            << " (simplified routing via source address)");
}

void
RsvpApp::SendResvErrForParseError(const RsvpHeader& invalidHeader, Ipv4Address sourceAddress)
{
    if (sourceAddress == Ipv4Address::GetAny())
    {
        return;
    }

    // 简化 ResvErr 路由：回送到收包 sourceAddress。
    // 未实现 RFC2205 multicast merge / blockade 的完整错误传播。
    RsvpHeader resvErrHeader;
    resvErrHeader.SetMessageType(RsvpHeader::RESV_ERR);
    resvErrHeader.SetSessionId(invalidHeader.GetSessionId());
    resvErrHeader.SetSender(invalidHeader.GetSender());
    resvErrHeader.SetReceiver(invalidHeader.GetReceiver());
    resvErrHeader.SetProtocolId(invalidHeader.GetProtocolId());
    resvErrHeader.SetDestinationPort(invalidHeader.GetDestinationPort());
    resvErrHeader.SetRequestedBandwidth(invalidHeader.GetRequestedBandwidth());
    resvErrHeader.SetErrorCode(invalidHeader.GetParseErrorCode());
    resvErrHeader.SetErrorValue(invalidHeader.GetParseErrorValue());
    resvErrHeader.SetErrorFlags(0);
    resvErrHeader.SetErrorNodeAddress(GetNodePrimaryAddress());
    SendWithHeader(resvErrHeader, sourceAddress);
    ++m_parseErrorResvErrSentCount;

    NS_LOG_INFO(NowString() << " Sent ResvErr for parse error"
                            << " errorCode="
                            << static_cast<uint32_t>(invalidHeader.GetParseErrorCode())
                            << " errorValue=" << invalidHeader.GetParseErrorValue()
                            << " to=" << sourceAddress
                            << " (simplified routing via source address)");
}

void
RsvpApp::HandleIncomingHeader(const RsvpHeader& header, Ipv4Address previousHop)
{
    switch (header.GetMessageType())
    {
    case RsvpHeader::PATH:
        HandlePathMessage(header, previousHop);
        break;
    case RsvpHeader::RESV:
        HandleResvMessage(header);
        break;
    case RsvpHeader::PATH_ERR:
        HandlePathErrMessage(header);
        break;
    case RsvpHeader::RESV_ERR:
        HandleResvErrMessage(header);
        break;
    case RsvpHeader::PATH_TEAR:
        HandlePathTearMessage(header);
        break;
    case RsvpHeader::RESV_TEAR:
        HandleResvTearMessage(header);
        break;
    default:
        break;
    }
}

void
RsvpApp::HandlePathMessage(const RsvpHeader& header, Ipv4Address previousHop)
{
    // PATH 方向语义：
    // 1) receiver 收到 PATH 后触发 RESV（receiver-oriented reservation）；
    // 2) sender 侧忽略回流 PATH；
    // 3) 中间节点刷新/创建 PathState，并继续向下游转发。
    const bool isReceiver = IsSessionReceiver(header);
    const bool isSender = IsSessionSender(header);

    // VERIFICATION LOG: PATH message handling
    std::string roleStr = isSender ? "SENDER" : isReceiver ? "RECEIVER" : "ROUTER";
    if (RsvpVerifyLog::IsRsvpControlEnabled())
    {
        std::cout << "[VERIFY-PATH-HANDLE] time=" << Simulator::Now().GetSeconds()
                  << " node=" << GetNode()->GetId()
                  << " role=" << roleStr
                  << " sessionId=" << header.GetSessionId()
                  << " mrEnabled=" << (header.GetMrEnabled() ? "true" : "false")
                  << " pathId=" << header.GetMrPathId()
                  << " receiverAddr=" << header.GetReceiver()
                  << " isReceiver=" << (isReceiver ? "true" : "false")
                  << std::endl;
    }

    if (isReceiver)
    {
        NS_LOG_INFO(NowString() << " Receiver received Path: session=" << header.GetSessionId());
        RefreshPathState(header, previousHop);
        SendResv(header);
        return;
    }

    if (isSender)
    {
        NS_LOG_INFO(NowString() << " Sender received Path: session=" << header.GetSessionId()
                                << " (ignored)");
        return;
    }

    NS_LOG_INFO(NowString() << " Router received Path: session=" << header.GetSessionId());
    RefreshPathState(header, previousHop);
    ForwardPath(header);
}

void
RsvpApp::HandleResvMessage(const RsvpHeader& header)
{
    // RESV 方向语义：
    // - sender 收到 RESV 代表会话预留建立成功；
    // - 中间节点执行 admission control，成功则登记状态并继续向上游转发，
    //   失败则发送 ResvErr 且不占用资源。
    const bool isSender = IsSessionSender(header);
    const bool isReceiver = IsSessionReceiver(header);

    if (isSender)
    {
        NS_LOG_INFO(NowString() << " Sender received Resv: session=" << header.GetSessionId());
        RefreshResvState(header, header.GetRequestedBandwidth());
        bool newlyEstablished = false;
        if (!ContainsSessionId(m_establishedReservations, header.GetSessionId()))
        {
            m_establishedReservations.push_back(header.GetSessionId());
            newlyEstablished = true;
        }
        if (m_qosForwarder)
        {
            m_qosForwarder->AddProtectedSession(header.GetSessionId(), header.GetRequestedBandwidth());
        }

        // Install QoS state on sender's outgoing interface for device-layer classification
        if (m_qosState && header.GetMrEnabled())
        {
            // For MR-RSVP sender, find the outgoing interface for this pathId
            Ipv4Address nextHop;
            if (LookupMrDownstreamNextHop(header.GetMrGroupId(), header.GetMrPathId(), nextHop) &&
                nextHop != Ipv4Address::GetAny())
            {
                // Find the interface that can reach nextHop
                Ptr<Ipv4> ipv4 = GetNode()->GetObject<Ipv4>();
                if (ipv4)
                {
                    uint32_t outInterface = RSVP_INVALID_INTERFACE;
                    for (uint32_t i = 0; i < ipv4->GetNInterfaces(); ++i)
                    {
                        if (i == 0) continue; // Skip loopback
                        for (uint32_t j = 0; j < ipv4->GetNAddresses(i); ++j)
                        {
                            Ipv4InterfaceAddress ifaceAddr = ipv4->GetAddress(i, j);
                            Ipv4Address addr = ifaceAddr.GetLocal();
                            Ipv4Mask mask = ifaceAddr.GetMask();
                            if (addr.CombineMask(mask) == nextHop.CombineMask(mask))
                            {
                                outInterface = i;
                                break;
                            }
                        }
                        if (outInterface != RSVP_INVALID_INTERFACE)
                        {
                            break;
                        }
                    }

                    if (outInterface != RSVP_INVALID_INTERFACE)
                    {
                        const DataRate rate(static_cast<uint64_t>(header.GetRequestedBandwidth()) * 1000ull);
                        m_qosState->AddOrUpdateReservation(outInterface,
                                                         header.GetSessionId(),
                                                         rate,
                                                         header.GetSender(),
                                                         header.GetReceiver(),
                                                         header.GetMrGroupId(),
                                                         header.GetMrPathId());

                        // VERIFICATION LOG: QoS state installation on sender
                        if (RsvpVerifyLog::IsRsvpControlEnabled())
                        {
                            std::cout << "[VERIFY-QOS-STATE-INSTALL] time=" << Simulator::Now().GetSeconds()
                                      << " nodeId=" << GetNode()->GetId()
                                      << " interface=" << outInterface
                                      << " childSessionId=" << header.GetSessionId()
                                      << " pathId=" << header.GetMrPathId()
                                      << " rate=" << rate
                                      << " reason=SENDER_RESV_SUCCESS" << std::endl;
                        }
                    }
                }
            }
        }

        if (m_enableMrRsvp && !header.GetMrEnabled())
        {
            const auto installedPathIds = GetMrEstablishedPathIds(header.GetSessionId(), m_mrGroupId);
            if (newlyEstablished || installedPathIds.empty())
            {
                TryInstallMrPathsFromRouteProvider(header.GetSessionId());
            }
        }
        if (header.GetMrEnabled())
        {
            const uint32_t baseSessionId = header.GetSessionId() / 100u;
            const uint32_t activeCount =
                GetMrEstablishedPathCount(baseSessionId == 0 ? m_sessionId : baseSessionId,
                                          header.GetMrGroupId());
            NS_LOG_INFO(NowString() << " MR sender reservation progress: group="
                                    << header.GetMrGroupId() << " activePaths=" << activeCount
                                    << " minActivePaths=" << m_mrMinActivePaths
                                    << " active="
                                    << (activeCount >= m_mrMinActivePaths ? "true" : "false"));
        }
        NS_LOG_INFO(NowString() << " Reservation established");
        return;
    }

    if (isReceiver)
    {
        NS_LOG_INFO(NowString() << " Receiver received Resv: session=" << header.GetSessionId()
                                << " (ignored)");
        return;
    }

    NS_LOG_INFO(NowString() << " Router received Resv: session=" << header.GetSessionId());

    const uint32_t requested = header.GetRequestedBandwidth();
    uint32_t candidateReserved = 0;
    bool usesInterfaceAdmission = false;
    uint32_t admissionInterface = RSVP_INVALID_INTERFACE;

    auto existingState = FindResvState(header.GetSessionId(), header.GetReceiver());
    const bool hadExistingState = existingState != m_resvStates.end();
    const bool oldUsedInterfaceAdmission =
        hadExistingState ? existingState->usesInterfaceAdmission : false;
    const uint32_t oldOutgoingInterface =
        hadExistingState ? existingState->outgoingInterface : RSVP_INVALID_INTERFACE;
    const uint32_t oldReservedBandwidth = hadExistingState ? existingState->reservedBandwidth : 0;

    if (CanAdmitReservation(
            header, requested, candidateReserved, usesInterfaceAdmission, admissionInterface))
    {
        // VERIFICATION LOG: Admission control SUCCESS
        if (usesInterfaceAdmission)
        {
            const uint32_t capacity = GetInterfaceCapacity(admissionInterface);
            const uint32_t available = (capacity > candidateReserved) ? (capacity - candidateReserved) : 0;
            if (RsvpVerifyLog::IsRsvpControlEnabled())
            {
                std::cout << "[VERIFY-ADMISSION-SUCCESS] time=" << Simulator::Now().GetSeconds()
                          << " node=" << GetNode()->GetId()
                          << " childSessionId=" << header.GetSessionId()
                          << " baseSessionId=" << (header.GetSessionId() / 100)
                          << " pathId=" << (header.GetMrEnabled() ? header.GetMrPathId() : 0)
                          << " interface=" << admissionInterface
                          << " requested=" << requested
                          << " capacity=" << capacity
                          << " reserved=" << candidateReserved
                          << " available=" << available << std::endl;
            }
        }
        else
        {
            if (RsvpVerifyLog::IsRsvpControlEnabled())
            {
                std::cout << "[VERIFY-ADMISSION-SUCCESS] time=" << Simulator::Now().GetSeconds()
                          << " node=" << GetNode()->GetId()
                          << " childSessionId=" << header.GetSessionId()
                          << " baseSessionId=" << (header.GetSessionId() / 100)
                          << " pathId=" << (header.GetMrEnabled() ? header.GetMrPathId() : 0)
                          << " interface=TOTAL"
                          << " requested=" << requested
                          << " capacity=" << m_totalCapacity
                          << " reserved=" << candidateReserved
                          << " available=" << (m_totalCapacity - candidateReserved) << std::endl;
            }
        }

        if (usesInterfaceAdmission)
        {
            if (hadExistingState && !oldUsedInterfaceAdmission && oldReservedBandwidth > 0)
            {
                if (m_reservedCapacity >= oldReservedBandwidth)
                {
                    m_reservedCapacity -= oldReservedBandwidth;
                }
                else
                {
                    m_reservedCapacity = 0;
                }
            }

            if ((hadExistingState && oldUsedInterfaceAdmission &&
                 oldOutgoingInterface != admissionInterface) ||
                (!hadExistingState && HasAnyInterfaceReservation(header.GetSessionId())) ||
                (hadExistingState && !oldUsedInterfaceAdmission &&
                 HasAnyInterfaceReservation(header.GetSessionId())))
            {
                ReleaseInterfaceReservation(header.GetSessionId());
            }

            m_interfaceReservedKbps[admissionInterface] = candidateReserved;
            m_interfaceSessionReservationsKbps[admissionInterface][header.GetSessionId()] = requested;
        }
        else
        {
            if ((hadExistingState && oldUsedInterfaceAdmission) ||
                (!hadExistingState && HasAnyInterfaceReservation(header.GetSessionId())))
            {
                ReleaseInterfaceReservation(header.GetSessionId());
            }
            m_reservedCapacity = candidateReserved;
        }

        RefreshResvState(header, requested, admissionInterface, usesInterfaceAdmission);
        if (usesInterfaceAdmission && m_qosState)
        {
            const DataRate rate(static_cast<uint64_t>(requested) * 1000ull);
            m_qosState->AddOrUpdateReservation(admissionInterface,
                                             header.GetSessionId(),
                                             rate,
                                             header.GetSender(),
                                             header.GetReceiver(),
                                             header.GetMrGroupId(),
                                             header.GetMrPathId());

            // VERIFICATION LOG: QoS state installation (transit node)
            if (RsvpVerifyLog::IsRsvpControlEnabled())
            {
                std::cout << "[VERIFY-QOS-STATE-INSTALL] time=" << Simulator::Now().GetSeconds()
                          << " nodeId=" << GetNode()->GetId()
                          << " interface=" << admissionInterface
                          << " childSessionId=" << header.GetSessionId()
                          << " pathId=" << header.GetMrPathId()
                          << " rate=" << rate << std::endl;
            }
        }
        if (m_qosForwarder)
        {
            if (header.GetReceiver() != Ipv4Address::GetAny())
            {
                m_qosForwarder->RegisterSessionReceiver(header.GetSessionId(), header.GetReceiver());
            }
            if (usesInterfaceAdmission)
            {
                uint32_t qosOutgoingInterface = admissionInterface;
                if (qosOutgoingInterface == RSVP_INVALID_INTERFACE && hadExistingState)
                {
                    qosOutgoingInterface = existingState->outgoingInterface;
                }
                Ipv4Address nextHop = Ipv4Address::GetAny();
                auto pathStateIt = FindPathState(header.GetSessionId(), header.GetSender());
                if (pathStateIt != m_pathStates.end())
                {
                    nextHop = pathStateIt->downstreamNextHop;
                }

                // VERIFICATION LOG: Installing protected session with interface admission
                if (RsvpVerifyLog::IsRsvpControlEnabled())
                {
                    std::cout << "[VERIFY-INSTALL-SESSION] time=" << Simulator::Now().GetSeconds()
                              << " node=" << GetNode()->GetId()
                              << " childSessionId=" << header.GetSessionId()
                              << " baseSessionId=" << (header.GetSessionId() / 100)
                              << " pathId=" << (header.GetMrEnabled() ? header.GetMrPathId() : 0)
                              << " bandwidth=" << requested
                              << " interface=" << qosOutgoingInterface
                              << " nextHop=" << nextHop << std::endl;
                }

                m_qosForwarder->AddProtectedSession(
                    header.GetSessionId(), requested, qosOutgoingInterface, nextHop, true);
            }
            else
            {
                // VERIFICATION LOG: Installing protected session with total capacity
                if (RsvpVerifyLog::IsRsvpControlEnabled())
                {
                    std::cout << "[VERIFY-INSTALL-SESSION] time=" << Simulator::Now().GetSeconds()
                              << " node=" << GetNode()->GetId()
                              << " childSessionId=" << header.GetSessionId()
                              << " baseSessionId=" << (header.GetSessionId() / 100)
                              << " pathId=" << (header.GetMrEnabled() ? header.GetMrPathId() : 0)
                              << " bandwidth=" << requested
                              << " interface=TOTAL" << std::endl;
                }

                m_qosForwarder->AddProtectedSession(header.GetSessionId(), requested);
            }

            // In SIGNAL_PER_PATH mode, register MR path only after RESV succeeds
            if (header.GetMrEnabled() && m_mrSetupMode == SIGNAL_PER_PATH)
            {
                auto pathStateIt = FindPathState(header.GetSessionId(), header.GetSender());
                if (pathStateIt != m_pathStates.end() && pathStateIt->mrEnabled)
                {
                    // VERIFICATION LOG: Registering MR path after RESV success
                    if (RsvpVerifyLog::IsRsvpControlEnabled())
                    {
                        std::cout << "[VERIFY-REGISTER-MR-PATH] time=" << Simulator::Now().GetSeconds()
                                  << " node=" << GetNode()->GetId()
                                  << " childSessionId=" << header.GetSessionId()
                                  << " baseSessionId=" << pathStateIt->baseSessionId
                                  << " mrGroupId=" << pathStateIt->mrGroupId
                                  << " pathId=" << pathStateIt->mrPathId
                                  << " nextHop=" << pathStateIt->downstreamNextHop << std::endl;
                    }

                    m_qosForwarder->RegisterMrPath(pathStateIt->mrGroupId,
                                                   pathStateIt->mrPathId,
                                                   pathStateIt->downstreamNextHop);
                    NS_LOG_INFO(NowString() << " Registered MR path after RESV success: group="
                                            << pathStateIt->mrGroupId << " pathId=" << pathStateIt->mrPathId
                                            << " nextHop=" << pathStateIt->downstreamNextHop
                                            << " session=" << header.GetSessionId());
                }
            }
        }
        if (usesInterfaceAdmission)
        {
            NS_LOG_INFO(NowString() << " Admission accepted on interface=" << admissionInterface
                                    << " session=" << header.GetSessionId()
                                    << " requested=" << requested
                                    << " reserved=" << candidateReserved << "/"
                                    << GetInterfaceCapacity(admissionInterface) << " Kbps");
        }
        else
        {
            NS_LOG_INFO(NowString() << " Admission accepted: session=" << header.GetSessionId()
                                    << " requested=" << requested
                                    << " reserved=" << m_reservedCapacity << "/"
                                    << m_totalCapacity);
        }
        ForwardResv(header);
    }
    else
    {
        // VERIFICATION LOG: Admission control FAILED
        if (usesInterfaceAdmission)
        {
            const uint32_t existingOnInterface =
                GetInterfaceSessionReservedBandwidth(admissionInterface, header.GetSessionId());
            uint32_t baseReserved = GetInterfaceReservedBandwidth(admissionInterface);
            if (baseReserved >= existingOnInterface)
            {
                baseReserved -= existingOnInterface;
            }
            else
            {
                baseReserved = 0;
            }
            const uint32_t capacity = GetInterfaceCapacity(admissionInterface);
            const uint32_t available = (capacity > baseReserved) ? (capacity - baseReserved) : 0;

            if (RsvpVerifyLog::IsRsvpControlEnabled())
            {
                std::cout << "[VERIFY-ADMISSION-FAILED] time=" << Simulator::Now().GetSeconds()
                          << " node=" << GetNode()->GetId()
                          << " childSessionId=" << header.GetSessionId()
                          << " baseSessionId=" << (header.GetSessionId() / 100)
                          << " pathId=" << (header.GetMrEnabled() ? header.GetMrPathId() : 0)
                          << " interface=" << admissionInterface
                          << " requested=" << requested
                          << " capacity=" << capacity
                          << " reserved=" << baseReserved
                          << " available=" << available
                          << " reason=INSUFFICIENT_BANDWIDTH" << std::endl;
            }

            NS_LOG_WARN(NowString() << " Admission rejected on interface=" << admissionInterface
                                    << " session=" << header.GetSessionId()
                                    << " requested=" << requested
                                    << " available=" << available << " Kbps");
        }
        else
        {
            if (RsvpVerifyLog::IsRsvpControlEnabled())
            {
                std::cout << "[VERIFY-ADMISSION-FAILED] time=" << Simulator::Now().GetSeconds()
                          << " node=" << GetNode()->GetId()
                          << " childSessionId=" << header.GetSessionId()
                          << " baseSessionId=" << (header.GetSessionId() / 100)
                          << " pathId=" << (header.GetMrEnabled() ? header.GetMrPathId() : 0)
                          << " interface=TOTAL"
                          << " requested=" << requested
                          << " capacity=" << m_totalCapacity
                          << " reserved=" << m_reservedCapacity
                          << " available=" << (m_totalCapacity - m_reservedCapacity)
                          << " reason=INSUFFICIENT_BANDWIDTH" << std::endl;
            }

            NS_LOG_INFO(NowString() << " Admission rejected: session=" << header.GetSessionId()
                                    << " requested=" << requested
                                    << " reserved=" << m_reservedCapacity << "/" << m_totalCapacity);
        }
        SendResvErr(header);
    }
}

void
RsvpApp::HandlePathErrMessage(const RsvpHeader& header)
{
    // 最小 PathErr 接收处理：仅记录 ERROR_SPEC，不改变任何 RSVP 状态机状态。
    ++m_receivedPathErrCount;
    m_lastPathErrCode = header.GetErrorCode();
    m_lastPathErrValue = header.GetErrorValue();
    m_lastPathErrNode = header.GetErrorNodeAddress();
    m_lastPathErrSessionId = header.GetSessionId();

    NS_LOG_INFO(NowString() << " Received PathErr: session=" << header.GetSessionId()
                            << " sender=" << header.GetSender()
                            << " receiver=" << header.GetReceiver()
                            << " errorCode=" << static_cast<uint32_t>(header.GetErrorCode())
                            << " errorValue=" << header.GetErrorValue()
                            << " errorNode=" << header.GetErrorNodeAddress()
                            << " pathStateMutated=false"
                            << " resvStateMutated=false"
                            << " teardownTriggered=false");
}

void
RsvpApp::HandleResvErrMessage(const RsvpHeader& header)
{
    if (IsSessionReceiver(header))
    {
        if (!ContainsSessionId(m_receivedResvErrSessions, header.GetSessionId()))
        {
            m_receivedResvErrSessions.push_back(header.GetSessionId());
        }
        NS_LOG_INFO(NowString() << " Receiver received ResvErr: session=" << header.GetSessionId()
                                                           << " reason="
                                                           << GetResvErrReason(
                                                                  header.GetErrorCode())
                                                           << " errorCode="
                                                           << static_cast<uint32_t>(
                                                                  header.GetErrorCode())
                                                           << " errorValue="
                                                           << header.GetErrorValue());

        if (m_autoTeardownOnReject && header.GetErrorCode() == RsvpHeader::ADMISSION_REJECTED &&
            !ContainsSessionId(m_autoTeardownSessions, header.GetSessionId()))
        {
            m_autoTeardownSessions.push_back(header.GetSessionId());
            NS_LOG_INFO(NowString() << " Receiver auto-abandoning reservation after reject: session="
                        << header.GetSessionId());
            TriggerResvTear(header.GetSessionId());
        }
    }
}

void
RsvpApp::HandlePathTearMessage(const RsvpHeader& header)
{
    // PathTear 语义：沿 PATH 正向路径释放状态。
    // transit 节点先释放本地状态，再按 PathState.nextHop 或路由回退结果继续转发。
    const uint32_t sessionId = header.GetSessionId();
    Ipv4Address receiverAddress = header.GetReceiver();
    if (receiverAddress == Ipv4Address::GetAny())
    {
        receiverAddress = ResolveReceiverAddressForSession(sessionId);
    }

    const bool isReceiver = IsSessionReceiver(header);
    const bool isSender = IsSessionSender(header);

    Ipv4Address nextHop = Ipv4Address::GetAny();
    if (!isReceiver && !isSender)
    {
        nextHop = ResolvePathTearNextHop(header, "PathTearForward");
    }

    ReleaseSessionState(sessionId, true);

    if (m_role == SENDER && !header.GetMrEnabled() && sessionId != 0)
    {
        CleanupMrPathsForSession(sessionId, m_mrGroupId);
    }

    if (isReceiver)
    {
        NS_LOG_INFO(NowString() << " Receiver consumed PathTear: session=" << sessionId
                                << " receiver=" << receiverAddress);
        return;
    }

    if (!isSender)
    {
        if (nextHop == Ipv4Address::GetAny())
        {
            NS_LOG_WARN(NowString() << " Transit node cannot forward PathTear: session=" << sessionId
                                    << " receiver=" << receiverAddress
                                    << " downstream=" << m_downstreamAddress);
            return;
        }

        ForwardPathTear(header, nextHop);
        NS_LOG_INFO(NowString() << " Router forwarded PathTear: session=" << sessionId
                                << " nextHop=" << nextHop);
        return;
    }

    NS_LOG_INFO(NowString() << " Sender received PathTear: session=" << sessionId);
}

void
RsvpApp::HandleResvTearMessage(const RsvpHeader& header)
{
    const uint32_t sessionId = header.GetSessionId();

    if (m_role == ROUTER)
    {
        NS_LOG_INFO(NowString() << " Router received ResvTear: session=" << sessionId);
        RemoveResvState(sessionId, false);
        ForwardResvTear(header);
    }
    else if (m_role == SENDER)
    {
        NS_LOG_INFO(NowString() << " Sender received ResvTear: session=" << sessionId);
        RemoveResvState(sessionId, false);
        if (!header.GetMrEnabled() && sessionId != 0)
        {
            CleanupMrPathsForSession(sessionId, m_mrGroupId);
        }
    }
}

void
RsvpApp::SendMrPathSet(uint32_t baseSessionId)
{
    if (!m_running || m_role != SENDER)
    {
        return;
    }

    Ipv4Address receiverAddress = ResolveReceiverAddressForSession(baseSessionId);
    if (receiverAddress == Ipv4Address::GetAny())
    {
        NS_LOG_WARN(NowString() << " MR sender missing receiver address; PATH set not sent");
        return;
    }

    // Check if we should use OSPF MR Provider mode (SIGNAL_PER_PATH)
    Ptr<OspfRsvpRouteProvider> ospfProvider = DynamicCast<OspfRsvpRouteProvider>(m_routeProvider);
    const bool useOspfMrProvider = (m_mrSetupMode == SIGNAL_PER_PATH && ospfProvider);

    if (useOspfMrProvider)
    {
        // SIGNAL_PER_PATH mode: Build MR paths from OSPF, then send PATH for each
        uint32_t dstNodeId = 0;
        if (!ResolveNodeIdByAddress(receiverAddress, dstNodeId))
        {
            NS_LOG_WARN(NowString() << " MR sender cannot resolve receiver node ID for receiver="
                                    << receiverAddress);
            return;
        }

        Ptr<Node> node = GetNode();
        if (!node)
        {
            NS_LOG_WARN(NowString() << " MR sender node is null");
            return;
        }
        const uint32_t srcNodeId = node->GetId();
        const uint32_t requestedPathCount = std::max<uint32_t>(1u, std::min<uint32_t>(3u, m_mrTargetPathCount));

        // Build MR paths using OSPF
        const bool buildOk = ospfProvider->BuildMrPaths(srcNodeId, dstNodeId, requestedPathCount);
        if (!buildOk)
        {
            NS_LOG_WARN(NowString() << " MR sender BuildMrPaths failed for src=" << srcNodeId
                                    << " dst=" << dstNodeId << " requestedPathCount=" << requestedPathCount);
        }

        // Send PATH for each available MR path
        m_mrSenderPathNextHop.clear();
        uint32_t sentPathCount = 0;
        for (uint32_t pathId = 1; pathId <= requestedPathCount; ++pathId)
        {
            if (!ospfProvider->HasMrPath(srcNodeId, dstNodeId, pathId))
            {
                NS_LOG_INFO(NowString() << " MR sender: no path available for pathId=" << pathId);
                continue;
            }

            const auto entries = ospfProvider->GetMrPathEntries(srcNodeId, dstNodeId, pathId);
            if (entries.empty())
            {
                NS_LOG_WARN(NowString() << " MR sender: empty path entries for pathId=" << pathId);
                continue;
            }

            const Ipv4Address nextHop = entries.front().nextHopAddress;
            if (nextHop == Ipv4Address::GetAny())
            {
                NS_LOG_WARN(NowString() << " MR sender: invalid next hop for pathId=" << pathId);
                continue;
            }

            const uint32_t subSessionId = MakeMrSubSessionId(baseSessionId, pathId);

            RsvpHeader header;
            header.SetMessageType(RsvpHeader::PATH);
            header.SetSessionId(subSessionId);
            header.SetSender(ResolveSenderAddressForSession(baseSessionId));
            header.SetReceiver(receiverAddress);
            header.SetRequestedBandwidth(ResolveRequestedBandwidthForSession(baseSessionId));
            header.SetErrorCode(RsvpHeader::NO_ERROR);
            header.SetMrEnabled(true);
            header.SetMrGroupId(m_mrGroupId);
            header.SetMrPathCount(requestedPathCount);
            header.SetMrPathId(pathId);
            header.SetMrMode(RsvpHeader::MR_MODE_DUPLICATE);

            m_mrSenderPathNextHop[MakeMrKey(m_mrGroupId, pathId)] = nextHop;
            SendWithHeader(header, nextHop);
            ++sentPathCount;

            // VERIFICATION LOG: Per-subpath PATH sending
            if (RsvpVerifyLog::IsRsvpControlEnabled())
            {
                std::cout << "[VERIFY-PATH-SEND] time=" << Simulator::Now().GetSeconds()
                          << " node=" << GetNode()->GetId()
                          << " baseSessionId=" << baseSessionId
                          << " childSessionId=" << subSessionId
                          << " mrGroupId=" << m_mrGroupId
                          << " pathId=" << pathId
                          << " pathCount=" << requestedPathCount
                          << " requestedBandwidth=" << header.GetRequestedBandwidth()
                          << " nextHop=" << nextHop
                          << " mode=SIGNAL_PER_PATH" << std::endl;
            }

            NS_LOG_INFO(NowString() << " Sender sent MR Path (SIGNAL_PER_PATH): baseSession=" << baseSessionId
                                    << " subSession=" << subSessionId << " group=" << m_mrGroupId
                                    << " pathId=" << pathId << "/" << requestedPathCount
                                    << " nextHop=" << nextHop);
        }

        if (sentPathCount == 0)
        {
            NS_LOG_WARN(NowString() << " MR sender: no PATH messages sent (no valid paths)");
        }
        return;
    }

    // INSTALL_ONLY mode (legacy): Use ECMP next hops
    std::vector<RsvpRouteProvider::RsvpNextHop> nextHops;
    if (m_routeProvider)
    {
        nextHops = m_routeProvider->GetEqualCostNextHops(receiverAddress, m_mrTargetPathCount);
    }
    if (nextHops.empty())
    {
        const auto routeDecision = ResolveDownstreamRoute(receiverAddress, "MrPath");
        if (!routeDecision.found || routeDecision.nextHop == Ipv4Address::GetAny())
        {
            NS_LOG_WARN(NowString() << " MR sender cannot resolve downstream next hop for receiver="
                                    << receiverAddress);
            return;
        }
        RsvpRouteProvider::RsvpNextHop hop;
        hop.nextHop = routeDecision.nextHop;
        hop.interfaceIndex = routeDecision.interfaceIndex;
        hop.metric = routeDecision.metric;
        nextHops.push_back(hop);
    }

    if (m_mrStrictPathCount && nextHops.size() < m_mrTargetPathCount)
    {
        NS_LOG_WARN(NowString() << " MR strict path count unsatisfied: target="
                                << m_mrTargetPathCount << " found=" << nextHops.size());
        return;
    }

    m_mrSenderPathNextHop.clear();
    const uint32_t pathCount = static_cast<uint32_t>(nextHops.size());
    for (uint32_t i = 0; i < pathCount; ++i)
    {
        const uint32_t pathId = i + 1;
        const uint32_t subSessionId = MakeMrSubSessionId(baseSessionId, pathId);
        const Ipv4Address nextHop = nextHops[i].nextHop;

        RsvpHeader header;
        header.SetMessageType(RsvpHeader::PATH);
        header.SetSessionId(subSessionId);
        header.SetSender(ResolveSenderAddressForSession(baseSessionId));
        header.SetReceiver(receiverAddress);
        header.SetRequestedBandwidth(0);
        header.SetErrorCode(RsvpHeader::NO_ERROR);
        header.SetMrEnabled(true);
        header.SetMrGroupId(m_mrGroupId);
        header.SetMrPathCount(pathCount);
        header.SetMrPathId(pathId);
        header.SetMrMode(RsvpHeader::MR_MODE_DUPLICATE);

        m_mrSenderPathNextHop[MakeMrKey(m_mrGroupId, pathId)] = nextHop;
        if (m_qosForwarder)
        {
            m_qosForwarder->RegisterMrPath(m_mrGroupId, pathId, nextHop);
        }
        SendWithHeader(header, nextHop);
        NS_LOG_INFO(NowString() << " Sender sent MR Path (INSTALL_ONLY): baseSession=" << baseSessionId
                                << " subSession=" << subSessionId << " group=" << m_mrGroupId
                                << " pathId=" << pathId << "/" << pathCount
                                << " nextHop=" << nextHop);
    }
}

void
RsvpApp::SendPath()
{
    NS_LOG_FUNCTION(this);

    if (!m_running || m_role != SENDER || !m_pathRefreshEnabled)
    {
        return;
    }

    if (m_enableMrRsvp && IsOspfMrProviderAvailable())
    {
        SendMrPathSet(m_sessionId);
        ScheduleNextPath();
        return;
    }

    const Ipv4Address receiverAddress = ResolveReceiverAddressForSession(m_sessionId);
    if (receiverAddress == Ipv4Address::GetAny())
    {
        NS_LOG_INFO(NowString() << " Sender missing downstream/receiver address; PATH not sent");
        ScheduleNextPath();
        return;
    }

    const Ipv4Address nextHop = ResolveDownstreamNextHop(receiverAddress, "Path");
    if (nextHop == Ipv4Address::GetAny())
    {
        NS_LOG_INFO(NowString() << " Sender missing downstream address; PATH not sent");
        ScheduleNextPath();
        return;
    }

    RsvpHeader header;
    header.SetMessageType(RsvpHeader::PATH);
    header.SetSessionId(m_sessionId);
    header.SetSender(ResolveSenderAddressForSession(m_sessionId));
    header.SetReceiver(receiverAddress);
    header.SetRequestedBandwidth(0);
    header.SetErrorCode(RsvpHeader::NO_ERROR);

    SendWithHeader(header, nextHop);
    NS_LOG_INFO(NowString() << " Sender sent Path: session=" << m_sessionId
                            << " nextHop=" << nextHop);

    ScheduleNextPath();
}

void
RsvpApp::SendPath(uint32_t sessionId)
{
    NS_LOG_FUNCTION(this << sessionId);

    if (!m_running)
    {
        return;
    }

    if (m_enableMrRsvp && sessionId == m_sessionId && IsOspfMrProviderAvailable())
    {
        SendMrPathSet(sessionId);
        return;
    }

    const Ipv4Address receiverAddress = ResolveReceiverAddressForSession(sessionId);
    if (receiverAddress == Ipv4Address::GetAny())
    {
        NS_LOG_INFO(NowString() << " Sender missing downstream/receiver address; PATH not sent");
        return;
    }

    const Ipv4Address nextHop = ResolveDownstreamNextHop(receiverAddress, "Path");
    if (nextHop == Ipv4Address::GetAny())
    {
        NS_LOG_INFO(NowString() << " Sender missing downstream address; PATH not sent");
        return;
    }

    RsvpHeader header;
    header.SetMessageType(RsvpHeader::PATH);
    header.SetSessionId(sessionId);
    header.SetSender(ResolveSenderAddressForSession(sessionId));
    header.SetReceiver(receiverAddress);
    header.SetRequestedBandwidth(0);
    header.SetErrorCode(RsvpHeader::NO_ERROR);

    SendWithHeader(header, nextHop);
    NS_LOG_INFO(NowString() << " Sender sent Path: session=" << sessionId << " nextHop=" << nextHop);
}

void
RsvpApp::RunPathRefresh(uint32_t sessionId)
{
    auto* config = FindSenderSessionConfig(sessionId);
    if (!config || !m_running || !m_pathRefreshEnabled || !config->active)
    {
        return;
    }

    SendPath(sessionId);
    ScheduleNextPath(sessionId);
}

void
RsvpApp::ScheduleNextPath()
{
    NS_LOG_FUNCTION(this);

    if (!m_running || m_role != SENDER || !m_pathRefreshEnabled)
    {
        return;
    }

    m_pathEvent = Simulator::Schedule(m_pathInterval,
                                      static_cast<void (RsvpApp::*)()>(&RsvpApp::SendPath),
                                      this);
}

void
RsvpApp::ScheduleNextPath(uint32_t sessionId)
{
    auto* config = FindSenderSessionConfig(sessionId);
    if (!config || !m_running || !m_pathRefreshEnabled || !config->active)
    {
        return;
    }

    config->pathRefreshEvent = Simulator::Schedule(m_pathInterval,
                                                   &RsvpApp::RunPathRefresh,
                                                   this,
                                                   sessionId);
}

void
RsvpApp::ScheduleSoftStateCheck()
{
    NS_LOG_FUNCTION(this);

    if (!m_running)
    {
        return;
    }

    m_softStateCheckEvent =
        Simulator::Schedule(m_softStateCheckInterval, &RsvpApp::CheckSoftStateTimeout, this);
}

void
RsvpApp::CheckSoftStateTimeout()
{
    NS_LOG_FUNCTION(this);

    if (!m_running)
    {
        return;
    }

    // soft-state 语义：即使没有显式 Tear，也会在 refresh 中断后被动清理。
    const Time now = Simulator::Now();
    ExpirePathStates(now);
    ExpireResvStates(now);
    ScheduleSoftStateCheck();
}

void
RsvpApp::ExpirePathStates(Time now)
{
    std::vector<uint32_t> expiredSessions;
    for (const auto& state : m_pathStates)
    {
        const Time age = now - state.lastRefresh;
        if (age > m_softStateTimeout)
        {
            NS_LOG_INFO(NowString() << " PathState timeout: session=" << state.sessionId
                                    << " sender=" << state.sender
                                    << " age=" << age.GetSeconds()
                                    << "s now=" << now.GetSeconds() << "s");
            if (!ContainsSessionId(expiredSessions, state.sessionId))
            {
                expiredSessions.push_back(state.sessionId);
            }
        }
    }

    for (uint32_t sessionId : expiredSessions)
    {
        RemovePathState(sessionId);
    }
}

void
RsvpApp::ExpireResvStates(Time now)
{
    std::vector<uint32_t> expiredSessions;
    for (const auto& state : m_resvStates)
    {
        const Time age = now - state.lastRefresh;
        if (age > m_softStateTimeout)
        {
            NS_LOG_INFO(NowString() << " ResvState timeout: session=" << state.sessionId
                                    << " receiver=" << state.receiver
                                    << " age=" << age.GetSeconds()
                                    << "s now=" << now.GetSeconds() << "s"
                                    << ", releasing reservation state");
            if (!ContainsSessionId(expiredSessions, state.sessionId))
            {
                expiredSessions.push_back(state.sessionId);
            }
        }
    }

    for (uint32_t sessionId : expiredSessions)
    {
        RemoveResvState(sessionId, false);
    }
}

void
RsvpApp::ReleaseReservation(const ResvState& state)
{
    const uint32_t released = state.reservedBandwidth;
    if (m_reservedCapacity >= released)
    {
        m_reservedCapacity -= released;
    }
    else
    {
        m_reservedCapacity = 0;
    }

    NS_LOG_INFO(NowString() << " Released reservation: session=" << state.sessionId << " bandwidth=" << released
                                                  << " reserved=" << m_reservedCapacity << "/"
                                                  << m_totalCapacity);
}

void
RsvpApp::ReleaseInterfaceReservation(uint32_t sessionId)
{
    for (auto interfaceIt = m_interfaceSessionReservationsKbps.begin();
         interfaceIt != m_interfaceSessionReservationsKbps.end();)
    {
        auto sessionIt = interfaceIt->second.find(sessionId);
        if (sessionIt != interfaceIt->second.end())
        {
            const uint32_t interfaceIndex = interfaceIt->first;
            const uint32_t released = sessionIt->second;
            auto reservedIt = m_interfaceReservedKbps.find(interfaceIndex);
            if (reservedIt != m_interfaceReservedKbps.end())
            {
                if (reservedIt->second >= released)
                {
                    reservedIt->second -= released;
                }
                else
                {
                    reservedIt->second = 0;
                }
            }

            interfaceIt->second.erase(sessionIt);

            NS_LOG_INFO(NowString() << " Released interface reservation: interface="
                                    << interfaceIndex << " session=" << sessionId
                                    << " bandwidth=" << released << " reserved="
                                    << GetInterfaceReservedBandwidth(interfaceIndex) << "/"
                                    << GetInterfaceCapacity(interfaceIndex) << " Kbps");
        }

        if (interfaceIt->second.empty())
        {
            interfaceIt = m_interfaceSessionReservationsKbps.erase(interfaceIt);
        }
        else
        {
            ++interfaceIt;
        }
    }
}

void
RsvpApp::ReleaseSessionState(uint32_t sessionId, bool dueToPathTear)
{
    RemovePathState(sessionId);
    RemoveResvState(sessionId, dueToPathTear);
}

bool
RsvpApp::RemovePathState(uint32_t sessionId)
{
    bool removed = false;

    for (auto it = m_pathStates.begin(); it != m_pathStates.end();)
    {
        if (it->sessionId == sessionId)
        {
            if (it->mrEnabled)
            {
                m_mrSenderPathNextHop.erase(MakeMrKey(it->mrGroupId, it->mrPathId));
                if (m_qosForwarder)
                {
                    m_qosForwarder->UnregisterMrPath(it->mrGroupId, it->mrPathId);
                }
            }
            NS_LOG_INFO(NowString() << " PathState removed: session=" << sessionId);
            it = m_pathStates.erase(it);
            removed = true;
        }
        else
        {
            ++it;
        }
    }

    return removed;
}

bool
RsvpApp::RemoveResvState(uint32_t sessionId, bool dueToPathTear)
{
    bool removed = false;
    bool removedBaseSession = false;

    for (auto it = m_resvStates.begin(); it != m_resvStates.end();)
    {
        if (it->sessionId == sessionId)
        {
            if (!it->mrEnabled && it->baseSessionId == it->sessionId)
            {
                removedBaseSession = true;
            }
            if (dueToPathTear)
            {
                NS_LOG_INFO(NowString() << " ResvState removed due to PathTear: session=" << sessionId);
            }
            else
            {
                NS_LOG_INFO(NowString() << " ResvState removed: session=" << sessionId);
            }

            if (m_role == ROUTER && it->reservedBandwidth > 0)
            {
                // 释放语义：
                // - 若会话通过接口粒度 admission 建立，则释放接口维度预留；
                // - 否则释放总量 reservedCapacity。
                if (it->usesInterfaceAdmission)
                {
                    ReleaseInterfaceReservation(it->sessionId);
                }
                else
                {
                    ReleaseReservation(*it);
                }
            }

            it = m_resvStates.erase(it);
            removed = true;
        }
        else
        {
            ++it;
        }
    }

    if (removed)
    {
        EraseSessionId(m_establishedReservations, sessionId);
        if (m_role == SENDER && removedBaseSession)
        {
            CleanupMrPathsForSession(sessionId, m_mrGroupId);
        }
        if (m_role == ROUTER && m_qosForwarder && !HasResvState(sessionId))
        {
            m_qosForwarder->RemoveProtectedSession(sessionId);
        }
        if (m_role == ROUTER && m_qosState && !HasResvState(sessionId))
        {
            m_qosState->RemoveReservation(sessionId);
        }
    }

    return removed;
}

void
RsvpApp::SendResv(const RsvpHeader& pathHeader)
{
    NS_LOG_FUNCTION(this);

    // RESV 按 previousHop 反向返回 sender。
    // 这是简化 RSVP 中"沿 PathState 逆向回程"的核心机制。
    const Ipv4Address nextHop = ResolveUpstreamPreviousHop(pathHeader, "SendResv");
    if (nextHop == Ipv4Address::GetAny())
    {
        NS_LOG_INFO(NowString() << " Receiver missing upstream/PathState previousHop; RESV not sent");
        return;
    }

    RsvpHeader resvHeader;
    resvHeader.SetMessageType(RsvpHeader::RESV);
    resvHeader.SetSessionId(pathHeader.GetSessionId());
    resvHeader.SetSender(pathHeader.GetSender());
    resvHeader.SetReceiver(pathHeader.GetReceiver());
    resvHeader.SetRequestedBandwidth(ResolveRequestedBandwidthForSession(pathHeader.GetSessionId()));
    resvHeader.SetErrorCode(RsvpHeader::NO_ERROR);
    if (pathHeader.GetMrEnabled())
    {
        resvHeader.SetMrEnabled(true);
        resvHeader.SetMrGroupId(pathHeader.GetMrGroupId());
        resvHeader.SetMrPathCount(pathHeader.GetMrPathCount());
        resvHeader.SetMrPathId(pathHeader.GetMrPathId());
        resvHeader.SetMrMode(pathHeader.GetMrMode());
    }

    // VERIFICATION LOG: Receiver sending RESV
    if (RsvpVerifyLog::IsRsvpControlEnabled())
    {
        std::cout << "[VERIFY-RESV-SEND] time=" << Simulator::Now().GetSeconds()
                  << " node=" << GetNode()->GetId()
                  << " childSessionId=" << pathHeader.GetSessionId()
                  << " baseSessionId=" << (pathHeader.GetSessionId() / 100)
                  << " mrEnabled=" << (pathHeader.GetMrEnabled() ? "true" : "false")
                  << " mrGroupId=" << pathHeader.GetMrGroupId()
                  << " pathId=" << pathHeader.GetMrPathId()
                  << " requestedBandwidth=" << resvHeader.GetRequestedBandwidth()
                  << " nextHop=" << nextHop << std::endl;
    }

    SendWithHeader(resvHeader, nextHop);
    NS_LOG_INFO(NowString() << " Receiver sent Resv: session=" << pathHeader.GetSessionId()
                            << " nextHop=" << nextHop);
}

void
RsvpApp::SendResvErr(const RsvpHeader& resvHeader)
{
    NS_LOG_FUNCTION(this);

    if (m_downstreamAddress == Ipv4Address::GetAny())
    {
        NS_LOG_INFO(NowString() << " Router missing downstream address; ResvErr not sent");
        return;
    }

    RsvpHeader errHeader;
    errHeader.SetMessageType(RsvpHeader::RESV_ERR);
    errHeader.SetSessionId(resvHeader.GetSessionId());
    errHeader.SetSender(resvHeader.GetSender());
    errHeader.SetReceiver(resvHeader.GetReceiver());
    errHeader.SetRequestedBandwidth(resvHeader.GetRequestedBandwidth());
    errHeader.SetErrorCode(RsvpHeader::ADMISSION_CONTROL_FAILURE);
    errHeader.SetErrorValue(RsvpHeader::ERROR_VALUE_REQUESTED_BANDWIDTH_UNAVAILABLE);
    // ERROR_SPEC 的 Error Node Address 取当前节点主地址（简化实现）。
    errHeader.SetErrorNodeAddress(GetNodePrimaryAddress());
    errHeader.SetErrorFlags(0);
    if (resvHeader.GetMrEnabled())
    {
        errHeader.SetMrEnabled(true);
        errHeader.SetMrGroupId(resvHeader.GetMrGroupId());
        errHeader.SetMrPathCount(resvHeader.GetMrPathCount());
        errHeader.SetMrPathId(resvHeader.GetMrPathId());
        errHeader.SetMrMode(resvHeader.GetMrMode());
    }

    SendWithHeader(errHeader, m_downstreamAddress);
    NS_LOG_INFO(NowString() << " Router sent ResvErr: session=" << resvHeader.GetSessionId()
                                                 << " reason=AdmissionRejected"
                                                 << " errorCode="
                                                 << static_cast<uint32_t>(
                                                        RsvpHeader::ADMISSION_CONTROL_FAILURE)
                                                 << " errorValue="
                                                 << RsvpHeader::ERROR_VALUE_REQUESTED_BANDWIDTH_UNAVAILABLE);
}

void
RsvpApp::ForwardPath(const RsvpHeader& pathHeader)
{
    NS_LOG_FUNCTION(this);

    // 中间节点转发 PATH 前，先把"本节点到 receiver 的下游 nextHop/outgoingInterface"
    // 写回 PathState，供后续 RESV 反向返回与 PathTear 正向释放复用。
    Ipv4Address receiverAddress = pathHeader.GetReceiver();
    if (receiverAddress == Ipv4Address::GetAny())
    {
        receiverAddress = m_receiverAddress;
    }

    // VERIFICATION LOG: ForwardPath attempt
    if (RsvpVerifyLog::IsMrDataEnabled())
    {
        std::cout << "[VERIFY-MR-PATH-FORWARD-ATTEMPT] time=" << Simulator::Now().GetSeconds()
                  << " node=" << GetNode()->GetId()
                  << " sessionId=" << pathHeader.GetSessionId()
                  << " pathId=" << pathHeader.GetMrPathId()
                  << " receiverAddr=" << receiverAddress
                  << std::endl;
    }

    // Check if this is an MR-enabled PATH that should follow a specific pathId route
    Ipv4Address nextHop = Ipv4Address::GetAny();
    uint32_t interfaceIndex = RSVP_INVALID_INTERFACE;
    bool usedMrRouting = false;

    if (pathHeader.GetMrEnabled() && m_mrSetupMode == SIGNAL_PER_PATH)
    {
        Ptr<OspfRsvpRouteProvider> ospfProvider = DynamicCast<OspfRsvpRouteProvider>(m_routeProvider);
        if (ospfProvider)
        {
            // Try to use MR-aware routing for this specific pathId
            uint32_t srcNodeId = 0;
            uint32_t dstNodeId = 0;
            uint32_t currentNodeId = 0;

            Ptr<Node> node = GetNode();
            if (node && ResolveNodeIdByAddress(pathHeader.GetSender(), srcNodeId) &&
                ResolveNodeIdByAddress(receiverAddress, dstNodeId))
            {
                currentNodeId = node->GetId();
                const uint32_t pathId = pathHeader.GetMrPathId();

                if (ospfProvider->LookupMrNextHop(srcNodeId, dstNodeId, pathId, currentNodeId, nextHop))
                {
                    usedMrRouting = true;

                    // Resolve nextHop to interfaceIndex using route provider
                    const auto routeDecision = ResolveDownstreamRoute(nextHop, "MrPathForward");
                    if (routeDecision.found && routeDecision.interfaceIndex != RSVP_INVALID_INTERFACE)
                    {
                        interfaceIndex = routeDecision.interfaceIndex;
                    }
                    else
                    {
                        NS_LOG_WARN(NowString() << " MR PATH forward: cannot resolve interfaceIndex for nextHop="
                                                << nextHop << " - outgoingInterface will be invalid");
                    }

                    // VERIFICATION LOG: MR PATH forwarding along specified pathId
                    uint32_t nextHopNodeId = 0;
                    if (ResolveNodeIdByAddress(nextHop, nextHopNodeId))
                    {
                        if (RsvpVerifyLog::IsMrDataEnabled())
                        {
                            std::cout << "[VERIFY-MR-PATH-FORWARD] time=" << Simulator::Now().GetSeconds()
                                      << " node=" << currentNodeId
                                      << " childSessionId=" << pathHeader.GetSessionId()
                                      << " baseSessionId=" << (pathHeader.GetSessionId() / 100)
                                      << " pathId=" << pathId
                                      << " nextHopNode=" << nextHopNodeId
                                      << " nextHopAddr=" << nextHop
                                      << " interfaceIndex=" << interfaceIndex << std::endl;
                        }
                    }

                    NS_LOG_INFO(NowString() << " Forward MR PATH using MR-aware routing: session="
                                            << pathHeader.GetSessionId() << " pathId=" << pathId
                                            << " currentNode=" << currentNodeId
                                            << " nextHop=" << nextHop
                                            << " interfaceIndex=" << interfaceIndex);
                }
                else
                {
                    // VERIFICATION ERROR: MR-aware routing failed
                    std::cerr << "[VERIFY-ERROR-MR-NEXTHOP-LOOKUP-FAILED] time=" << Simulator::Now().GetSeconds()
                              << " node=" << currentNodeId
                              << " childSessionId=" << pathHeader.GetSessionId()
                              << " pathId=" << pathId
                              << " src=" << srcNodeId
                              << " dst=" << dstNodeId << std::endl;

                    NS_LOG_WARN(NowString() << " MR-aware routing lookup failed for pathId=" << pathId
                                            << " src=" << srcNodeId << " dst=" << dstNodeId
                                            << " currentNode=" << currentNodeId
                                            << " - falling back to normal routing");
                }
            }
        }
    }

    // Fall back to normal routing if MR routing not used
    if (!usedMrRouting)
    {
        const auto routeDecision = ResolveDownstreamRoute(receiverAddress, "PathForward");
        if (!routeDecision.found || routeDecision.nextHop == Ipv4Address::GetAny())
        {
            NS_LOG_WARN(NowString() << " Router cannot forward PATH: session="
                                    << pathHeader.GetSessionId() << " receiver=" << receiverAddress
                                    << " downstream=" << m_downstreamAddress);
            return;
        }
        nextHop = routeDecision.nextHop;
        interfaceIndex = routeDecision.interfaceIndex;
    }

    auto pathStateIt = FindPathState(pathHeader.GetSessionId(), pathHeader.GetSender());
    if (pathStateIt != m_pathStates.end())
    {
        pathStateIt->nextHop = nextHop;
        pathStateIt->downstreamNextHop = nextHop;
        pathStateIt->outgoingInterface = interfaceIndex;

        // VERIFICATION LOG: PathState outgoingInterface assignment
        if (RsvpVerifyLog::IsMrDataEnabled())
        {
            std::cout << "[VERIFY-PATH-STATE-INTERFACE] time=" << Simulator::Now().GetSeconds()
                      << " node=" << GetNode()->GetId()
                      << " childSessionId=" << pathHeader.GetSessionId()
                      << " baseSessionId=" << (pathHeader.GetSessionId() / 100)
                      << " pathId=" << (pathStateIt->mrEnabled ? pathStateIt->mrPathId : 0)
                      << " nextHop=" << nextHop
                      << " outgoingInterface=" << interfaceIndex
                      << " hasInterfaceCapacity=" << (HasConfiguredInterfaceCapacity(interfaceIndex) ? "true" : "false")
                      << " interfaceCapacity=" << (HasConfiguredInterfaceCapacity(interfaceIndex) ? GetInterfaceCapacity(interfaceIndex) : 0)
                      << std::endl;
        }

        if (pathStateIt->mrEnabled && m_qosForwarder && m_mrSetupMode == INSTALL_ONLY)
        {
            // Only register MR path in INSTALL_ONLY mode (legacy behavior)
            m_qosForwarder->RegisterMrPath(pathStateIt->mrGroupId,
                                           pathStateIt->mrPathId,
                                           pathStateIt->downstreamNextHop);
        }
    }
    else
    {
        NS_LOG_WARN(NowString() << " Forward PATH missing PathState before recording nextHop: session="
                                << pathHeader.GetSessionId()
                                << " sender=" << pathHeader.GetSender());
    }

    SendWithHeader(pathHeader, nextHop);
    NS_LOG_INFO(NowString() << " Forward PATH session=" << pathHeader.GetSessionId()
                            << " receiver=" << receiverAddress
                            << " nextHop=" << nextHop
                            << " outgoingInterface="
                            << (interfaceIndex == RSVP_INVALID_INTERFACE
                                    ? std::string("invalid")
                                    : std::to_string(interfaceIndex))
                            << " usedMrRouting=" << (usedMrRouting ? "true" : "false")
                            << " fallbackDownstream=" << m_downstreamAddress);
}

void
RsvpApp::ForwardResv(const RsvpHeader& resvHeader)
{
    NS_LOG_FUNCTION(this);

    const Ipv4Address nextHop = ResolveUpstreamPreviousHop(resvHeader, "ForwardResv");
    if (nextHop == Ipv4Address::GetAny())
    {
        NS_LOG_WARN(NowString() << " Router missing upstream/PathState previousHop; RESV not forwarded"
                                << " session=" << resvHeader.GetSessionId());
        return;
    }

    SendWithHeader(resvHeader, nextHop);
    NS_LOG_INFO(NowString() << " Forward RESV session=" << resvHeader.GetSessionId()
                            << " nextHop=" << nextHop);
}

void
RsvpApp::ForwardPathTear(const RsvpHeader& pathTearHeader, Ipv4Address nextHop)
{
    NS_LOG_FUNCTION(this);

    if (nextHop == Ipv4Address::GetAny())
    {
        NS_LOG_INFO(NowString() << " Router missing downstream nextHop; PathTear not forwarded");
        return;
    }

    SendWithHeader(pathTearHeader, nextHop);
}

void
RsvpApp::ForwardResvTear(const RsvpHeader& resvTearHeader)
{
    NS_LOG_FUNCTION(this);

    if (m_upstreamAddress == Ipv4Address::GetAny())
    {
        NS_LOG_INFO(NowString() << " Router missing upstream address; ResvTear not forwarded");
        return;
    }

    SendWithHeader(resvTearHeader, m_upstreamAddress);
}

void
RsvpApp::RefreshPathState(const RsvpHeader& header, Ipv4Address previousHop)
{
    const Time now = Simulator::Now();
    auto it = FindPathState(header.GetSessionId(), header.GetSender());
    const bool mrEnabled = header.GetMrEnabled();
    const uint32_t baseSessionId = mrEnabled ? (header.GetSessionId() / 100u) : header.GetSessionId();
    const uint32_t mrGroupId = mrEnabled ? header.GetMrGroupId() : 0;
    const uint32_t mrPathId = mrEnabled ? header.GetMrPathId() : 0;
    const uint32_t mrPathCount = mrEnabled ? header.GetMrPathCount() : 0;

    if (it != m_pathStates.end())
    {
        it->mrEnabled = mrEnabled;
        it->baseSessionId = baseSessionId;
        it->mrGroupId = mrGroupId;
        it->mrPathId = mrPathId;
        it->mrPathCount = mrPathCount;
        it->lastRefresh = now;
        it->previousHop = previousHop;
        NS_LOG_INFO(NowString() << " Refreshed PathState: session=" << it->sessionId
                                << " previousHop=" << it->previousHop
                                << " nextHop=" << it->nextHop
                                << " outgoingInterface="
                                << (it->outgoingInterface == RSVP_INVALID_INTERFACE
                                        ? std::string("invalid")
                                        : std::to_string(it->outgoingInterface)));
        return;
    }

    PathState state;
    state.sessionId = header.GetSessionId();
    state.mrEnabled = mrEnabled;
    state.baseSessionId = baseSessionId;
    state.mrGroupId = mrGroupId;
    state.mrPathId = mrPathId;
    state.mrPathCount = mrPathCount;
    state.sender = header.GetSender();
    state.previousHop = previousHop;
    state.nextHop = Ipv4Address::GetAny();
    state.downstreamNextHop = Ipv4Address::GetAny();
    state.outgoingInterface = RSVP_INVALID_INTERFACE;
    state.lastRefresh = now;
    m_pathStates.push_back(state);
    NS_LOG_INFO(NowString() << " Created PathState: session=" << state.sessionId
                            << " previousHop=" << state.previousHop
                            << " nextHop=" << state.nextHop
                            << " outgoingInterface=invalid");
}

void
RsvpApp::RefreshResvState(const RsvpHeader& header,
                          uint32_t reservedBandwidth,
                          uint32_t outgoingInterface,
                          bool usesInterfaceAdmission)
{
    const Time now = Simulator::Now();
    auto it = FindResvState(header.GetSessionId(), header.GetReceiver());
    const bool mrEnabled = header.GetMrEnabled();
    const uint32_t baseSessionId = mrEnabled ? (header.GetSessionId() / 100u) : header.GetSessionId();
    const uint32_t mrGroupId = mrEnabled ? header.GetMrGroupId() : 0;
    const uint32_t mrPathId = mrEnabled ? header.GetMrPathId() : 0;
    const uint32_t mrPathCount = mrEnabled ? header.GetMrPathCount() : 0;

    Ipv4Address downstreamNextHop = Ipv4Address::GetAny();
    auto pathStateIt = FindPathState(header.GetSessionId(), header.GetSender());
    if (pathStateIt != m_pathStates.end())
    {
        downstreamNextHop = pathStateIt->downstreamNextHop;
    }
    else if (mrEnabled)
    {
        auto senderHopIt = m_mrSenderPathNextHop.find(MakeMrKey(mrGroupId, mrPathId));
        if (senderHopIt != m_mrSenderPathNextHop.end())
        {
            downstreamNextHop = senderHopIt->second;
        }
    }

    if (it != m_resvStates.end())
    {
        it->mrEnabled = mrEnabled;
        it->baseSessionId = baseSessionId;
        it->mrGroupId = mrGroupId;
        it->mrPathId = mrPathId;
        it->mrPathCount = mrPathCount;
        it->downstreamNextHop = downstreamNextHop;
        it->reservedBandwidth = reservedBandwidth;
        it->outgoingInterface = outgoingInterface;
        it->usesInterfaceAdmission = usesInterfaceAdmission;
        it->lastRefresh = now;
        NS_LOG_INFO(NowString() << " Refreshed ResvState: session=" << it->sessionId);
        return;
    }

    ResvState state;
    state.sessionId = header.GetSessionId();
    state.mrEnabled = mrEnabled;
    state.baseSessionId = baseSessionId;
    state.mrGroupId = mrGroupId;
    state.mrPathId = mrPathId;
    state.mrPathCount = mrPathCount;
    state.receiver = header.GetReceiver();
    state.downstreamNextHop = downstreamNextHop;
    state.reservedBandwidth = reservedBandwidth;
    state.outgoingInterface = outgoingInterface;
    state.usesInterfaceAdmission = usesInterfaceAdmission;
    state.lastRefresh = now;
    m_resvStates.push_back(state);
    NS_LOG_INFO(NowString() << " Created ResvState: session=" << state.sessionId);
}

std::vector<RsvpApp::PathState>::iterator
RsvpApp::FindPathState(uint32_t sessionId, Ipv4Address sender)
{
    return std::find_if(m_pathStates.begin(),
                        m_pathStates.end(),
                        [sessionId, sender](const PathState& state) {
                            return state.sessionId == sessionId && state.sender == sender;
                        });
}

std::vector<RsvpApp::ResvState>::iterator
RsvpApp::FindResvState(uint32_t sessionId, Ipv4Address receiver)
{
    return std::find_if(m_resvStates.begin(),
                        m_resvStates.end(),
                        [sessionId, receiver](const ResvState& state) {
                            return state.sessionId == sessionId && state.receiver == receiver;
                        });
}

std::vector<RsvpApp::PathState>::const_iterator
RsvpApp::FindMrPathState(uint32_t groupId, uint32_t pathId) const
{
    return std::find_if(m_pathStates.begin(),
                        m_pathStates.end(),
                        [groupId, pathId](const PathState& state) {
                            return state.mrEnabled && state.mrGroupId == groupId &&
                                   state.mrPathId == pathId;
                        });
}

uint32_t
RsvpApp::GetReservedBandwidthForSession(uint32_t sessionId, Ipv4Address receiver) const
{
    for (const auto& state : m_resvStates)
    {
        if (state.sessionId == sessionId && state.receiver == receiver &&
            !state.usesInterfaceAdmission)
        {
            return state.reservedBandwidth;
        }
    }
    return 0;
}

uint32_t
RsvpApp::GetInterfaceSessionReservedBandwidth(uint32_t interfaceIndex, uint32_t sessionId) const
{
    auto interfaceIt = m_interfaceSessionReservationsKbps.find(interfaceIndex);
    if (interfaceIt == m_interfaceSessionReservationsKbps.end())
    {
        return 0;
    }

    auto sessionIt = interfaceIt->second.find(sessionId);
    if (sessionIt == interfaceIt->second.end())
    {
        return 0;
    }

    return sessionIt->second;
}

bool
RsvpApp::HasAnyInterfaceReservation(uint32_t sessionId) const
{
    for (const auto& interfaceReservations : m_interfaceSessionReservationsKbps)
    {
        if (interfaceReservations.second.find(sessionId) != interfaceReservations.second.end())
        {
            return true;
        }
    }
    return false;
}

bool
RsvpApp::HasConfiguredInterfaceCapacity(uint32_t interfaceIndex) const
{
    return m_interfaceCapacitiesKbps.find(interfaceIndex) != m_interfaceCapacitiesKbps.end();
}

bool
RsvpApp::CanAdmitReservation(const RsvpHeader& header,
                             uint32_t requestedBandwidth,
                             uint32_t& candidateReserved,
                             bool& usesInterfaceAdmission,
                             uint32_t& admissionInterface) const
{
    // admission 策略：
    // 1) 若 PathState 提供了有效 outgoingInterface 且该接口配置了容量，
    //    则按出接口粒度判定（更接近多跳瓶颈语义）；
    // 2) 否则回退到总量容量判定（兼容简化单跳场景）。
    // 注意：拒绝时不登记任何新预留，避免 over-reservation。
    usesInterfaceAdmission = false;
    admissionInterface = RSVP_INVALID_INTERFACE;

    const auto pathStateIt = std::find_if(m_pathStates.begin(),
                                          m_pathStates.end(),
                                          [&header](const PathState& state) {
                                              return state.sessionId == header.GetSessionId() &&
                                                     state.sender == header.GetSender();
                                          });

    if (pathStateIt != m_pathStates.end() &&
        pathStateIt->outgoingInterface != RSVP_INVALID_INTERFACE &&
        HasConfiguredInterfaceCapacity(pathStateIt->outgoingInterface))
    {
        usesInterfaceAdmission = true;
        admissionInterface = pathStateIt->outgoingInterface;

        const uint32_t existingOnInterface =
            GetInterfaceSessionReservedBandwidth(admissionInterface, header.GetSessionId());
        uint32_t candidateInterfaceReserved = GetInterfaceReservedBandwidth(admissionInterface);
        if (candidateInterfaceReserved >= existingOnInterface)
        {
            candidateInterfaceReserved -= existingOnInterface;
        }
        else
        {
            candidateInterfaceReserved = 0;
        }
        candidateInterfaceReserved += requestedBandwidth;
        candidateReserved = candidateInterfaceReserved;

        const uint32_t interfaceCapacity = GetInterfaceCapacity(admissionInterface);
        const uint32_t available = (interfaceCapacity >= (candidateReserved - requestedBandwidth))
                                       ? (interfaceCapacity - (candidateReserved - requestedBandwidth))
                                       : 0;
        const bool admitted = candidateReserved <= interfaceCapacity;

        // VERIFICATION LOG: Interface-level admission check
        if (RsvpVerifyLog::IsRsvpControlEnabled())
        {
            std::cout << "[VERIFY-ADMISSION-CHECK] time=" << Simulator::Now().GetSeconds()
                      << " node=" << GetNode()->GetId()
                      << " childSessionId=" << header.GetSessionId()
                      << " baseSessionId=" << (header.GetSessionId() / 100)
                      << " pathId=" << (pathStateIt->mrEnabled ? pathStateIt->mrPathId : 0)
                      << " outgoingInterface=" << admissionInterface
                      << " mode=INTERFACE"
                      << " requested=" << requestedBandwidth
                      << " capacity=" << interfaceCapacity
                      << " reserved=" << (candidateReserved - requestedBandwidth)
                      << " available=" << available
                      << " result=" << (admitted ? "SUCCESS" : "FAILED")
                      << std::endl;
        }

        if (!admitted)
        {
            if (RsvpVerifyLog::IsRsvpControlEnabled())
            {
                std::cout << "[VERIFY-ADMISSION-FAILED] time=" << Simulator::Now().GetSeconds()
                          << " node=" << GetNode()->GetId()
                          << " childSessionId=" << header.GetSessionId()
                          << " pathId=" << (pathStateIt->mrEnabled ? pathStateIt->mrPathId : 0)
                          << " outgoingInterface=" << admissionInterface
                          << " requested=" << requestedBandwidth
                          << " capacity=" << interfaceCapacity
                          << " reason=INSUFFICIENT_BANDWIDTH"
                          << std::endl;
            }
        }

        return admitted;
    }

    NS_LOG_INFO(NowString() << " No interface capacity for session=" << header.GetSessionId()
                            << ", fallback to total capacity admission");

    // VERIFICATION LOG: Fallback to total capacity
    if (RsvpVerifyLog::IsRsvpControlEnabled())
    {
        std::cout << "[VERIFY-ADMISSION-CHECK] time=" << Simulator::Now().GetSeconds()
                  << " node=" << GetNode()->GetId()
                  << " childSessionId=" << header.GetSessionId()
                  << " baseSessionId=" << (header.GetSessionId() / 100)
                  << " pathId=" << (header.GetMrEnabled() ? header.GetMrPathId() : 0)
                  << " outgoingInterface=INVALID"
                  << " mode=TOTAL"
                  << " requested=" << requestedBandwidth
                  << std::endl;
    }

    const uint32_t existingBandwidth =
        GetReservedBandwidthForSession(header.GetSessionId(), header.GetReceiver());
    candidateReserved = m_reservedCapacity;
    if (existingBandwidth > 0)
    {
        if (candidateReserved >= existingBandwidth)
        {
            candidateReserved -= existingBandwidth;
        }
        else
        {
            candidateReserved = 0;
        }
    }

    candidateReserved += requestedBandwidth;
    return candidateReserved <= m_totalCapacity;
}

void
RsvpApp::SendWithHeader(const RsvpHeader& header, Ipv4Address nextHop)
{
    NS_LOG_FUNCTION(this << nextHop);

    if (!m_socket)
    {
        return;
    }

    Ptr<Packet> packet = Create<Packet>();
    packet->AddHeader(header);

    // Get socket's bound address for debugging
    Address localAddr;
    m_socket->GetSockName(localAddr);
    Ipv4Address localIpv4 = Ipv4Address::GetAny();
    uint16_t localPort = 0;
    if (InetSocketAddress::IsMatchingType(localAddr))
    {
        InetSocketAddress inetAddr = InetSocketAddress::ConvertFrom(localAddr);
        localIpv4 = inetAddr.GetIpv4();
        localPort = inetAddr.GetPort();
    }

    int result = m_socket->SendTo(packet, 0, InetSocketAddress(nextHop, m_port));

    // VERIFICATION LOG: Track actual UDP send
    std::string msgTypeStr;
    switch (header.GetMessageType())
    {
    case RsvpHeader::PATH: msgTypeStr = "PATH"; break;
    case RsvpHeader::RESV: msgTypeStr = "RESV"; break;
    case RsvpHeader::PATH_ERR: msgTypeStr = "PATH_ERR"; break;
    case RsvpHeader::RESV_ERR: msgTypeStr = "RESV_ERR"; break;
    case RsvpHeader::PATH_TEAR: msgTypeStr = "PATH_TEAR"; break;
    case RsvpHeader::RESV_TEAR: msgTypeStr = "RESV_TEAR"; break;
    default: msgTypeStr = "UNKNOWN"; break;
    }
    if (RsvpVerifyLog::IsHighFreqEnabled())
    {
        std::cout << "[VERIFY-UDP-SEND] time=" << Simulator::Now().GetSeconds()
                  << " node=" << GetNode()->GetId()
                  << " msgType=" << msgTypeStr
                  << " sessionId=" << header.GetSessionId()
                  << " localAddr=" << localIpv4
                  << " localPort=" << localPort
                  << " nextHop=" << nextHop
                  << " destPort=" << m_port
                  << " packetSize=" << packet->GetSize()
                  << " sendResult=" << result
                  << std::endl;
    }
}

Ipv4Address
RsvpApp::GetNodePrimaryAddress() const
{
    Ptr<Ipv4> ipv4 = GetNode()->GetObject<Ipv4>();
    if (!ipv4)
    {
        return Ipv4Address::GetAny();
    }

    for (uint32_t interface = 1; interface < ipv4->GetNInterfaces(); ++interface)
    {
        if (ipv4->GetNAddresses(interface) == 0)
        {
            continue;
        }

        Ipv4Address address = ipv4->GetAddress(interface, 0).GetAddress();
        if (address != Ipv4Address::GetLoopback())
        {
            return address;
        }
    }

    return Ipv4Address::GetAny();
}

} // namespace ns3
