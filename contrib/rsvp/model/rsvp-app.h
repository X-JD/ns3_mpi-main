/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
#ifndef RSVP_APP_H
#define RSVP_APP_H

#include "ns3/application.h"
#include "ns3/event-id.h"
#include "ns3/ipv4-address.h"
#include "ns3/nstime.h"
#include "ns3/ptr.h"

#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace ns3
{

class Socket;
class RsvpHeader;
class RsvpQosForwarder;
class RsvpQosState;
class RsvpRouteProvider;
class OspfRsvpRouteProvider;

/**
 * \ingroup applications
 * \brief 简化 RSVP 控制面应用。
 *
 * 该类实现了仿真所需的 RSVP 核心控制机制子集：
 * - sender 发 PATH，receiver 回 RESV；
 * - 中间节点维护 PathState / ResvState；
 * - 支持 PathTear 主动释放与 soft-state timeout 被动清理；
 * - 支持总量或出接口粒度的 admission control。
 *
 * \warning 当前实现是简化 RSVP 原型，不是完整 RFC 2205 协议栈。
 * 已接入 malformed Path/Resv 的最小 PathErr/ResvErr feedback，
 * 并支持最小 PathErr receive 记录（仅记录 ERROR_SPEC，不改变 RSVP 状态）；
 * 但未完整覆盖 FILTER_SPEC/SENDER_TEMPLATE/FLOWSPEC/ADSPEC/style
 * 及 PathErr/ResvErr 完整传播语义。
 * 当前主要面向 unicast 场景。
 */
class RsvpApp : public Application
{
  public:
    static constexpr uint32_t RSVP_INVALID_INTERFACE = std::numeric_limits<uint32_t>::max();

    enum Role
    {
        SENDER,
        ROUTER,
        RECEIVER
    };

    /**
     * \brief MR-RSVP setup mode.
     *
     * INSTALL_ONLY: Legacy mode - directly install forwarding state after path computation.
     * SIGNAL_PER_PATH: New mode - trigger independent PATH/RESV signaling for each MR subpath.
     */
    enum MrSetupMode
    {
        INSTALL_ONLY = 0,
        SIGNAL_PER_PATH = 1
    };

    /**
     * \brief PATH 方向状态。
     *
     * previousHop 表示该 PATH 来自哪个上游节点；
     * nextHop/outgoingInterface 表示后续向 receiver 方向继续转发时使用的下游信息。
     * RESV 返回时将利用 previousHop 反向逐跳返回 sender。
     */
    struct PathState
    {
        uint32_t sessionId;
        bool mrEnabled = false;
        uint32_t baseSessionId = 0;
        uint32_t mrGroupId = 0;
        uint32_t mrPathId = 0;
        uint32_t mrPathCount = 0;
        Ipv4Address sender;
        Ipv4Address previousHop;
        Ipv4Address nextHop;
        Ipv4Address downstreamNextHop;
        uint32_t outgoingInterface = RSVP_INVALID_INTERFACE;
        Time lastRefresh;
    };

    /**
     * \brief RESV 方向状态与预留结果。
     *
     * reservedBandwidth 为当前会话的已接受预留；
     * outgoingInterface/usesInterfaceAdmission 表示该预留是否按出接口容量约束建立。
     */
    struct ResvState
    {
        uint32_t sessionId;
        bool mrEnabled = false;
        uint32_t baseSessionId = 0;
        uint32_t mrGroupId = 0;
        uint32_t mrPathId = 0;
        uint32_t mrPathCount = 0;
        Ipv4Address receiver;
        Ipv4Address downstreamNextHop;
        uint32_t reservedBandwidth;
        uint32_t outgoingInterface = RSVP_INVALID_INTERFACE;
        bool usesInterfaceAdmission = false;
        Time lastRefresh;
    };

    /**
     * \brief sender 侧会话配置（多会话场景）。
     *
     * active/pathRefreshEvent 用于支持 sequential/concurrent 多会话时的状态隔离：
     * 每个 session 独立刷新 PATH，不共用一个刷新事件。
     */
    struct SenderSessionConfig
    {
        uint32_t sessionId = 0;
        Ipv4Address senderAddress = Ipv4Address::GetAny();
        Ipv4Address receiverAddress = Ipv4Address::GetAny();
        uint32_t requestedBandwidthKbps = 0;
        bool active = false;
        EventId pathRefreshEvent;
    };

    /**
     * \brief receiver 侧会话配置（多会话场景）。
     */
    struct ReceiverReservationConfig
    {
        uint32_t sessionId = 0;
        Ipv4Address senderAddress = Ipv4Address::GetAny();
        Ipv4Address receiverAddress = Ipv4Address::GetAny();
        uint32_t requestedBandwidthKbps = 0;
    };

    static TypeId GetTypeId(void);

    RsvpApp();
    ~RsvpApp() override;

    void SetRole(Role role);
    void SetSessionId(uint32_t sessionId);
    void SetUpstreamAddress(Ipv4Address address);
    void SetDownstreamAddress(Ipv4Address address);
    void SetReceiverAddress(Ipv4Address address);
    void SetPathIntervalMs(uint32_t intervalMs);
    uint32_t GetPathIntervalMs() const;
    bool GetPathRefreshEnabled() const;
    void SetPathRefreshEnabled(bool enabled);
    void SetRequestedBandwidth(uint32_t requestedBandwidth);
    void SetTotalCapacity(uint32_t totalCapacity);
    /**
     * \brief 配置出接口容量（Kbps）。
     *
     * 当前 admission control 优先尝试“按 PathState.outgoingInterface 做接口粒度判定”；
     * 若接口容量未配置，则回退到总量容量判定。
     */
    void SetInterfaceCapacity(uint32_t interfaceIndex, uint32_t capacityKbps);
    /**
     * \brief 查询指定接口容量（Kbps）。
     */
    uint32_t GetInterfaceCapacity(uint32_t interfaceIndex) const;
    /**
     * \brief 查询指定接口当前累计已预留带宽（Kbps）。
     */
    uint32_t GetInterfaceReservedBandwidth(uint32_t interfaceIndex) const;
    /**
     * \brief 查询指定接口剩余可用带宽（Kbps）。
     */
    uint32_t GetInterfaceAvailableBandwidth(uint32_t interfaceIndex) const;
    /**
     * \brief 判断某会话是否在指定接口上有预留记录。
     */
    bool HasInterfaceReservation(uint32_t interfaceIndex, uint32_t sessionId) const;
    /**
     * \brief 绑定应用层 QoS forwarder。
     *
     * 用于把 RESV 成功后的 protected session 信息同步到数据面原型。
     * \note 该 forwarder 为应用层组件，不是 QueueDisc/NetDevice 层调度器。
     */
    void SetQosForwarder(Ptr<RsvpQosForwarder> forwarder);

    void SetQosState(Ptr<RsvpQosState> qosState);
    Ptr<RsvpQosState> GetQosState() const;
    /**
     * \brief 绑定路由查询提供器。
     *
     * RSVP 不计算路径，仅消费该接口返回的下一跳结果。
     */
    void SetRouteProvider(Ptr<RsvpRouteProvider> provider);
    Ptr<RsvpRouteProvider> GetRouteProvider() const;
    /**
     * \brief 为 sender 注册一个会话配置。
     */
    void AddSenderSession(uint32_t sessionId,
                          Ipv4Address senderAddress,
                          Ipv4Address receiverAddress,
                          uint32_t requestedBandwidthKbps);
    /**
     * \brief 为 receiver 注册一个会话配置。
     */
    void AddReceiverReservation(uint32_t sessionId,
                                Ipv4Address senderAddress,
                                Ipv4Address receiverAddress,
                                uint32_t requestedBandwidthKbps);
    void StartPathRefresh(uint32_t sessionId);
    void StopPathRefresh(uint32_t sessionId);
    /**
     * \brief 发送 PATH（指定 session）。
     *
     * sender 通过路由查询得到下游 nextHop 后发出 PATH；
     * receiver 收到 PATH 后才会触发 RESV（receiver-oriented reservation）。
     */
    void SendPath(uint32_t sessionId);
    /**
     * \brief 发送 MR-RSVP PATH set（用于 SIGNAL_PER_PATH 模式）。
     *
     * 在 SIGNAL_PER_PATH 模式下，显式触发 MR 路径计算和 PATH 消息发送。
     */
    void SendMrPathSet(uint32_t baseSessionId);
    /**
     * \brief 发送 PathTear（指定 session），触发主动释放。
     */
    void SendPathTear(uint32_t sessionId);
    bool HasSenderSession(uint32_t sessionId) const;
    bool HasReceiverReservation(uint32_t sessionId) const;
    /**
     * \brief receiver 主动发起 ResvTear。
     */
    void TriggerResvTear(uint32_t sessionId);
    void SendPathTear();
    void SendResvTear();
    bool HasPathState(uint32_t sessionId) const;
    bool HasResvState(uint32_t sessionId) const;
    bool HasEstablishedReservation(uint32_t sessionId) const;
    bool HasReceivedResvErr(uint32_t sessionId) const;
    /**
     * \brief PathErr 最小接收观测接口（record-only）。
     *
     * 这些 getter 仅用于测试/诊断 PathErr receive 行为：
     * 记录 ERROR_SPEC 与会话标识，不触发状态机动作，不修改 PathState/ResvState。
     */
    uint32_t GetPathErrCount() const;
    uint8_t GetLastPathErrCode() const;
    uint16_t GetLastPathErrValue() const;
    Ipv4Address GetLastPathErrNode() const;
    uint32_t GetLastPathErrSessionId() const;
    bool HasTriggeredAutoTeardown(uint32_t sessionId) const;
    uint32_t GetParseErrorPathErrSentCount() const;
    uint32_t GetParseErrorResvErrSentCount() const;
    uint32_t GetReservedCapacity() const;
    bool GetEnableMrRsvp() const;
    void SetEnableMrRsvp(bool enabled);
    uint32_t GetMrGroupId() const;
    void SetMrGroupId(uint32_t groupId);
    uint32_t GetMrTargetPathCount() const;
    void SetMrTargetPathCount(uint32_t pathCount);
    uint32_t GetMrMinActivePaths() const;
    void SetMrMinActivePaths(uint32_t minActivePaths);
    bool GetMrStrictPathCount() const;
    void SetMrStrictPathCount(bool strictPathCount);
    bool GetPadMissingMrPathsWithPrimary() const;
    void SetPadMissingMrPathsWithPrimary(bool enabled);
    MrSetupMode GetMrSetupMode() const;
    void SetMrSetupMode(MrSetupMode mode);
    uint32_t GetMrEstablishedPathCount(uint32_t baseSessionId, uint32_t groupId = 0) const;
    std::vector<uint32_t> GetMrEstablishedPathIds(uint32_t baseSessionId,
                                                  uint32_t groupId = 0) const;
    bool LookupMrDownstreamNextHop(uint32_t groupId, uint32_t pathId, Ipv4Address& nextHop) const;
    /**
     * \brief Manually register a data-plane installed MR path on the sender.
     *
     * This is used by scenarios that install MR forwarding/QoS state outside
     * the RSVP PATH/RESV signalling path. RsvpTaggedUdpClient queries this
     * cache to decide how many replicas to send and which first-hop nextHop
     * should be bound to each path-specific socket.
     */
    void RegisterInstalledMrPath(uint32_t baseSessionId,
                                 uint32_t groupId,
                                 uint32_t pathId,
                                 Ipv4Address downstreamNextHop);
    bool ReinstallMrPathsForSession(uint32_t baseSessionId, uint32_t groupId = 0);
    void RemoveSession(uint32_t baseSessionId, uint32_t mrGroupId = 0);
    void ClearInstalledMrPathsForSession(uint32_t baseSessionId, uint32_t mrGroupId = 0);

  protected:
    void DoDispose() override;

  private:
    void StartApplication() override;
    void StopApplication() override;

    void HandleRead(Ptr<Socket> socket);
    void HandleParseErrorFeedback(const RsvpHeader& header, Ipv4Address sourceAddress);
    bool ShouldSendParseErrorFeedback(const RsvpHeader& header, Ipv4Address sourceAddress) const;
    void SendPathErrForParseError(const RsvpHeader& invalidHeader, Ipv4Address sourceAddress);
    void SendResvErrForParseError(const RsvpHeader& invalidHeader, Ipv4Address sourceAddress);
    void HandleIncomingHeader(const RsvpHeader& header, Ipv4Address previousHop);
    void HandlePathMessage(const RsvpHeader& header, Ipv4Address previousHop);
    void HandleResvMessage(const RsvpHeader& header);
    void HandlePathErrMessage(const RsvpHeader& header);
    void HandleResvErrMessage(const RsvpHeader& header);
    void HandlePathTearMessage(const RsvpHeader& header);
    void HandleResvTearMessage(const RsvpHeader& header);

    void SendPath();
    void RunPathRefresh(uint32_t sessionId);
    void ScheduleNextPath();
    void ScheduleNextPath(uint32_t sessionId);

    void SendResv(const RsvpHeader& pathHeader);
    void SendResvErr(const RsvpHeader& resvHeader);
    void ForwardPath(const RsvpHeader& pathHeader);
    void ForwardResv(const RsvpHeader& resvHeader);
    void ForwardPathTear(const RsvpHeader& pathTearHeader, Ipv4Address nextHop);
    void ForwardResvTear(const RsvpHeader& resvTearHeader);

    void ScheduleSoftStateCheck();
    void CheckSoftStateTimeout();
    void ExpirePathStates(Time now);
    void ExpireResvStates(Time now);
    void ReleaseReservation(const ResvState& state);
    void ReleaseSessionState(uint32_t sessionId, bool dueToPathTear);
    bool RemovePathState(uint32_t sessionId);
    bool RemoveResvState(uint32_t sessionId, bool dueToPathTear);

    void RefreshPathState(const RsvpHeader& header, Ipv4Address previousHop);
    void RefreshResvState(const RsvpHeader& header,
                          uint32_t reservedBandwidth,
                          uint32_t outgoingInterface = RSVP_INVALID_INTERFACE,
                          bool usesInterfaceAdmission = false);

    std::vector<PathState>::iterator FindPathState(uint32_t sessionId, Ipv4Address sender);
    std::vector<ResvState>::iterator FindResvState(uint32_t sessionId, Ipv4Address receiver);
    std::vector<PathState>::const_iterator FindMrPathState(uint32_t groupId, uint32_t pathId) const;
    static uint32_t MakeMrSubSessionId(uint32_t baseSessionId, uint32_t pathId);
    static uint64_t MakeMrKey(uint32_t groupId, uint32_t pathId);

    uint32_t GetReservedBandwidthForSession(uint32_t sessionId, Ipv4Address receiver) const;
    uint32_t GetInterfaceSessionReservedBandwidth(uint32_t interfaceIndex, uint32_t sessionId) const;
    bool HasAnyInterfaceReservation(uint32_t sessionId) const;
    void ReleaseInterfaceReservation(uint32_t sessionId);
    bool HasConfiguredInterfaceCapacity(uint32_t interfaceIndex) const;
    bool CanAdmitReservation(const RsvpHeader& header,
                             uint32_t requestedBandwidth,
                             uint32_t& candidateReserved,
                             bool& usesInterfaceAdmission,
                             uint32_t& admissionInterface) const;

    struct DownstreamRouteDecision
    {
        Ipv4Address nextHop = Ipv4Address::GetAny();
        bool usedRouteProvider = false;
        bool found = false;
        uint32_t interfaceIndex = RSVP_INVALID_INTERFACE;
        uint32_t metric = 0;
    };

    Ipv4Address ResolveDownstreamNextHop(Ipv4Address destination,
                                         const std::string& context,
                                         bool* usedRouteProvider = nullptr) const;
    DownstreamRouteDecision ResolveDownstreamRoute(Ipv4Address destination,
                                                   const std::string& context) const;
    Ipv4Address ResolvePathTearNextHop(const RsvpHeader& header, const std::string& context) const;
    Ipv4Address ResolveUpstreamPreviousHop(const RsvpHeader& header,
                                           const std::string& context) const;
    bool IsLocalAddress(Ipv4Address address) const;
    bool IsSessionSender(const RsvpHeader& header) const;
    bool IsSessionReceiver(const RsvpHeader& header) const;
    Ipv4Address ResolveSenderAddressForSession(uint32_t sessionId) const;
    Ipv4Address ResolveReceiverAddressForSession(uint32_t sessionId) const;
    uint32_t ResolveRequestedBandwidthForSession(uint32_t sessionId) const;
    SenderSessionConfig* FindSenderSessionConfig(uint32_t sessionId);
    const SenderSessionConfig* FindSenderSessionConfig(uint32_t sessionId) const;
    const ReceiverReservationConfig* FindReceiverReservationConfig(uint32_t sessionId) const;
    void SendWithHeader(const RsvpHeader& header, Ipv4Address nextHop);
    Ipv4Address GetNodePrimaryAddress() const;
    bool ResolveNodeIdByAddress(Ipv4Address address, uint32_t& nodeId) const;
    bool IsOspfMrProviderAvailable() const;
    uint64_t MakeMrInstallKey(uint32_t baseSessionId, uint32_t groupId) const;
    bool BuildAndInstallMrPathsFromRouteProvider(uint32_t baseSessionId,
                                                 uint32_t groupId,
                                                 bool forceReinstall);
    bool TryInstallMrPathsFromRouteProvider(uint32_t baseSessionId);
    void CacheInstalledMrPaths(uint32_t baseSessionId,
                               uint32_t groupId,
                               const std::vector<uint32_t>& pathIds);
    void CleanupMrPathsForSession(uint32_t baseSessionId, uint32_t groupId = 0);
    std::vector<uint32_t> CollectMrGroupIdsForBaseSession(uint32_t baseSessionId,
                                                          uint32_t mrGroupId) const;
    std::string NowString() const;

    bool m_running;
    bool m_enabled;

    Role m_role;

    Ptr<Socket> m_socket;
    EventId m_pathEvent;
    EventId m_softStateCheckEvent;

    uint16_t m_port;
    Time m_pathInterval;
    Time m_softStateCheckInterval;
    Time m_softStateTimeout;
    uint32_t m_sessionId;
    bool m_pathRefreshEnabled;
    bool m_enableMrRsvp;
    uint32_t m_mrGroupId;
    uint32_t m_mrTargetPathCount;
    uint32_t m_mrMinActivePaths;
    bool m_mrStrictPathCount;
    bool m_padMissingMrPathsWithPrimary;
    MrSetupMode m_mrSetupMode;

    uint32_t m_requestedBandwidth;
    uint32_t m_totalCapacity;
    uint32_t m_reservedCapacity;

    Ipv4Address m_upstreamAddress;
    Ipv4Address m_downstreamAddress;
    Ipv4Address m_receiverAddress;

    std::vector<PathState> m_pathStates;
    std::vector<ResvState> m_resvStates;
    std::vector<uint32_t> m_establishedReservations;
    std::vector<uint32_t> m_receivedResvErrSessions;
    uint32_t m_receivedPathErrCount;
    uint8_t m_lastPathErrCode;
    uint16_t m_lastPathErrValue;
    Ipv4Address m_lastPathErrNode;
    uint32_t m_lastPathErrSessionId;
    std::vector<uint32_t> m_autoTeardownSessions;
    std::map<uint32_t, uint32_t> m_interfaceCapacitiesKbps;
    std::map<uint32_t, uint32_t> m_interfaceReservedKbps;
    std::map<uint32_t, std::map<uint32_t, uint32_t>> m_interfaceSessionReservationsKbps;
    std::map<uint32_t, SenderSessionConfig> m_senderSessions;
    std::map<uint32_t, ReceiverReservationConfig> m_receiverReservations;
    bool m_autoTeardownOnReject;
    uint32_t m_parseErrorPathErrSentCount;
    uint32_t m_parseErrorResvErrSentCount;
    Ptr<RsvpQosForwarder> m_qosForwarder;
    Ptr<RsvpQosState> m_qosState;
    Ptr<RsvpRouteProvider> m_routeProvider;
    std::map<uint64_t, Ipv4Address> m_mrSenderPathNextHop;
    std::map<uint64_t, std::vector<uint32_t>> m_mrInstalledPathIdsBySessionGroup;
    std::set<uint64_t> m_mrInstallAttemptedKeys;
};

} // namespace ns3

#endif /* RSVP_APP_H */
