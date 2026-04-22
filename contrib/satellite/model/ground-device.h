#ifndef GROUND_DEVICE_H
#define GROUND_DEVICE_H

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
#include <unordered_map>

namespace ns3
{
class groundNetDevice : public NetDevice
{
  public:
    static TypeId GetTypeId();

    groundNetDevice();
    ~groundNetDevice() override;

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
    void RunThroughFlowTable(Ptr<Packet> packet);
    Ptr<Ipv4Route> SearchRoute(Ptr<Packet> packet);

    NodeContainer All_Nodes;
    void handledata(std::string data);
    void GetFlowtable();
    void SetFlowTable(std::vector<std::string> flowtable);
  protected:
    void DoDispose() override;

    void ReceiveFromDevice(Ptr<NetDevice> netdev,
                           Ptr<const Packet> packet,
                           uint16_t protocol,
                           const Address& src,
                           const Address& dst,
                           PacketType packetType);

    void OutputPacket(Ptr<const Packet> packet, int out_port, Ipv4Address gw);
    void ChangeFlowTable(Ptr<Packet> packet);
    Mac48Address LookupNextHopMac(Ipv4Address gw) const;
    void RebuildIp2MacCache() const;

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
    mutable std::unordered_map<uint32_t, Mac48Address> m_ip2macCache;
    mutable bool m_ip2macCacheValid = false;
    std::unordered_map<const NetDevice*, size_t> m_portIndexCache;
};

} // namespace ns3

#endif /* GROUND_DEVICE_H */
