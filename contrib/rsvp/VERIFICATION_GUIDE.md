# MR-RSVP Per-Subpath Signaling Verification Guide

## Overview

This document describes the verification mechanisms added to prove that OSPF-assisted per-subpath RSVP signaling works correctly.

## Verification Logs Added

### 1. PATH Sending Verification (`[VERIFY-PATH-SEND]`)

**Location:** `rsvp-app.cc:SendMrPathSet()`

**Log Format:**
```
[VERIFY-PATH-SEND] time=<seconds> node=<nodeId> baseSessionId=<id> childSessionId=<id> mrGroupId=<id> pathId=<id> pathCount=<count> requestedBandwidth=<kbps> nextHop=<address> mode=SIGNAL_PER_PATH
```

**What it proves:**
- Each MR path triggers an independent PATH message
- Each PATH has a unique childSessionId = baseSessionId * 100 + pathId
- All MR metadata (mrGroupId, pathId, pathCount) is correctly set

### 2. MR Path Computation Verification (`[VERIFY-MR-PATH-COMPUTED]`)

**Location:** `ospf-rsvp-route-provider.cc:BuildMrPath()`

**Log Format:**
```
[VERIFY-MR-PATH-COMPUTED] src=<nodeId> dst=<nodeId> pathId=<id> nodeSequence=<node1->node2->...> hopCount=<count>
```

**What it proves:**
- OSPF MR Provider successfully computes disjoint paths
- Each pathId has a complete node sequence
- Paths are truly different (different node sequences)

### 3. MR PATH Forwarding Verification (`[VERIFY-MR-PATH-FORWARD]`)

**Location:** `rsvp-app.cc:ForwardPath()`

**Log Format:**
```
[VERIFY-MR-PATH-FORWARD] childSessionId=<id> baseSessionId=<id> pathId=<id> currentNode=<nodeId> nextHopNode=<nodeId> nextHopAddr=<address>
```

**What it proves:**
- PATH messages follow their designated MR routes
- Each hop uses MR-aware routing (not OSPF shortest path)
- The actual forwarding path matches the computed MR path

**Error Log:**
```
[VERIFY-ERROR-MR-ROUTING-FAILED] childSessionId=<id> pathId=<id> src=<nodeId> dst=<nodeId> currentNode=<nodeId>
```

### 4. RESV Sending Verification (`[VERIFY-RESV-SEND]`)

**Location:** `rsvp-app.cc:SendResv()`

**Log Format:**
```
[VERIFY-RESV-SEND] time=<seconds> node=<nodeId> childSessionId=<id> baseSessionId=<id> mrGroupId=<id> pathId=<id> pathCount=<count> requestedBandwidth=<kbps> nextHop=<address>
```

**What it proves:**
- Receiver sends independent RESV for each child session
- RESV uses childSessionId (not baseSessionId)
- All MR metadata is preserved in RESV

### 5. Admission Control Verification

**Location:** `rsvp-app.cc:HandleResvMessage()`

**Success Log Format:**
```
[VERIFY-ADMISSION-SUCCESS] time=<seconds> node=<nodeId> childSessionId=<id> baseSessionId=<id> pathId=<id> interface=<ifIndex> requested=<kbps> capacity=<kbps> reserved=<kbps> available=<kbps>
```

**Failure Log Format:**
```
[VERIFY-ADMISSION-FAILED] time=<seconds> node=<nodeId> childSessionId=<id> baseSessionId=<id> pathId=<id> interface=<ifIndex> requested=<kbps> capacity=<kbps> reserved=<kbps> available=<kbps> reason=INSUFFICIENT_BANDWIDTH
```

**What it proves:**
- Each child session undergoes independent admission control
- Admission decisions are based on per-interface or total capacity
- Failed paths do not affect successful paths
- Capacity accounting is correct

### 6. Forwarding Installation Verification

**Session Installation (`[VERIFY-INSTALL-SESSION]`):**

**Location:** `rsvp-app.cc:HandleResvMessage()`

**Log Format:**
```
[VERIFY-INSTALL-SESSION] time=<seconds> node=<nodeId> childSessionId=<id> baseSessionId=<id> pathId=<id> bandwidth=<kbps> interface=<ifIndex> nextHop=<address>
```

**MR Path Registration (`[VERIFY-REGISTER-MR-PATH]`):**

**Log Format:**
```
[VERIFY-REGISTER-MR-PATH] time=<seconds> node=<nodeId> childSessionId=<id> baseSessionId=<id> mrGroupId=<id> pathId=<id> nextHop=<address>
```

**What it proves:**
- Protected session is installed AFTER admission success
- MR path is registered AFTER RESV success (in SIGNAL_PER_PATH mode)
- Only successful child sessions get forwarding state

### 7. Data Plane Verification

**Path Selection (`[VERIFY-DATA-PLANE-PATHS]`):**

**Location:** `rsvp-tagged-udp-client.cc:SendPacket()`

**Log Format:**
```
[VERIFY-DATA-PLANE-PATHS] time=<seconds> baseSessionId=<id> mrGroupId=<id> establishedPathIds=[<id1>,<id2>,...] count=<count>
```

**Replica Sending (`[VERIFY-DATA-REPLICA-SEND]`):**

**Log Format:**
```
[VERIFY-DATA-REPLICA-SEND] time=<seconds> baseSessionId=<id> childSessionId=<id> mrGroupId=<id> pathId=<id> mrSequence=<seq> replicaCount=<count>
```

**What it proves:**
- Data plane queries established pathIds from RSVP control plane
- Only RESV-successful pathIds are used
- Failed pathIds are excluded from data transmission

## Running Verification

### Method 1: Using the Verification Script

```bash
cd /home/zq718/qian/ns-allinone-3.40/ns-3.40/contrib/rsvp/examples
chmod +x run-verification.sh
./run-verification.sh
```

The script will:
1. Build the verification example
2. Run the simulation
3. Parse and display verification logs
4. Save full output to `/tmp/rsvp-verify-output.txt`

### Method 2: Manual Execution

```bash
cd /home/zq718/qian/ns-allinone-3.40/ns-3.40

# Copy example to scratch
cp contrib/rsvp/examples/rsvp-ospf-mr-per-subpath-signaling-verify-example.cc scratch/

# Build
./ns3 build

# Run
./ns3 run scratch/rsvp-ospf-mr-per-subpath-signaling-verify-example 2>&1 | tee verification-output.txt

# Parse specific verification logs
grep "VERIFY-PATH-SEND" verification-output.txt
grep "VERIFY-ADMISSION-SUCCESS" verification-output.txt
grep "VERIFY-ADMISSION-FAILED" verification-output.txt
grep "VERIFY-DATA-PLANE-PATHS" verification-output.txt
```

### Method 3: Using Existing Example

The original per-subpath signaling example also outputs verification logs:

```bash
./ns3 run rsvp-ospf-mr-per-subpath-signaling-example 2>&1 | grep "VERIFY"
```

## Expected Verification Results

For a topology with 3 MR paths where pathId=2 has insufficient capacity:

### 1. PATH Sending
```
[VERIFY-PATH-SEND] ... pathId=1 childSessionId=101 ...
[VERIFY-PATH-SEND] ... pathId=2 childSessionId=102 ...
[VERIFY-PATH-SEND] ... pathId=3 childSessionId=103 ...
```
✓ All 3 paths send independent PATH messages

### 2. MR Path Routes
```
[VERIFY-MR-PATH-COMPUTED] pathId=1 nodeSequence=0->1->4->5 ...
[VERIFY-MR-PATH-COMPUTED] pathId=2 nodeSequence=0->2->4->5 ...
[VERIFY-MR-PATH-COMPUTED] pathId=3 nodeSequence=0->3->4->5 ...
```
✓ Three disjoint paths computed

### 3. PATH Forwarding
```
[VERIFY-MR-PATH-FORWARD] pathId=1 currentNode=1 nextHopNode=4 ...
[VERIFY-MR-PATH-FORWARD] pathId=2 currentNode=2 nextHopNode=4 ...
[VERIFY-MR-PATH-FORWARD] pathId=3 currentNode=3 nextHopNode=4 ...
```
✓ Each PATH follows its designated route

### 4. RESV Sending
```
[VERIFY-RESV-SEND] ... pathId=1 childSessionId=101 ...
[VERIFY-RESV-SEND] ... pathId=2 childSessionId=102 ...
[VERIFY-RESV-SEND] ... pathId=3 childSessionId=103 ...
```
✓ Receiver sends RESV for each child session

### 5. Admission Control
```
[VERIFY-ADMISSION-SUCCESS] ... pathId=1 ... requested=500 available=500 ...
[VERIFY-ADMISSION-FAILED] ... pathId=2 ... requested=500 available=300 reason=INSUFFICIENT_BANDWIDTH
[VERIFY-ADMISSION-SUCCESS] ... pathId=3 ... requested=500 available=500 ...
```
✓ pathId=1 and pathId=3 succeed
✓ pathId=2 fails due to insufficient bandwidth
✓ Independent admission control per child session

### 6. Forwarding Installation
```
[VERIFY-INSTALL-SESSION] ... pathId=1 childSessionId=101 ...
[VERIFY-REGISTER-MR-PATH] ... pathId=1 mrGroupId=1001 ...
[VERIFY-INSTALL-SESSION] ... pathId=3 childSessionId=103 ...
[VERIFY-REGISTER-MR-PATH] ... pathId=3 mrGroupId=1001 ...
```
✓ Only pathId=1 and pathId=3 install forwarding state
✓ pathId=2 does NOT appear (admission failed)

### 7. Data Plane
```
[VERIFY-DATA-PLANE-PATHS] ... establishedPathIds=[1,3] count=2
[VERIFY-DATA-REPLICA-SEND] ... pathId=1 childSessionId=101 ...
[VERIFY-DATA-REPLICA-SEND] ... pathId=3 childSessionId=103 ...
```
✓ Data plane uses only pathId=1 and pathId=3
✓ pathId=2 is excluded (admission failed)

## Verification Checklist

Use this checklist to verify per-subpath signaling is working correctly:

- [ ] **PATH Sending**: All pathIds (1,2,3) send independent PATH messages
- [ ] **Child Session IDs**: Each PATH has childSessionId = baseSessionId * 100 + pathId
- [ ] **MR Path Routes**: Three different node sequences computed
- [ ] **MR-aware Forwarding**: PATH messages follow designated routes (not OSPF shortest path)
- [ ] **RESV Sending**: Receiver sends RESV for each child session
- [ ] **Independent Admission**: Each child session evaluated independently
- [ ] **Admission Failure**: pathId=2 fails due to capacity constraint
- [ ] **Admission Success**: pathId=1 and pathId=3 succeed
- [ ] **No Cross-Impact**: pathId=2 failure does not affect pathId=1 or pathId=3
- [ ] **Forwarding After RESV**: Protected session installed only after admission success
- [ ] **MR Path Registration**: RegisterMrPath called only for successful child sessions
- [ ] **Data Plane Exclusion**: pathId=2 not used for data transmission
- [ ] **Data Plane Inclusion**: pathId=1 and pathId=3 used for data transmission

## Troubleshooting

### No VERIFY logs appear

**Problem:** Verification logs are not printed.

**Solution:** 
- Ensure you're using `MrSetupMode = SIGNAL_PER_PATH`
- Check that `EnableMrRsvp = true`
- Verify OSPF MR Provider is configured

### All paths succeed (no admission failure)

**Problem:** pathId=2 should fail but succeeds.

**Solution:**
- Check router interface capacity configuration
- Ensure pathId=2 route goes through the bottleneck link
- Verify requested bandwidth exceeds bottleneck capacity

### MR-aware routing fails

**Problem:** `[VERIFY-ERROR-MR-ROUTING-FAILED]` appears.

**Solution:**
- Verify MR paths were built with `BuildMrPaths()`
- Check that MR path table contains entries for all pathIds
- Ensure node IDs are correctly resolved

### Data plane uses wrong pathIds

**Problem:** Data plane uses pathId=2 even though admission failed.

**Solution:**
- Check that `GetMrEstablishedPathIds()` is called
- Verify admission failure prevents RESV from reaching sender
- Ensure `m_establishedReservations` is updated correctly

## Files Modified

1. **contrib/rsvp/model/rsvp-app.cc**
   - Added `[VERIFY-PATH-SEND]` in `SendMrPathSet()`
   - Added `[VERIFY-MR-PATH-FORWARD]` in `ForwardPath()`
   - Added `[VERIFY-RESV-SEND]` in `SendResv()`
   - Added `[VERIFY-ADMISSION-SUCCESS]` and `[VERIFY-ADMISSION-FAILED]` in `HandleResvMessage()`
   - Added `[VERIFY-INSTALL-SESSION]` and `[VERIFY-REGISTER-MR-PATH]` in `HandleResvMessage()`

2. **contrib/rsvp/model/ospf-rsvp-route-provider.cc**
   - Added `[VERIFY-MR-PATH-COMPUTED]` in `BuildMrPath()`

3. **contrib/rsvp/model/rsvp-tagged-udp-client.cc**
   - Added `[VERIFY-DATA-PLANE-PATHS]` in `SendPacket()`
   - Added `[VERIFY-DATA-REPLICA-SEND]` in `SendPacket()`

4. **contrib/rsvp/examples/rsvp-ospf-mr-per-subpath-signaling-verify-example.cc** (NEW)
   - Verification example with intentional admission failure

5. **contrib/rsvp/examples/run-verification.sh** (NEW)
   - Automated verification script

## Summary

The verification mechanism provides comprehensive logging at every critical point in the per-subpath signaling flow:

1. **Control Plane**: PATH sending, MR routing, RESV sending, admission control
2. **Forwarding Plane**: Protected session installation, MR path registration
3. **Data Plane**: Path selection, replica transmission

All logs use a consistent `[VERIFY-*]` prefix for easy parsing and include all relevant identifiers (childSessionId, baseSessionId, pathId, mrGroupId) to trace the complete flow of each MR path.

The verification proves that:
- Each MR path undergoes independent RSVP signaling
- Admission control is truly per-child-session
- Failed paths do not install forwarding state
- Data plane only uses successfully reserved paths
