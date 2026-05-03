/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-test-suite.cc
 * \brief RSVP 测试套件入口。
 *
 * 汇总控制面、路由适配与应用层 QoS forwarder 的单元/快速测试用例。
 * 当前测试目标是“简化 RSVP 原型机制回归”，而非完整 RFC 2205 一致性验证。
 */

#include "ns3/test.h"

namespace ns3
{

TestCase* CreateRsvpSingleSessionSuccessTestCase();
TestCase* CreateRsvpAdmissionRejectTestCase();
TestCase* CreateRsvpReleaseAndReestablishTestCase();
TestCase* CreateRsvpMultiSessionCompetitionTestCase();
TestCase* CreateRsvpResvTearTestCase();
TestCase* CreateRsvpPathTearTestCase();
TestCase* CreateRsvpReceiverAbandonReservationTestCase();
TestCase* CreateRsvpRejectDrivenAutoTeardownTestCase();
TestCase* CreateRsvpPathErrReceiveBasicTestCase();
TestCase* CreateRsvpPathErrDoesNotMutateStateTestCase();
TestCase* CreateRsvpMalformedPathTriggersPathErrTestCase();
TestCase* CreateRsvpMalformedResvTriggersResvErrTestCase();
TestCase* CreateRsvpHeaderWireFormatTestCase();
TestCase* CreateRsvpHeaderWireFormatMalformedTestCase();
TestCase* CreateRsvpOspfRouteProviderWithoutOspfTestCase();
TestCase* CreateRsvpOspfRouteProviderDirectNextHopTestCase();
TestCase* CreateRsvpOspfMrPrimaryPathExportTestCase();
TestCase* CreateRsvpOspfMrAlternatePathsExportTestCase();
TestCase* CreateRsvpOspfMrAlternatePathFailureTestCase();
TestCase* CreateRsvpOspfMrPathInstallerSuccessTestCase();
TestCase* CreateRsvpOspfMrPathInstallerStrictAndDegradedTestCase();
TestCase* CreateRsvpSenderPathUsesRouteProviderTestCase();
TestCase* CreateRsvpIntermediatePathForwardUsesRouteProviderTestCase();
TestCase* CreateRsvpResvReturnsUsingPathStatePreviousHopTestCase();
TestCase* CreateRsvpPathTearFollowsPathStateNextHopTestCase();
TestCase* CreateRsvpSoftStateTimeoutReleasesMultihopStateTestCase();
TestCase* CreateRsvpPerInterfaceAdmissionAcceptsTestCase();
TestCase* CreateRsvpPerInterfaceAdmissionRejectsTestCase();
TestCase* CreateRsvpConcurrentSessionsShareInterfaceCapacityTestCase();
TestCase* CreateRsvpConcurrentAdmissionRejectDoesNotOverReserveTestCase();
TestCase* CreateRsvpQosForwarderUnprotectedTaggedPacketTestCase();
TestCase* CreateRsvpQosForwarderProtectedTaggedPacketTestCase();
TestCase* CreateRsvpQosForwarderRemoveProtectionTestCase();
TestCase* CreateRsvpQosForwarderTokenBucketTestCase();
TestCase* CreateRsvpQosForwarderProtectedReservationMetadataTestCase();
TestCase* CreateRsvpQosForwarderRouteProviderRegistryTestCase();
TestCase* CreateRsvpQosForwarderHopByHopRouteDecisionTestCase();
TestCase* CreateRsvpFlowTagMrRoundTripTestCase();
TestCase* CreateOspfRsvpRouteProviderEcmpTestCase();
TestCase* CreateOspfRsvpRouteProviderNonEcmpTestCase();
TestCase* CreateRsvpTaggedUdpClientMrDisabledSingleReplicaTestCase();
TestCase* CreateRsvpMrReceiverMrEnabledGateTestCase();

class RsvpMinimalTestCase : public TestCase
{
  public:
    RsvpMinimalTestCase()
        : TestCase("rsvp minimal compile test")
    {
    }

  private:
    void DoRun() override
    {
        NS_TEST_ASSERT_MSG_EQ(true, true, "RSVP minimal test should pass");
    }
};

class RsvpTestSuite : public TestSuite
{
  public:
    RsvpTestSuite()
        : TestSuite("rsvp", Type::UNIT)
    {
        AddTestCase(new RsvpMinimalTestCase, TestCase::QUICK);
        AddTestCase(CreateRsvpSingleSessionSuccessTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpAdmissionRejectTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpReleaseAndReestablishTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpMultiSessionCompetitionTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpResvTearTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpPathTearTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpReceiverAbandonReservationTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpRejectDrivenAutoTeardownTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpPathErrReceiveBasicTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpPathErrDoesNotMutateStateTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpMalformedPathTriggersPathErrTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpMalformedResvTriggersResvErrTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpHeaderWireFormatTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpHeaderWireFormatMalformedTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpOspfRouteProviderWithoutOspfTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpOspfRouteProviderDirectNextHopTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpOspfMrPrimaryPathExportTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpOspfMrAlternatePathsExportTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpOspfMrAlternatePathFailureTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpOspfMrPathInstallerSuccessTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpOspfMrPathInstallerStrictAndDegradedTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpSenderPathUsesRouteProviderTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpIntermediatePathForwardUsesRouteProviderTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpResvReturnsUsingPathStatePreviousHopTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpPathTearFollowsPathStateNextHopTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpSoftStateTimeoutReleasesMultihopStateTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpPerInterfaceAdmissionAcceptsTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpPerInterfaceAdmissionRejectsTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpConcurrentSessionsShareInterfaceCapacityTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpConcurrentAdmissionRejectDoesNotOverReserveTestCase(),
                    TestCase::QUICK);
        AddTestCase(CreateRsvpQosForwarderUnprotectedTaggedPacketTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpQosForwarderProtectedTaggedPacketTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpQosForwarderRemoveProtectionTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpQosForwarderTokenBucketTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpQosForwarderProtectedReservationMetadataTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpQosForwarderRouteProviderRegistryTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpQosForwarderHopByHopRouteDecisionTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpFlowTagMrRoundTripTestCase(), TestCase::QUICK);
        AddTestCase(CreateOspfRsvpRouteProviderNonEcmpTestCase(), TestCase::QUICK);
        AddTestCase(CreateOspfRsvpRouteProviderEcmpTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpTaggedUdpClientMrDisabledSingleReplicaTestCase(), TestCase::QUICK);
        AddTestCase(CreateRsvpMrReceiverMrEnabledGateTestCase(), TestCase::QUICK);
    }
};

static RsvpTestSuite g_rsvpTestSuite;

} // namespace ns3
