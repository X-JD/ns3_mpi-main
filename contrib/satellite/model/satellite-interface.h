#ifndef SATELLITE_INTERFACE_H
#define SATELLITE_INTERFACE_H

#include <assert.h>
#include <errno.h>

// Include OFSI code
#include "ns3/address.h"
#include "ns3/log.h"
#include "ns3/mac48-address.h"
#include "ns3/net-device.h"
#include "ns3/nstime.h"
#include "ns3/packet.h"
#include "ns3/simulator.h"

#include <limits>
#include <map>
#include <set>

namespace ns3
{
class satelliteNetDevice;

namespace sat
{

struct Port
{
    Port()
        : config(0),
          state(0),
          netdev(nullptr),
          isGslPort(false),
          rx_packets(0),
          tx_packets(0),
          rx_bytes(0),
          tx_bytes(0),
          tx_dropped(0),
          mpls_ttl0_dropped(0)
    {
    }

    uint32_t config;                          ///< Some subset of OFPPC_* flags.
    uint32_t state;                           ///< Some subset of OFPPS_* flags.
    Ptr<NetDevice> netdev;                    ///< NetDevice pointer
    bool isGslPort;                           //!< Whether this port is backed by a GSL device
    unsigned long long int rx_packets;        //!< Counter of Rx packets
    unsigned long long int tx_packets;        //!< Counter of Tx packets
    unsigned long long int rx_bytes;          //!< Counter of Rx bytes
    unsigned long long int tx_bytes;          //!< Counter of Tx bytes
    unsigned long long int tx_dropped;        //!< Counter of Tx dropped packets
    unsigned long long int mpls_ttl0_dropped; //!< Counter of packets dropped due to MPLS TTL
};
} // namespace sat

} // namespace ns3

#endif /* SATELLITE_INTERFACE_H */
