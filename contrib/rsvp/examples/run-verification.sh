#!/bin/bash

# Run the verification example and parse the output

echo "=========================================="
echo "Running MR-RSVP Per-Subpath Signaling Verification"
echo "=========================================="
echo ""

# Get the script directory and ns-3 root
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
NS3_ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"

cd "$NS3_ROOT"

# Copy example to scratch for easy compilation
echo "Copying example to scratch directory..."
cp contrib/rsvp/examples/rsvp-ospf-mr-per-subpath-signaling-verify-example.cc scratch/

# Build
echo "Building verification example..."
./ns3 build 2>&1 | tee /tmp/rsvp-verify-build.log
build_status=${PIPESTATUS[0]}

# Check if build succeeded.
# Do not grep for a success string here: different ns-3/CMake versions print
# different success messages, and some successful builds do not print
# "Build finished successfully". The command exit status is the source of truth.
if [ "$build_status" -ne 0 ]; then
    echo ""
    echo "ERROR: Build failed. Check /tmp/rsvp-verify-build.log for details."
    tail -20 /tmp/rsvp-verify-build.log
    exit 1
fi

echo ""
echo "Build successful!"
echo ""
echo "Running simulation..."
echo ""

# Run and capture output (enable all verification logs for parsing)
./ns3 run "scratch/rsvp-ospf-mr-per-subpath-signaling-verify-example --enableVerifyLogs=true" 2>&1 | tee /tmp/rsvp-verify-output.txt
run_status=${PIPESTATUS[0]}

# Check if simulation succeeded
if [ "$run_status" -ne 0 ]; then
    echo ""
    echo "ERROR: Simulation failed to run."
    tail -50 /tmp/rsvp-verify-output.txt
    exit 1
fi

echo ""
echo "=========================================="
echo "Parsing Verification Logs"
echo "=========================================="
echo ""

# Parse PATH sending
echo "1. PATH Messages Sent:"
grep "VERIFY-PATH-SEND" /tmp/rsvp-verify-output.txt | awk '{
    for(i=1; i<=NF; i++) {
        if($i ~ /pathId=/) {
            split($i, a, "=");
            pathId = a[2];
        }
        if($i ~ /childSessionId=/) {
            split($i, a, "=");
            childSessionId = a[2];
        }
    }
    print "   pathId=" pathId " childSessionId=" childSessionId;
}'

echo ""
echo "2. MR Path Routes:"
grep "VERIFY-MR-PATH-COMPUTED" /tmp/rsvp-verify-output.txt | awk '{
    for(i=1; i<=NF; i++) {
        if($i ~ /pathId=/) {
            split($i, a, "=");
            pathId = a[2];
        }
        if($i ~ /nodeSequence=/) {
            split($i, a, "=");
            nodeSeq = a[2];
        }
    }
    print "   pathId=" pathId " route=" nodeSeq;
}'

echo ""
echo "3. PATH Forwarding:"
grep "VERIFY-MR-PATH-FORWARD" /tmp/rsvp-verify-output.txt | head -10 | awk '{
    for(i=1; i<=NF; i++) {
        if($i ~ /pathId=/) {
            split($i, a, "=");
            pathId = a[2];
        }
        if($i ~ /currentNode=/) {
            split($i, a, "=");
            currentNode = a[2];
        }
        if($i ~ /nextHopNode=/) {
            split($i, a, "=");
            nextHopNode = a[2];
        }
    }
    print "   pathId=" pathId " hop: " currentNode " -> " nextHopNode;
}'

echo ""
echo "4. RESV Messages Sent:"
grep "VERIFY-RESV-SEND" /tmp/rsvp-verify-output.txt | awk '{
    for(i=1; i<=NF; i++) {
        if($i ~ /pathId=/) {
            split($i, a, "=");
            pathId = a[2];
        }
        if($i ~ /childSessionId=/) {
            split($i, a, "=");
            childSessionId = a[2];
        }
    }
    print "   pathId=" pathId " childSessionId=" childSessionId;
}'

echo ""
echo "5. Admission Control Results:"
echo "   SUCCESS:"
grep "VERIFY-ADMISSION-SUCCESS" /tmp/rsvp-verify-output.txt | awk '{
    for(i=1; i<=NF; i++) {
        if($i ~ /pathId=/) {
            split($i, a, "=");
            pathId = a[2];
        }
        if($i ~ /node=/) {
            split($i, a, "=");
            node = a[2];
        }
        if($i ~ /requested=/) {
            split($i, a, "=");
            requested = a[2];
        }
        if($i ~ /available=/) {
            split($i, a, "=");
            available = a[2];
        }
    }
    print "      pathId=" pathId " node=" node " requested=" requested " available=" available;
}'

echo "   FAILED:"
grep "VERIFY-ADMISSION-FAILED" /tmp/rsvp-verify-output.txt | awk '{
    for(i=1; i<=NF; i++) {
        if($i ~ /pathId=/) {
            split($i, a, "=");
            pathId = a[2];
        }
        if($i ~ /node=/) {
            split($i, a, "=");
            node = a[2];
        }
        if($i ~ /requested=/) {
            split($i, a, "=");
            requested = a[2];
        }
        if($i ~ /available=/) {
            split($i, a, "=");
            available = a[2];
        }
    }
    print "      pathId=" pathId " node=" node " requested=" requested " available=" available;
}'

echo ""
echo "6. Forwarding Installation:"
grep "VERIFY-REGISTER-MR-PATH" /tmp/rsvp-verify-output.txt | awk '{
    for(i=1; i<=NF; i++) {
        if($i ~ /pathId=/) {
            split($i, a, "=");
            pathId = a[2];
        }
        if($i ~ /node=/) {
            split($i, a, "=");
            node = a[2];
        }
        if($i ~ /mrGroupId=/) {
            split($i, a, "=");
            mrGroupId = a[2];
        }
    }
    print "   pathId=" pathId " node=" node " mrGroupId=" mrGroupId;
}'

echo ""
echo "7. Data Plane Usage:"
grep "VERIFY-DATA-PLANE-PATHS" /tmp/rsvp-verify-output.txt | head -3 | awk '{
    for(i=1; i<=NF; i++) {
        if($i ~ /establishedPathIds=/) {
            split($i, a, "=");
            pathIds = a[2];
        }
    }
    print "   Active pathIds: " pathIds;
}'

echo ""
echo "=========================================="
echo "Full verification log saved to: /tmp/rsvp-verify-output.txt"
echo "=========================================="
