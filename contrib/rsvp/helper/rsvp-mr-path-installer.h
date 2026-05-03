/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
#ifndef RSVP_MR_PATH_INSTALLER_H
#define RSVP_MR_PATH_INSTALLER_H

#include "ns3/ipv4-address.h"
#include "ns3/ptr.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ns3
{

class OspfRsvpRouteProvider;

/**
 * \ingroup applications
 * \brief One installed MR forwarding hop on one node.
 */
struct MrForwardingHopInstall
{
    uint32_t pathId = 0;
    uint32_t childSessionId = 0;
    uint32_t nodeId = 0;
    Ipv4Address nextHopAddress = Ipv4Address::GetAny();
};

/**
 * \ingroup applications
 * \brief MR forwarding install result summary.
 */
struct MrPathInstallResult
{
    bool success = false;
    uint32_t requestedPathCount = 0;
    uint32_t installedPathCount = 0;
    uint32_t realDistinctPathCount = 0;
    uint32_t syntheticPathCount = 0;
    std::vector<uint32_t> installedPathIds;
    std::vector<uint32_t> syntheticPathIds;
    std::map<uint32_t, uint32_t> childSessionIdByPathId;
    std::vector<MrForwardingHopInstall> installedHops;
    std::string reason;
};

/**
 * \ingroup applications
 * \brief Install MR forwarding entries from OSPF MR path table into forwarders.
 *
 * The installer reads provider-owned MR path table entries and writes
 * (mrGroupId, pathId -> nextHopAddress) mappings plus child-session protected
 * marks into per-node RsvpQosForwarder instances.
 *
 * It does not modify OSPF routing table/LSDB/normal IP forwarding.
 */
MrPathInstallResult InstallMrPathTableToForwarders(Ptr<OspfRsvpRouteProvider> provider,
                                                   uint32_t srcNodeId,
                                                   uint32_t dstNodeId,
                                                   uint32_t baseSessionId,
                                                   uint32_t mrGroupId,
                                                   uint32_t requestedPathCount,
                                                   bool strictPathCount,
                                                   uint32_t minInstalledPaths = 1,
                                                   bool padMissingMrPathsWithPrimary = false);

} // namespace ns3

#endif /* RSVP_MR_PATH_INSTALLER_H */
