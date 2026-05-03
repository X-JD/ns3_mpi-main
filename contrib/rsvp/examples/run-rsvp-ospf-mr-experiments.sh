#!/usr/bin/env bash
set -euo pipefail

if [[ ! -x ./ns3 ]]; then
  echo "ERROR: 请在 ns-3.40 项目根目录运行本脚本。" >&2
  exit 1
fi

run_step() {
  local title="$1"
  shift
  echo
  echo "============================================================"
  echo "[RUN] ${title}"
  echo "============================================================"
  "$@"
}

run_ns3() {
  local title="$1"
  local command="$2"
  echo
  echo "============================================================"
  echo "[RUN] ${title}"
  echo "[CMD] ./ns3 run \"${command}\""
  echo "============================================================"
  ./ns3 run "${command}"
}

run_step "Build ns-3 RSVP targets" env CCACHE_DISABLE=1 ./ns3 build
run_step "Run RSVP test suite" ./test.py -n -s rsvp

run_ns3 "MR mechanism split validation" \
  "rsvp-ospf-mr-redundant-forwarding-example"

run_ns3 "MR control-plane auto install" \
  "rsvp-ospf-mr-control-plane-install-example"

run_ns3 "MR control-plane teardown cleanup" \
  "rsvp-ospf-mr-control-plane-teardown-example"

run_ns3 "MR explicit reinstall" \
  "rsvp-ospf-mr-control-plane-reinstall-example"

run_ns3 "Ground300 sparse migration validation" \
  "rsvp-ospf-ground300-mr-redundant-forwarding-example --horizontalRows=1 --requestedPathCount=3 --strictPathCount=false --minInstalledPaths=1"

run_ns3 "Ground300 three-path redundancy validation" \
  "rsvp-ospf-ground300-mr-redundant-forwarding-example --horizontalRows=15 --requestedPathCount=3 --strictPathCount=true --minInstalledPaths=3"

run_ns3 "Ground300 synthetic padding pipeline validation" \
  "rsvp-ospf-ground300-mr-redundant-forwarding-example --horizontalRows=1 --requestedPathCount=3 --strictPathCount=true --minInstalledPaths=3 --padMissingMrPathsWithPrimary=true"

echo
echo "============================================================"
echo "PASS: all OSPF-assisted MR-RSVP experiments completed"
echo "============================================================"
