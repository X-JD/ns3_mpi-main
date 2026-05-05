# OSPF-Assisted Per-Subpath RSVP Signaling Implementation

## Overview

This implementation adds support for OSPF-assisted per-subpath RSVP signaling to the ns-3 RSVP module. Instead of directly installing forwarding state after path computation, each MR path now triggers independent PATH/RESV signaling with per-child-session admission control.

## Key Changes

### 1. Added MrSetupMode Configuration (rsvp-app.h/cc)

**New enum:**
```cpp
enum MrSetupMode
{
    INSTALL_ONLY = 0,      // Legacy: direct install after path computation
    SIGNAL_PER_PATH = 1    // New: independent PATH/RESV per subpath
};
```

**New attribute:**
- `MrSetupMode`: Controls MR-RSVP setup behavior (default: INSTALL_ONLY for backward compatibility)

**Getter/Setter:**
- `GetMrSetupMode()` / `SetMrSetupMode(MrSetupMode mode)`

### 2. Added MR-Aware Next-Hop Lookup (ospf-rsvp-route-provider.h/cc)

**New method:**
```cpp
bool LookupMrNextHop(uint32_t srcNodeId,
                     uint32_t dstNodeId,
                     uint32_t pathId,
                     uint32_t currentNodeId,
                     Ipv4Address& nextHop) const;
```

This method queries the MR path table to find the next hop for a specific pathId at a given node, enabling PATH messages to follow their designated MR routes instead of OSPF shortest paths.

### 3. Modified SendMrPathSet (rsvp-app.cc)

**SIGNAL_PER_PATH mode behavior:**
1. Calls `OspfRsvpRouteProvider::BuildMrPaths()` to compute MR paths
2. Does NOT call `InstallMrPathTableToForwarders()` (no direct install)
3. Sends independent PATH message for each available pathId
4. Each PATH carries:
   - `sessionId = baseSessionId * 100 + pathId` (child session)
   - `mrEnabled = true`
   - `mrGroupId`, `mrPathId`, `mrPathCount`
   - `requestedBandwidth` from base session

**INSTALL_ONLY mode behavior:**
- Preserves legacy behavior: uses ECMP next hops, directly registers MR paths in forwarder

### 4. Modified ForwardPath (rsvp-app.cc)

**MR-aware routing:**
- When `pathHeader.GetMrEnabled() == true` and `m_mrSetupMode == SIGNAL_PER_PATH`:
  - Uses `OspfRsvpRouteProvider::LookupMrNextHop()` to find next hop for specific pathId
  - Falls back to normal OSPF routing if MR lookup fails
- In INSTALL_ONLY mode:
  - Registers MR path in forwarder during PATH forwarding (legacy behavior)
- In SIGNAL_PER_PATH mode:
  - Does NOT register MR path during PATH forwarding (waits for RESV)

### 5. Modified HandleResvMessage (rsvp-app.cc)

**SIGNAL_PER_PATH mode behavior:**
- After admission control succeeds for a child session:
  - Calls `AddProtectedSession(childSessionId, bandwidth)`
  - Calls `RegisterSessionReceiver(childSessionId, receiverAddress)`
  - Calls `RegisterMrPath(mrGroupId, pathId, nextHopAddress)` (NEW)
- Only successful RESV triggers forwarding state installation

**Independent admission control:**
- Each child session (baseSessionId * 100 + pathId) is treated independently
- Existing `CanAdmitReservation()` already handles this correctly
- Shared links correctly account for multiple child sessions

### 6. Data Plane Already Correct (rsvp-tagged-udp-client.cc)

**Existing behavior (no changes needed):**
- `SendPacket()` calls `GetMrEstablishedPathIds(baseSessionId, mrGroupId)`
- `GetMrEstablishedPathIds()` returns only pathIds with successful RESV
- Data plane automatically sends replicas only on successful paths

## Usage

### Configuration

```cpp
Ptr<RsvpApp> senderRsvp = CreateObject<RsvpApp>();
senderRsvp->SetRole(RsvpApp::SENDER);
senderRsvp->SetEnableMrRsvp(true);
senderRsvp->SetMrSetupMode(RsvpApp::SIGNAL_PER_PATH);  // Enable per-subpath signaling
senderRsvp->SetMrTargetPathCount(3);
senderRsvp->SetMrGroupId(1001);
```

### Router Configuration with Interface Capacity

```cpp
Ptr<RsvpApp> routerRsvp = CreateObject<RsvpApp>();
routerRsvp->SetRole(RsvpApp::ROUTER);
routerRsvp->SetInterfaceCapacity(interfaceIndex, capacityKbps);
```

### Receiver Configuration for Child Sessions

```cpp
Ptr<RsvpApp> receiverRsvp = CreateObject<RsvpApp>();
receiverRsvp->SetRole(RsvpApp::RECEIVER);
// Register each child session
receiverRsvp->AddReceiverReservation(baseSessionId * 100 + 1, senderAddr, receiverAddr, bandwidth);
receiverRsvp->AddReceiverReservation(baseSessionId * 100 + 2, senderAddr, receiverAddr, bandwidth);
receiverRsvp->AddReceiverReservation(baseSessionId * 100 + 3, senderAddr, receiverAddr, bandwidth);
```

## Example

Run the demonstration example:

```bash
./ns3 run rsvp-ospf-mr-per-subpath-signaling-example
```

**Expected behavior:**
1. OSPF computes 3 disjoint paths (sender → r1 → agg, sender → r2 → agg, sender → r3 → agg)
2. Sender sends PATH for childSession=101, 102, 103
3. Each PATH follows its specific MR route
4. r2 has insufficient capacity (300 Kbps < 500 Kbps requested)
5. childSession=102 (pathId=2) fails admission at r2
6. childSession=101 and 103 succeed
7. Data plane sends replicas only on pathId=1 and pathId=3

## Verification

### Check Control Plane Logs

Look for these log messages:

**Sender sends MR PATH:**
```
Sender sent MR Path (SIGNAL_PER_PATH): baseSession=1 subSession=101 group=1001 pathId=1/3 nextHop=...
Sender sent MR Path (SIGNAL_PER_PATH): baseSession=1 subSession=102 group=1001 pathId=2/3 nextHop=...
Sender sent MR Path (SIGNAL_PER_PATH): baseSession=1 subSession=103 group=1001 pathId=3/3 nextHop=...
```

**Router forwards PATH using MR routing:**
```
Forward MR PATH using MR-aware routing: session=102 pathId=2 currentNode=2 nextHop=...
```

**Router admission control:**
```
Admission accepted on interface=2 session=101 requested=500 reserved=500/1000 Kbps
Admission rejected on interface=2 session=102 requested=500 available=300 Kbps
Admission accepted on interface=2 session=103 requested=500 reserved=500/1000 Kbps
```

**MR path registration after RESV:**
```
Registered MR path after RESV success: group=1001 pathId=1 nextHop=... session=101
Registered MR path after RESV success: group=1001 pathId=3 nextHop=... session=103
```

**Sender receives RESV:**
```
Sender received Resv: session=101
Sender received Resv: session=103
```

### Check Data Plane

The client should send replicas only on established paths:
```
Established pathIds for data plane: 1,3
```

## Files Modified

1. **contrib/rsvp/model/rsvp-app.h**
   - Added `MrSetupMode` enum
   - Added `m_mrSetupMode` member variable
   - Added `GetMrSetupMode()` / `SetMrSetupMode()` methods

2. **contrib/rsvp/model/rsvp-app.cc**
   - Added `MrSetupMode` attribute
   - Modified `SendMrPathSet()` to support both modes
   - Modified `ForwardPath()` to use MR-aware routing
   - Modified `HandleResvMessage()` to register MR paths after RESV success
   - Added getter/setter implementations

3. **contrib/rsvp/model/ospf-rsvp-route-provider.h**
   - Added `LookupMrNextHop()` method declaration

4. **contrib/rsvp/model/ospf-rsvp-route-provider.cc**
   - Implemented `LookupMrNextHop()` method

5. **contrib/rsvp/examples/rsvp-ospf-mr-per-subpath-signaling-example.cc** (NEW)
   - Demonstration example with intentional admission failure on pathId=2

## Backward Compatibility

The default `MrSetupMode` is `INSTALL_ONLY`, which preserves the original behavior:
- Direct forwarding state installation after path computation
- ECMP-based next hop selection
- No per-subpath signaling

Existing code continues to work without modification.

## Design Rationale

### Why Child Session IDs?

Using `childSessionId = baseSessionId * 100 + pathId` ensures:
- Each MR path is treated as an independent RSVP session
- Existing admission control logic works without modification
- Shared links correctly account for multiple reservations
- State management (PathState, ResvState) naturally separates per-path

### Why MR-Aware Routing?

Without MR-aware routing, PATH messages would follow OSPF shortest path, defeating the purpose of computing disjoint MR paths. The `LookupMrNextHop()` method ensures each PATH follows its designated route.

### Why Register MR Path After RESV?

In SIGNAL_PER_PATH mode, forwarding state should only be installed for paths that successfully complete admission control. Registering during PATH forwarding (INSTALL_ONLY behavior) would allow data to be sent on paths that later fail RESV.

## Future Enhancements

1. **PathErr/ResvErr propagation**: Currently minimal; could be enhanced for better error reporting
2. **Soft-state refresh**: Child sessions could benefit from coordinated refresh
3. **Dynamic path switching**: React to RESV failures by attempting alternate paths
4. **Bandwidth aggregation**: Allow multiple child sessions to share bandwidth quota

## Testing

Run the example and verify:
1. ✓ Each pathId sends independent PATH
2. ✓ Each PATH follows its MR route (not shortest path)
3. ✓ Each child session undergoes independent admission control
4. ✓ Only successful paths are used for data forwarding
5. ✓ Intentional capacity constraint causes expected failure

## Summary

This implementation successfully decouples MR path computation from forwarding state installation, enabling true per-subpath RSVP signaling with independent admission control. The design maintains backward compatibility while providing a clean migration path to the new signaling model.
