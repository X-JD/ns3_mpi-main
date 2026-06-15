#ifndef SATELLITE_DEVICE_H
#define SATELLITE_DEVICE_H

#define MAX_PORTS 64

#include "flowtable.h"
#include "satellite-interface.h"

#include "ns3/arp-header.h"
#include "ns3/arp-l3-protocol.h"
#include "ns3/bridge-channel.h"
#include "ns3/enum.h"
#include "ns3/ethernet-header.h"
#include "ns3/integer.h"
#include "ns3/ipv4-l3-protocol.h"
#include "ns3/log.h"
#include "ns3/mac48-address.h"
#include "ns3/node-container.h"
#include "ns3/node.h"
#include "ns3/simulator.h"
#include "ns3/string.h"
#include "ns3/tcp-header.h"
#include "ns3/udp-header.h"
#include "ns3/uinteger.h"

#include <map>
#include <memory>
#include <set>
#include <functional>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace ns3
{
class satelliteNetDevice : public NetDevice
{
  public:
    struct ForwardDecisionTrace
    {
        double timeSeconds{0.0};
        uint64_t packetUid{0};
        uint32_t flowId{9999999};
        bool hasFlowTag{false};
        uint32_t sequence{0};
        bool hasSequence{false};
        uint32_t currentNodeId{UINT32_MAX};
        Ipv4Address srcIp;
        Ipv4Address dstIp;
        bool matched{false};
        bool matchedByFlowId{false};
        bool matchedFromOldTable{false};
        bool blockedOldSatelliteDownlink{false};
        uint32_t matchedKey{0};
        std::string action;
        int outputPort{-100};
        int outNodeIndex{-1};
        Ipv4Address nextHopIp;
        std::string reason;
    };
    using ForwardTraceCallback = std::function<void(const ForwardDecisionTrace&)>;

    static TypeId GetTypeId();
    static void SetForwardTraceCallback(ForwardTraceCallback callback);

    satelliteNetDevice();
    ~satelliteNetDevice() override;

    int AddSwitchPort(Ptr<NetDevice> switchPort);

    uint32_t GetNSwitchPorts() const;

    int GetSwitchPortIndex(sat::Port p);

    sat::Port GetSwitchPort(uint32_t n) const;

    void AddFlowEntry(FlowEntry entry);
    // From NetDevice
    void SetIfIndex(const uint32_t index) override;
    uint32_t GetIfIndex() const override;
    Ptr<Channel> GetChannel() const override;
    void SetAddress(Address address) override;
    Address GetAddress() const override;
    bool SetMtu(const uint16_t mtu) override;
    uint16_t GetMtu() const override;
    bool IsLinkUp() const override;
    void AddLinkChangeCallback(Callback<void> callback) override;
    bool IsBroadcast() const override;
    Address GetBroadcast() const override;
    bool IsMulticast() const override;
    Address GetMulticast(Ipv4Address multicastGroup) const override;
    bool IsPointToPoint() const override;
    bool IsBridge() const override;
    bool Send(Ptr<Packet> packet, const Address& dest, uint16_t protocolNumber) override;
    bool SendFrom(Ptr<Packet> packet,
                  const Address& source,
                  const Address& dest,
                  uint16_t protocolNumber) override;
    Ptr<Node> GetNode() const override;
    void SetNode(Ptr<Node> node) override;
    bool NeedsArp() const override;
    void SetReceiveCallback(NetDevice::ReceiveCallback cb) override;
    void SetPromiscReceiveCallback(NetDevice::PromiscReceiveCallback cb) override;
    bool SupportsSendFrom() const override;
    Address GetMulticast(Ipv6Address addr) const override;
    std::vector<std::pair<Ipv4Address, Mac48Address>> m_ip2mac;
    void SetIp2MacMappings(std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac);
    bool RunThroughFlowTable(Ptr<Packet> packet);
    Ptr<Ipv4Route> SearchRoute(Ptr<Packet> packet);
    int32_t LookupPortIndexForNetDevice(Ptr<NetDevice> dev) const;

    NodeContainer All_Nodes;
    void handledata(std::string data);
    void GetFlowtable();
    void SetFlowTable(std::vector<std::string> flowtable);
    std::vector<std::pair<uint32_t, FlowEntry>> ExportFlowTableEntries() const;
    std::vector<std::pair<uint32_t, FlowEntry>> ExportOldFlowTableEntries() const;

    void DoDispose() override;

    void ReceiveFromDevice(Ptr<NetDevice> netdev,
                           Ptr<const Packet> packet,
                           uint16_t protocol,
                           const Address& src,
                           const Address& dst,
                           PacketType packetType);

    bool OutputPacket(Ptr<const Packet> packet,
                      int out_port,
                      Ipv4Address gw,
                      int expectedNextNodeId = -1);
    Mac48Address LookupNextHopMac(Ipv4Address gw) const;
    void RebuildIp2MacCache() const;

    void ChangeFlowTable(Ptr<Packet> packet);
    void CountDroppedFlow(uint32_t flowId);
    void LogBlockedLastHopDrop(Ptr<Packet> packet, uint32_t flowId, Ipv4Address dstIp) const;

    // 令牌桶相关方法
    bool CheckTokenBucket(uint32_t packetSize);
    
    // 统计信息相关方法
    uint64_t GetDroppedPackets() const { return m_droppedPackets; }
    uint64_t GetTotalReceivedPackets() const { return m_totalReceivedPackets; }
    double GetDropRate() const;  // 计算丢包率
    void PrintTokenBucketStats() const;  // 打印令牌桶统计信息
    void SetDropPacketCount(std::vector<uint32_t>* count) { droppacketcount = count; }
    void PrintTokenBucketStats(std::ofstream& file) const;
  protected:
    /// Rx Callback
    NetDevice::ReceiveCallback m_rxCallback;
    /// Promiscuous Rx Callback
    NetDevice::PromiscReceiveCallback m_promiscRxCallback;

    Mac48Address m_address;       ///< Address of this device.
    Ptr<Node> m_node;             ///< Node this device is installed on.
    Ptr<BridgeChannel> m_channel; ///< Collection of port channels into the Switch Channel.
    uint32_t m_ifIndex;           ///< Interface Index
    uint16_t m_mtu;               ///< Maximum Transmission Unit

    /// Switch's port type
    typedef std::vector<sat::Port> Ports_t;
    Ports_t m_ports; ///< Switch's ports

    uint64_t m_id;      ///< Unique identifier for this switch, needed for OpenFlow
    Time m_lookupDelay; ///< Flow Table Lookup Delay [overhead].

    Time m_lastExecute;     ///< Last time the periodic execution occurred.
    uint16_t m_flags;       ///< Flags; configurable by the controller.
    uint16_t m_missSendLen; ///< Flow Table Miss Send Length; configurable by the controller.

    std::unique_ptr<FlowTable> m_flowTable;
    uint32_t m_txcount1 = 0;
    uint32_t m_txcount2 = 0;
    uint32_t m_txcount3 = 0;
    
    // 令牌桶相关成员变量
    double m_tokenBucketCapacity;  // 令牌桶容量（字节）
    double m_tokenBucketTokens;    // 当前令牌数量（字节）
    Time m_lastTokenUpdate;        // 上次令牌更新时间
    double m_tokenRate;            // 令牌产生速率（字节/秒）
    
    // 丢包统计相关成员变量
    uint64_t m_droppedPackets;     // 因令牌桶限制而丢弃的数据包数量
    uint64_t m_totalReceivedPackets; // 总共接收到的数据包数量

    std::vector<uint32_t>* droppacketcount;
    mutable std::unordered_map<uint32_t, Mac48Address> m_ip2macCache;
    mutable bool m_ip2macCacheValid = false;
    std::unordered_map<const NetDevice*, size_t> m_portIndexCache;
    static ForwardTraceCallback m_forwardTraceCallback;
};

} // namespace ns3

#endif /* SATELLITE_DEVICE_H */
