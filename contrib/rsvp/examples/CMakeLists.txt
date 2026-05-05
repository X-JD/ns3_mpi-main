build_lib_example(
    NAME rsvp-session-queue-disc-example
    SOURCE_FILES rsvp-session-queue-disc-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libospf}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
        ${libtraffic-control}
)

build_lib_example(
    NAME rsvp-minimal-example
    SOURCE_FILES rsvp-minimal-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-qos-congestion-example
    SOURCE_FILES rsvp-qos-congestion-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-ospf-ground-control-example
    SOURCE_FILES rsvp-ospf-ground-control-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libospf}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-ospf-hop-by-hop-qos-example
    SOURCE_FILES rsvp-ospf-hop-by-hop-qos-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libospf}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

# Focused single-goal RSVP examples
build_lib_example(
    NAME rsvp-path-resv-minimal-example
    SOURCE_FILES rsvp-path-resv-minimal-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-path-tear-example
    SOURCE_FILES rsvp-path-tear-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-soft-state-timeout-example
    SOURCE_FILES rsvp-soft-state-timeout-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-admission-accept-example
    SOURCE_FILES rsvp-admission-accept-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-admission-reject-example
    SOURCE_FILES rsvp-admission-reject-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-qos-no-rsvp-baseline-example
    SOURCE_FILES rsvp-qos-no-rsvp-baseline-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-qos-protected-flow-example
    SOURCE_FILES rsvp-qos-protected-flow-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-qos-best-effort-competition-example
    SOURCE_FILES rsvp-qos-best-effort-competition-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-ospf-control-plane-example
    SOURCE_FILES
        rsvp-ospf-control-plane-example.cc
        rsvp-example-utils.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libospf}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-ospf-hop-by-hop-forwarding-example
    SOURCE_FILES
        rsvp-ospf-hop-by-hop-forwarding-example.cc
        rsvp-example-utils.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libospf}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-ground300-control-smoke-example
    SOURCE_FILES rsvp-ground300-control-smoke-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libospf}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-ground300-bounded-stress-example
    SOURCE_FILES
        rsvp-ground300-bounded-stress-example.cc
        rsvp-example-utils.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libospf}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-ospf-failure-reroute-example
    SOURCE_FILES rsvp-ospf-failure-reroute-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libospf}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-mr-ecmp-redundant-example
    SOURCE_FILES rsvp-mr-ecmp-redundant-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libospf}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-ground-300-nodes-area-protected
    SOURCE_FILES rsvp-ground-300-nodes-area-protected.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libospf}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-ospf-ground300-mr-redundant-example
    SOURCE_FILES rsvp-ospf-ground300-mr-redundant-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libospf}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-ospf-mr-redundant-forwarding-example
    SOURCE_FILES rsvp-ospf-mr-redundant-forwarding-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libospf}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-ospf-mr-control-plane-install-example
    SOURCE_FILES rsvp-ospf-mr-control-plane-install-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libospf}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-ospf-mr-control-plane-teardown-example
    SOURCE_FILES rsvp-ospf-mr-control-plane-teardown-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libospf}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-ospf-mr-control-plane-reinstall-example
    SOURCE_FILES rsvp-ospf-mr-control-plane-reinstall-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libospf}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)

build_lib_example(
    NAME rsvp-ospf-ground300-mr-redundant-forwarding-example
    SOURCE_FILES rsvp-ospf-ground300-mr-redundant-forwarding-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libospf}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
)
build_lib_example(
    NAME rsvp-ospf-mr-per-subpath-signaling-verify-example
    SOURCE_FILES rsvp-ospf-mr-per-subpath-signaling-verify-example.cc
    LIBRARIES_TO_LINK
        ${librsvp}
        ${libospf}
        ${libcore}
        ${libnetwork}
        ${libapplications}
        ${libinternet}
        ${libpoint-to-point}
        ${libtraffic-control}
)

