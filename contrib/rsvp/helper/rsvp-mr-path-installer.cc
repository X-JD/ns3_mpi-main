/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
#include "rsvp-mr-path-installer.h"

#include "ns3/log.h"
#include "ns3/node.h"
#include "ns3/node-list.h"
#include "ns3/ospf-rsvp-route-provider.h"
#include "ns3/rsvp-qos-forwarder.h"

#include <algorithm>
#include <map>
#include <set>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("RsvpMrPathInstaller");

namespace
{

static constexpr uint32_t kMinPathId = 1u;
static constexpr uint32_t kMaxPathId = 3u;

struct PathInstallPlan
{
    uint32_t pathId = 0;
    uint32_t childSessionId = 0;
    bool synthetic = false;
    uint32_t syntheticSourcePathId = 0;
    std::vector<OspfRsvpRouteProvider::MrPathEntry> entries;
    std::map<uint32_t, Ptr<RsvpQosForwarder>> forwardersByNodeId;
};

Ptr<Node>
FindNodeById(uint32_t nodeId)
{
    const uint32_t nodeCount = NodeList::GetNNodes();
    for (uint32_t i = 0; i < nodeCount; ++i)
    {
        Ptr<Node> node = NodeList::GetNode(i);
        if (node && node->GetId() == nodeId)
        {
            return node;
        }
    }
    return nullptr;
}

Ptr<RsvpQosForwarder>
FindForwarderOnNode(Ptr<Node> node)
{
    if (!node)
    {
        return nullptr;
    }
    for (uint32_t i = 0; i < node->GetNApplications(); ++i)
    {
        Ptr<RsvpQosForwarder> forwarder = DynamicCast<RsvpQosForwarder>(node->GetApplication(i));
        if (forwarder)
        {
            return forwarder;
        }
    }
    return nullptr;
}

uint32_t
MakeMrChildSessionId(uint32_t baseSessionId, uint32_t pathId)
{
    // Keep aligned with RsvpApp internal MR sub-session rule.
    return baseSessionId * 100u + pathId;
}

} // namespace

MrPathInstallResult
InstallMrPathTableToForwarders(Ptr<OspfRsvpRouteProvider> provider,
                               uint32_t srcNodeId,
                               uint32_t dstNodeId,
                               uint32_t baseSessionId,
                               uint32_t mrGroupId,
                               uint32_t requestedPathCount,
                               bool strictPathCount,
                               uint32_t minInstalledPaths,
                               bool padMissingMrPathsWithPrimary)
{
    MrPathInstallResult result;

    if (!provider)
    {
        result.reason = "provider is null";
        return result;
    }
    if (requestedPathCount == 0)
    {
        result.reason = "requestedPathCount must be >= 1";
        return result;
    }

    const uint32_t requested =
        std::max(kMinPathId, std::min(requestedPathCount, kMaxPathId));
    result.requestedPathCount = requested;
    const uint32_t minRequired = std::max<uint32_t>(1u, minInstalledPaths);
    if (!strictPathCount && minRequired > requested)
    {
        result.reason = "minInstalledPaths exceeds requestedPathCount in degraded mode";
        return result;
    }

    std::vector<PathInstallPlan> plans;
    plans.reserve(requested);
    std::map<uint32_t, PathInstallPlan> realPlansByPathId;

    for (uint32_t pathId = kMinPathId; pathId <= requested; ++pathId)
    {
        if (!provider->HasMrPath(srcNodeId, dstNodeId, pathId))
        {
            continue;
        }

        PathInstallPlan plan;
        plan.pathId = pathId;
        plan.childSessionId = MakeMrChildSessionId(baseSessionId, pathId);
        plan.entries = provider->GetMrPathEntries(srcNodeId, dstNodeId, pathId);
        if (plan.entries.empty())
        {
            continue;
        }

        bool validPlan = true;
        for (const auto& entry : plan.entries)
        {
            if (entry.nextHopAddress == Ipv4Address::GetAny())
            {
                validPlan = false;
                break;
            }

            auto fit = plan.forwardersByNodeId.find(entry.currentNodeId);
            if (fit != plan.forwardersByNodeId.end())
            {
                continue;
            }

            Ptr<Node> currentNode = FindNodeById(entry.currentNodeId);
            Ptr<RsvpQosForwarder> forwarder = FindForwarderOnNode(currentNode);
            if (!forwarder)
            {
                validPlan = false;
                break;
            }
            plan.forwardersByNodeId[entry.currentNodeId] = forwarder;
        }

        if (validPlan)
        {
            plans.push_back(plan);
            realPlansByPathId[pathId] = plan;
        }
    }

    result.realDistinctPathCount = static_cast<uint32_t>(plans.size());

    if (padMissingMrPathsWithPrimary && plans.size() < requested)
    {
        auto primaryIt = realPlansByPathId.find(1u);
        if (primaryIt != realPlansByPathId.end())
        {
            for (uint32_t pathId = kMinPathId; pathId <= requested; ++pathId)
            {
                if (realPlansByPathId.find(pathId) != realPlansByPathId.end())
                {
                    continue;
                }

                PathInstallPlan syntheticPlan = primaryIt->second;
                syntheticPlan.pathId = pathId;
                syntheticPlan.childSessionId = MakeMrChildSessionId(baseSessionId, pathId);
                syntheticPlan.synthetic = true;
                syntheticPlan.syntheticSourcePathId = 1u;
                plans.push_back(syntheticPlan);
                result.syntheticPathIds.push_back(pathId);
                ++result.syntheticPathCount;
                NS_LOG_UNCOND("pathId=" << pathId << " synthetic duplicate of pathId=1");
                NS_LOG_WARN("pathId=" << pathId << " synthetic duplicate of pathId=1");
            }
        }
    }

    std::sort(plans.begin(), plans.end(), [](const PathInstallPlan& a, const PathInstallPlan& b) {
        return a.pathId < b.pathId;
    });
    std::sort(result.syntheticPathIds.begin(), result.syntheticPathIds.end());

    if (strictPathCount && plans.size() < requested)
    {
        result.reason = "strict path count requested but available paths are insufficient";
        return result;
    }

    if (!strictPathCount && plans.size() < minRequired)
    {
        result.reason = "degraded path count below minInstalledPaths";
        return result;
    }

    for (const auto& plan : plans)
    {
        for (const auto& entry : plan.entries)
        {
            Ptr<RsvpQosForwarder> forwarder = plan.forwardersByNodeId.at(entry.currentNodeId);
            forwarder->AddProtectedSession(plan.childSessionId, 0);
            // Use per-path last-hop link address as child-session receiver address.
            // This avoids mis-forwarding to receiver primary address on multi-interface dst.
            const Ipv4Address childReceiverAddress = plan.entries.back().nextHopAddress;
            forwarder->RegisterSessionReceiver(plan.childSessionId, childReceiverAddress);
            forwarder->RegisterMrPath(mrGroupId, plan.pathId, entry.nextHopAddress);

            MrForwardingHopInstall hop;
            hop.pathId = plan.pathId;
            hop.childSessionId = plan.childSessionId;
            hop.nodeId = entry.currentNodeId;
            hop.nextHopAddress = entry.nextHopAddress;
            result.installedHops.push_back(hop);
        }

        result.installedPathIds.push_back(plan.pathId);
        result.childSessionIdByPathId[plan.pathId] = plan.childSessionId;
    }

    result.installedPathCount = static_cast<uint32_t>(result.installedPathIds.size());
    result.success = strictPathCount ? (result.installedPathCount == requested)
                                     : (result.installedPathCount >= minRequired);

    if (!result.success && result.reason.empty())
    {
        result.reason = "install failed";
    }

    NS_LOG_INFO("InstallMrPathTableToForwarders result: success="
                << result.success << " src=" << srcNodeId << " dst=" << dstNodeId
                << " mrGroupId=" << mrGroupId << " requestedPaths=" << requested
                << " installedPaths=" << result.installedPathCount
                << " realDistinctPaths=" << result.realDistinctPathCount
                << " syntheticPaths=" << result.syntheticPathCount
                << " padMissingMrPathsWithPrimary=" << padMissingMrPathsWithPrimary
                << " strictPathCount=" << strictPathCount
                << " minInstalledPaths=" << minRequired);
    return result;
}

} // namespace ns3
