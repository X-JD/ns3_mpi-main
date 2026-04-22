/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ns3/test.h"

#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/point-to-point-module.h"

#include "ns3/ipv4-address-helper.h"
#include "ns3/lsa-header.h"
#include "ns3/l1-summary-lsa.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/ospf-app.h"

#include <set>
#include <limits>
#include <tuple>

namespace ns3 {

namespace {

bool
HasSummaryRoute (const std::set<SummaryRoute> &routes, Ipv4Address address, Ipv4Mask mask,
                 uint32_t metric)
{
  return routes.find (SummaryRoute (address.Get (), mask.Get (), metric)) != routes.end ();
}

Ptr<L1SummaryLsa>
FetchSelfL1Summary (const Ptr<OspfApp> &app)
{
  const auto key =
      std::make_tuple (LsaHeader::LsType::L1SummaryLSAs, app->GetRouterId ().Get (),
                       app->GetRouterId ().Get ());
  auto pair = app->FetchLsa (key);
  if (pair.second == nullptr)
    {
      return nullptr;
    }
  return DynamicCast<L1SummaryLsa> (pair.second);
}

uint32_t
FindP2pInterfaceToNeighbor (const Ptr<Node> &node, uint32_t neighborNodeId)
{
  Ptr<Ipv4> ipv4 = node->GetObject<Ipv4> ();
  if (ipv4 == nullptr)
    {
      return std::numeric_limits<uint32_t>::max ();
    }

  for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces (); ++ifIndex)
    {
      Ptr<NetDevice> dev = ipv4->GetNetDevice (ifIndex);
      if (dev == nullptr || !dev->IsPointToPoint ())
        {
          continue;
        }

      Ptr<Channel> ch = dev->GetChannel ();
      if (ch == nullptr)
        {
          continue;
        }

      for (uint32_t d = 0; d < ch->GetNDevices (); ++d)
        {
          Ptr<NetDevice> peerDev = ch->GetDevice (d);
          if (peerDev == nullptr || peerDev == dev)
            {
              continue;
            }
          Ptr<Node> peerNode = peerDev->GetNode ();
          if (peerNode != nullptr && peerNode->GetId () == neighborNodeId)
            {
              return ifIndex;
            }
        }
    }

  return std::numeric_limits<uint32_t>::max ();
}

} // namespace

class OspfConfigureReachablePrefixesHelperTestCase : public TestCase
{
public:
  OspfConfigureReachablePrefixesHelperTestCase ()
    : TestCase ("OspfAppHelper::ConfigureReachablePrefixesFromInterfaces advertises connected p2p networks")
  {
  }

  void
  DoRun () override
  {
    NodeContainer nodes;
    nodes.Create (2);

    InternetStackHelper internet;
    internet.Install (nodes);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute ("DataRate", StringValue ("5Mbps"));
    p2p.SetChannelAttribute ("Delay", StringValue ("2ms"));

    NetDeviceContainer d01 = p2p.Install (NodeContainer (nodes.Get (0), nodes.Get (1)));

    Ipv4AddressHelper ipv4;
    ipv4.SetBase ("10.1.1.0", "255.255.255.252");
    ipv4.Assign (d01);

    OspfAppHelper ospf;
    ApplicationContainer apps = ospf.Install (nodes);

    Ptr<OspfApp> app0 = DynamicCast<OspfApp> (apps.Get (0));
    Ptr<OspfApp> app1 = DynamicCast<OspfApp> (apps.Get (1));
    NS_TEST_EXPECT_MSG_NE (app0, nullptr, "expected OspfApp on node0");
    NS_TEST_EXPECT_MSG_NE (app1, nullptr, "expected OspfApp on node1");

    ospf.ConfigureReachablePrefixesFromInterfaces (nodes);

    Ptr<L1SummaryLsa> l10 = FetchSelfL1Summary (app0);
    Ptr<L1SummaryLsa> l11 = FetchSelfL1Summary (app1);
    NS_TEST_EXPECT_MSG_NE (l10, nullptr, "expected node0 to have a self-originated L1SummaryLSA");
    NS_TEST_EXPECT_MSG_NE (l11, nullptr, "expected node1 to have a self-originated L1SummaryLSA");

    const Ipv4Address net ("10.1.1.0");
    const Ipv4Mask mask ("255.255.255.252");

    NS_TEST_EXPECT_MSG_EQ (HasSummaryRoute (l10->GetRoutes (), net, mask, 1), true,
                           "node0 should advertise 10.1.1.0/30 with metric 1");
    NS_TEST_EXPECT_MSG_EQ (HasSummaryRoute (l11->GetRoutes (), net, mask, 1), true,
                           "node1 should advertise 10.1.1.0/30 with metric 1");

    // Edge case: calling the helper twice should be idempotent.
    const auto beforeSize = l10->GetRoutes ().size ();
    ospf.ConfigureReachablePrefixesFromInterfaces (nodes);
    Ptr<L1SummaryLsa> l10Second = FetchSelfL1Summary (app0);
    NS_TEST_EXPECT_MSG_NE (l10Second, nullptr, "expected L1SummaryLSA after second call");
    NS_TEST_EXPECT_MSG_EQ (l10Second->GetRoutes ().size (), beforeSize,
                 "second ConfigureReachablePrefixesFromInterfaces call should not add duplicates");

    Simulator::Destroy ();
  }
};

class OspfHelperEmptyContainerNoCrashTestCase : public TestCase
{
public:
  OspfHelperEmptyContainerNoCrashTestCase ()
    : TestCase ("OspfAppHelper helpers are no-ops on empty NodeContainer")
  {
  }

  void
  DoRun () override
  {
    NodeContainer nodes;
    OspfAppHelper ospf;

    // Edge case: no nodes. These should not crash.
    ospf.ConfigureReachablePrefixesFromInterfaces (nodes);
    ospf.Preload (nodes);

    Simulator::Destroy ();
  }
};

class OspfPreloadSeedsL1SummaryTestCase : public TestCase
{
public:
  OspfPreloadSeedsL1SummaryTestCase ()
    : TestCase ("OspfAppHelper::Preload seeds L1SummaryLSA routes for connected p2p networks")
  {
  }

  void
  DoRun () override
  {
    NodeContainer nodes;
    nodes.Create (3);

    InternetStackHelper internet;
    internet.Install (nodes);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute ("DataRate", StringValue ("5Mbps"));
    p2p.SetChannelAttribute ("Delay", StringValue ("2ms"));

    NetDeviceContainer d01 = p2p.Install (NodeContainer (nodes.Get (0), nodes.Get (1)));
    NetDeviceContainer d12 = p2p.Install (NodeContainer (nodes.Get (1), nodes.Get (2)));

    Ipv4AddressHelper ipv4;
    ipv4.SetBase ("10.1.1.0", "255.255.255.252");
    ipv4.Assign (d01);
    ipv4.SetBase ("10.1.2.0", "255.255.255.252");
    ipv4.Assign (d12);

    OspfAppHelper ospf;
    ApplicationContainer apps = ospf.Install (nodes);

    Ptr<OspfApp> app0 = DynamicCast<OspfApp> (apps.Get (0));
    Ptr<OspfApp> app1 = DynamicCast<OspfApp> (apps.Get (1));
    Ptr<OspfApp> app2 = DynamicCast<OspfApp> (apps.Get (2));
    NS_TEST_EXPECT_MSG_NE (app0, nullptr, "expected OspfApp on node0");
    NS_TEST_EXPECT_MSG_NE (app1, nullptr, "expected OspfApp on node1");
    NS_TEST_EXPECT_MSG_NE (app2, nullptr, "expected OspfApp on node2");

    ospf.Preload (nodes);

    Ptr<L1SummaryLsa> l10 = FetchSelfL1Summary (app0);
    Ptr<L1SummaryLsa> l11 = FetchSelfL1Summary (app1);
    Ptr<L1SummaryLsa> l12 = FetchSelfL1Summary (app2);

    NS_TEST_EXPECT_MSG_NE (l10, nullptr, "expected node0 self-originated L1SummaryLSA after Preload");
    NS_TEST_EXPECT_MSG_NE (l11, nullptr, "expected node1 self-originated L1SummaryLSA after Preload");
    NS_TEST_EXPECT_MSG_NE (l12, nullptr, "expected node2 self-originated L1SummaryLSA after Preload");

    const Ipv4Mask mask ("255.255.255.252");
    NS_TEST_EXPECT_MSG_EQ (HasSummaryRoute (l10->GetRoutes (), Ipv4Address ("10.1.1.0"), mask, 1),
                           true, "node0 should advertise 10.1.1.0/30");

    NS_TEST_EXPECT_MSG_EQ (HasSummaryRoute (l11->GetRoutes (), Ipv4Address ("10.1.1.0"), mask, 1),
                           true, "node1 should advertise 10.1.1.0/30");
    NS_TEST_EXPECT_MSG_EQ (HasSummaryRoute (l11->GetRoutes (), Ipv4Address ("10.1.2.0"), mask, 1),
                           true, "node1 should advertise 10.1.2.0/30");

    NS_TEST_EXPECT_MSG_EQ (HasSummaryRoute (l12->GetRoutes (), Ipv4Address ("10.1.2.0"), mask, 1),
                           true, "node2 should advertise 10.1.2.0/30");

    Simulator::Destroy ();
  }
};

class OspfConfigureInterfaceAreasFromPartitionsTestCase : public TestCase
{
public:
  OspfConfigureInterfaceAreasFromPartitionsTestCase ()
    : TestCase ("OspfAppHelper::ConfigureInterfaceAreasFromPartitions auto-fills backbone interface areas")
  {
  }

  void
  DoRun () override
  {
    NodeContainer nodes;
    nodes.Create (3);

    InternetStackHelper internet;
    internet.Install (nodes);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute ("DataRate", StringValue ("5Mbps"));
    p2p.SetChannelAttribute ("Delay", StringValue ("2ms"));

    NetDeviceContainer d01 = p2p.Install (NodeContainer (nodes.Get (0), nodes.Get (1)));
    NetDeviceContainer d02 = p2p.Install (NodeContainer (nodes.Get (0), nodes.Get (2)));

    Ipv4AddressHelper ipv4;
    ipv4.SetBase ("10.1.1.0", "255.255.255.252");
    ipv4.Assign (d01);
    ipv4.SetBase ("10.1.2.0", "255.255.255.252");
    ipv4.Assign (d02);

    OspfAppHelper ospf;
    ApplicationContainer apps = ospf.Install (nodes);

    Ptr<OspfApp> app0 = DynamicCast<OspfApp> (apps.Get (0));
    Ptr<OspfApp> app1 = DynamicCast<OspfApp> (apps.Get (1));
    Ptr<OspfApp> app2 = DynamicCast<OspfApp> (apps.Get (2));
    NS_TEST_EXPECT_MSG_NE (app0, nullptr, "expected OspfApp on node0");
    NS_TEST_EXPECT_MSG_NE (app1, nullptr, "expected OspfApp on node1");
    NS_TEST_EXPECT_MSG_NE (app2, nullptr, "expected OspfApp on node2");

    app0->SetArea (0); // backbone
    app1->SetArea (1);
    app2->SetArea (2);

    ospf.ConfigureInterfaceAreasFromPartitions (nodes, 0);

    const uint32_t node1Id = nodes.Get (1)->GetId ();
    const uint32_t node2Id = nodes.Get (2)->GetId ();
    const uint32_t node0Id = nodes.Get (0)->GetId ();

    const uint32_t if01 = FindP2pInterfaceToNeighbor (nodes.Get (0), node1Id);
    const uint32_t if02 = FindP2pInterfaceToNeighbor (nodes.Get (0), node2Id);
    const uint32_t if10 = FindP2pInterfaceToNeighbor (nodes.Get (1), node0Id);
    const uint32_t if20 = FindP2pInterfaceToNeighbor (nodes.Get (2), node0Id);
    const uint32_t invalidIf = std::numeric_limits<uint32_t>::max ();

    NS_TEST_EXPECT_MSG_NE (if01, invalidIf, "node0 should have an interface to node1");
    NS_TEST_EXPECT_MSG_NE (if02, invalidIf, "node0 should have an interface to node2");
    NS_TEST_EXPECT_MSG_NE (if10, invalidIf, "node1 should have an interface to node0");
    NS_TEST_EXPECT_MSG_NE (if20, invalidIf, "node2 should have an interface to node0");

    NS_TEST_EXPECT_MSG_EQ (app0->GetInterfaceArea (if01), 1u,
                           "backbone node's interface to area-1 neighbor should be area 1");
    NS_TEST_EXPECT_MSG_EQ (app0->GetInterfaceArea (if02), 2u,
                           "backbone node's interface to area-2 neighbor should be area 2");
    NS_TEST_EXPECT_MSG_EQ (app1->GetInterfaceArea (if10), 1u,
                           "non-backbone node keeps its own partition area on backbone link");
    NS_TEST_EXPECT_MSG_EQ (app2->GetInterfaceArea (if20), 2u,
                           "non-backbone node keeps its own partition area on backbone link");

    // Edge case: repeat should be idempotent.
    ospf.ConfigureInterfaceAreasFromPartitions (nodes, 0);
    NS_TEST_EXPECT_MSG_EQ (app0->GetInterfaceArea (if01), 1u,
                           "repeated ConfigureInterfaceAreasFromPartitions should be stable (if01)");
    NS_TEST_EXPECT_MSG_EQ (app0->GetInterfaceArea (if02), 2u,
                           "repeated ConfigureInterfaceAreasFromPartitions should be stable (if02)");

    Simulator::Destroy ();
  }
};

class OspfAppHelperUnitTestSuite : public TestSuite
{
public:
  OspfAppHelperUnitTestSuite ()
    : TestSuite ("ospf-app-helper", UNIT)
  {
    AddTestCase (new OspfConfigureReachablePrefixesHelperTestCase (), TestCase::QUICK);
    AddTestCase (new OspfConfigureInterfaceAreasFromPartitionsTestCase (), TestCase::QUICK);
    AddTestCase (new OspfPreloadSeedsL1SummaryTestCase (), TestCase::QUICK);
    AddTestCase (new OspfHelperEmptyContainerNoCrashTestCase (), TestCase::QUICK);
  }
};

static OspfAppHelperUnitTestSuite g_ospfAppHelperUnitTestSuite;

} // namespace ns3
