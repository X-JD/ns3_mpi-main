/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-route-provider-test.cc
 * \brief RSVP 路由适配层测试。
 *
 * 重点验证：
 * - OspfRsvpRouteProvider 在缺失 OSPF 时的失败行为；
 * - 直连路由 gateway=0.0.0.0 的 nextHop 解析；
 * - PATH 转发是否优先使用 RouteProvider 给出的 nextHop。
 *
 * \note 该测试验证“RSVP 与路由模块的集成语义”，不验证 OSPF 算法本身。
 */

#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/ipv4-address.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-metric-helper.h"
#include "ns3/rsvp-mr-path-installer.h"
#include "ns3/ospf-rsvp-route-provider.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-tagged-udp-client.h"
#include "ns3/rsvp-qos-forwarder.h"
#include "ns3/rsvp-route-provider.h"
#include "ns3/simulator.h"
#include "ns3/test.h"

namespace ns3
{

using MetricsAdjList = OspfApp::MetricsAdjList;

class RsvpOspfRouteProviderWithoutOspfTestCase : public TestCase
{
  public:
    RsvpOspfRouteProviderWithoutOspfTestCase()
        : TestCase("OspfRsvpRouteProvider should report miss when OspfApp is not set")
    {
    }

  private:
    void DoRun() override
    {
        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        const auto result = provider->Lookup(Ipv4Address("10.0.0.1"));
        NS_TEST_ASSERT_MSG_EQ(result.found, false, "Lookup should fail without OspfApp");
    }
};

TestCase*
CreateRsvpOspfRouteProviderWithoutOspfTestCase()
{
    return new RsvpOspfRouteProviderWithoutOspfTestCase();
}

class RsvpOspfRouteProviderDirectNextHopTestCase : public TestCase
{
  public:
    RsvpOspfRouteProviderDirectNextHopTestCase()
        : TestCase("OspfRsvpRouteProvider should map direct route gateway 0.0.0.0 to destination")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(2);

        PointToPointHelper p2p;
        p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("2ms"));
        NetDeviceContainer devices = p2p.Install(nodes.Get(0), nodes.Get(1));

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.60.1.0", "255.255.255.0");
        Ipv4InterfaceContainer interfaces = ipv4.Assign(devices);
        const Ipv4Address receiverAddress = interfaces.GetAddress(1);

        Ptr<Ipv4> ipv4Node0 = nodes.Get(0)->GetObject<Ipv4>();
        NS_TEST_ASSERT_MSG_NE(ipv4Node0, nullptr, "Missing IPv4 on node 0");
        Ipv4StaticRoutingHelper staticRoutingHelper;
        Ptr<Ipv4StaticRouting> staticRouting = staticRoutingHelper.GetStaticRouting(ipv4Node0);
        NS_TEST_ASSERT_MSG_NE(staticRouting, nullptr, "Missing static routing on node 0");

        staticRouting->AddNetworkRouteTo(receiverAddress,
                                         Ipv4Mask("255.255.255.255"),
                                         1,
                                         10);

        Ptr<OspfApp> ospfApp = CreateObject<OspfApp>();
        ospfApp->SetRouting(staticRouting);

        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(nodes.Get(0));
        provider->SetOspfApp(ospfApp);

        auto result = provider->Lookup(receiverAddress);
        NS_TEST_ASSERT_MSG_EQ(result.found, true, "Expected route provider to find direct route");
        NS_TEST_ASSERT_MSG_EQ(result.nextHop,
                              receiverAddress,
                              "Direct route nextHop should be destination address");
        NS_TEST_ASSERT_MSG_NE(result.localAddress,
                              Ipv4Address::GetAny(),
                              "Expected valid localAddress on direct route");
    }
};

TestCase*
CreateRsvpOspfRouteProviderDirectNextHopTestCase()
{
    return new RsvpOspfRouteProviderDirectNextHopTestCase();
}

class RsvpOspfMrPrimaryPathExportTestCase : public TestCase
{
  public:
    RsvpOspfMrPrimaryPathExportTestCase()
        : TestCase("OspfRsvpRouteProvider should export MR primary path table with pathId=1")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(5);

        PointToPointHelper p2p;
        p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer d01 = p2p.Install(nodes.Get(0), nodes.Get(1));
        NetDeviceContainer d12 = p2p.Install(nodes.Get(1), nodes.Get(2));
        NetDeviceContainer d24 = p2p.Install(nodes.Get(2), nodes.Get(4));
        NetDeviceContainer d13 = p2p.Install(nodes.Get(1), nodes.Get(3));
        NetDeviceContainer d34 = p2p.Install(nodes.Get(3), nodes.Get(4));

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.70.1.0", "255.255.255.0");
        Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
        ipv4.SetBase("10.70.2.0", "255.255.255.0");
        Ipv4InterfaceContainer if12 = ipv4.Assign(d12);
        ipv4.SetBase("10.70.3.0", "255.255.255.0");
        Ipv4InterfaceContainer if24 = ipv4.Assign(d24);
        ipv4.SetBase("10.70.4.0", "255.255.255.0");
        Ipv4InterfaceContainer if13 = ipv4.Assign(d13);
        ipv4.SetBase("10.70.5.0", "255.255.255.0");
        Ipv4InterfaceContainer if34 = ipv4.Assign(d34);

        const Ipv4Address receiverAddress = if24.GetAddress(1);
        const uint32_t srcNodeId = nodes.Get(0)->GetId();
        const uint32_t n1NodeId = nodes.Get(1)->GetId();
        const uint32_t n2NodeId = nodes.Get(2)->GetId();
        const uint32_t dstNodeId = nodes.Get(4)->GetId();

        Ipv4StaticRoutingHelper staticRoutingHelper;
        std::vector<Ptr<OspfApp>> ospfApps(nodes.GetN());

        for (uint32_t i = 0; i < nodes.GetN(); ++i)
        {
            Ptr<Ipv4> nodeIpv4 = nodes.Get(i)->GetObject<Ipv4>();
            NS_TEST_ASSERT_MSG_NE(nodeIpv4, nullptr, "Missing IPv4 stack on node");
            Ptr<Ipv4StaticRouting> staticRouting = staticRoutingHelper.GetStaticRouting(nodeIpv4);
            NS_TEST_ASSERT_MSG_NE(staticRouting, nullptr, "Missing static routing table");

            if (i == 0)
            {
                staticRouting->AddHostRouteTo(receiverAddress,
                                              if01.GetAddress(1),
                                              d01.Get(0)->GetIfIndex(),
                                              10);
            }
            else if (i == 1)
            {
                staticRouting->AddHostRouteTo(receiverAddress,
                                              if12.GetAddress(1),
                                              d12.Get(0)->GetIfIndex(),
                                              10);
                staticRouting->AddHostRouteTo(receiverAddress,
                                              if13.GetAddress(1),
                                              d13.Get(0)->GetIfIndex(),
                                              50);
            }
            else if (i == 2)
            {
                staticRouting->AddHostRouteTo(receiverAddress, d24.Get(0)->GetIfIndex(), 10);
            }
            else if (i == 3)
            {
                staticRouting->AddHostRouteTo(receiverAddress, d34.Get(0)->GetIfIndex(), 10);
            }

            Ptr<OspfApp> ospf = CreateObject<OspfApp>();
            ospf->SetRouting(staticRouting);
            nodes.Get(i)->AddApplication(ospf);
            ospfApps[i] = ospf;
        }

        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(nodes.Get(0));
        provider->SetOspfApp(ospfApps[0]);

        const bool ok = provider->BuildPrimaryMrPath(srcNodeId, dstNodeId);
        NS_TEST_ASSERT_MSG_EQ(ok, true, "Expected to export primary MR path");
        if (!ok)
        {
            return;
        }
        NS_TEST_ASSERT_MSG_EQ(provider->HasMrPath(srcNodeId, dstNodeId, 1),
                              true,
                              "Expected pathId=1 to be present");
        NS_TEST_ASSERT_MSG_EQ(provider->HasMrPath(srcNodeId, dstNodeId, 2),
                              false,
                              "pathId=2 should not be present in first step");

        const auto pathNodes = provider->GetMrPathNodes(srcNodeId, dstNodeId, 1);
        NS_TEST_ASSERT_MSG_EQ(pathNodes.size(), 4u, "Expected 4 nodes on primary path");
        if (pathNodes.size() != 4u)
        {
            return;
        }
        NS_TEST_ASSERT_MSG_EQ(pathNodes[0], srcNodeId, "Unexpected primary path node[0]");
        NS_TEST_ASSERT_MSG_EQ(pathNodes[1], n1NodeId, "Unexpected primary path node[1]");
        NS_TEST_ASSERT_MSG_EQ(pathNodes[2], n2NodeId, "Unexpected primary path node[2]");
        NS_TEST_ASSERT_MSG_EQ(pathNodes[3], dstNodeId, "Unexpected primary path node[3]");

        const auto entries = provider->GetMrPathEntries(srcNodeId, dstNodeId, 1);
        NS_TEST_ASSERT_MSG_EQ(entries.size(), 3u, "Expected 3 MR path entries");
        if (entries.size() != 3u)
        {
            return;
        }

        NS_TEST_ASSERT_MSG_EQ(entries[0].srcNodeId, srcNodeId, "entry[0] srcNodeId mismatch");
        NS_TEST_ASSERT_MSG_EQ(entries[0].dstNodeId, dstNodeId, "entry[0] dstNodeId mismatch");
        NS_TEST_ASSERT_MSG_EQ(entries[0].pathId, 1u, "entry[0] pathId mismatch");
        NS_TEST_ASSERT_MSG_EQ(entries[0].currentNodeId, srcNodeId, "entry[0] current node mismatch");
        NS_TEST_ASSERT_MSG_EQ(entries[0].nextHopNodeId, n1NodeId, "entry[0] next hop node mismatch");
        NS_TEST_ASSERT_MSG_EQ(entries[0].nextHopAddress,
                              if01.GetAddress(1),
                              "entry[0] nextHopAddress must be node1 address on 0-1 link");
        NS_TEST_ASSERT_MSG_EQ(entries[0].cost, 3u, "entry[0] cost mismatch");

        NS_TEST_ASSERT_MSG_EQ(entries[1].currentNodeId, n1NodeId, "entry[1] current node mismatch");
        NS_TEST_ASSERT_MSG_EQ(entries[1].nextHopNodeId, n2NodeId, "entry[1] next hop node mismatch");
        NS_TEST_ASSERT_MSG_EQ(entries[1].nextHopAddress,
                              if12.GetAddress(1),
                              "entry[1] nextHopAddress must be node2 address on 1-2 link");
        NS_TEST_ASSERT_MSG_EQ(entries[1].cost, 3u, "entry[1] cost mismatch");

        NS_TEST_ASSERT_MSG_EQ(entries[2].currentNodeId, n2NodeId, "entry[2] current node mismatch");
        NS_TEST_ASSERT_MSG_EQ(entries[2].nextHopNodeId, dstNodeId, "entry[2] next hop node mismatch");
        NS_TEST_ASSERT_MSG_EQ(entries[2].nextHopAddress,
                              if24.GetAddress(1),
                              "entry[2] nextHopAddress must be node4 address on 2-4 link");
        NS_TEST_ASSERT_MSG_EQ(entries[2].cost, 3u, "entry[2] cost mismatch");
    }
};

TestCase*
CreateRsvpOspfMrPrimaryPathExportTestCase()
{
    return new RsvpOspfMrPrimaryPathExportTestCase();
}

class RsvpOspfMrAlternatePathsExportTestCase : public TestCase
{
  public:
    RsvpOspfMrAlternatePathsExportTestCase()
        : TestCase("OspfRsvpRouteProvider should build pathId 2 and 3 with edge-blocking on shared-merge topology")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(6);

        PointToPointHelper p2p;
        p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer d01 = p2p.Install(nodes.Get(0), nodes.Get(1));
        NetDeviceContainer d14 = p2p.Install(nodes.Get(1), nodes.Get(4));
        NetDeviceContainer d02 = p2p.Install(nodes.Get(0), nodes.Get(2));
        NetDeviceContainer d24 = p2p.Install(nodes.Get(2), nodes.Get(4));
        NetDeviceContainer d03 = p2p.Install(nodes.Get(0), nodes.Get(3));
        NetDeviceContainer d34 = p2p.Install(nodes.Get(3), nodes.Get(4));
        NetDeviceContainer d45 = p2p.Install(nodes.Get(4), nodes.Get(5));

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.71.1.0", "255.255.255.0");
        Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
        ipv4.SetBase("10.71.2.0", "255.255.255.0");
        Ipv4InterfaceContainer if14 = ipv4.Assign(d14);
        ipv4.SetBase("10.71.3.0", "255.255.255.0");
        Ipv4InterfaceContainer if02 = ipv4.Assign(d02);
        ipv4.SetBase("10.71.4.0", "255.255.255.0");
        Ipv4InterfaceContainer if24 = ipv4.Assign(d24);
        ipv4.SetBase("10.71.5.0", "255.255.255.0");
        Ipv4InterfaceContainer if03 = ipv4.Assign(d03);
        ipv4.SetBase("10.71.6.0", "255.255.255.0");
        Ipv4InterfaceContainer if34 = ipv4.Assign(d34);
        ipv4.SetBase("10.71.7.0", "255.255.255.0");
        Ipv4InterfaceContainer if45 = ipv4.Assign(d45);

        const uint32_t srcNodeId = nodes.Get(0)->GetId();
        const uint32_t n1NodeId = nodes.Get(1)->GetId();
        const uint32_t n2NodeId = nodes.Get(2)->GetId();
        const uint32_t n3NodeId = nodes.Get(3)->GetId();
        const uint32_t mergeNodeId = nodes.Get(4)->GetId();
        const uint32_t dstNodeId = nodes.Get(5)->GetId();
        const Ipv4Address receiverAddress = if45.GetAddress(1);

        Ipv4StaticRoutingHelper staticRoutingHelper;
        std::vector<Ptr<OspfApp>> ospfApps(nodes.GetN());

        for (uint32_t i = 0; i < nodes.GetN(); ++i)
        {
            Ptr<Ipv4> nodeIpv4 = nodes.Get(i)->GetObject<Ipv4>();
            NS_TEST_ASSERT_MSG_NE(nodeIpv4, nullptr, "Missing IPv4 stack on node");
            Ptr<Ipv4StaticRouting> staticRouting = staticRoutingHelper.GetStaticRouting(nodeIpv4);
            NS_TEST_ASSERT_MSG_NE(staticRouting, nullptr, "Missing static routing table");

            if (i == 0)
            {
                staticRouting->AddHostRouteTo(receiverAddress,
                                              if01.GetAddress(1),
                                              d01.Get(0)->GetIfIndex(),
                                              10);
                staticRouting->AddHostRouteTo(receiverAddress,
                                              if02.GetAddress(1),
                                              d02.Get(0)->GetIfIndex(),
                                              20);
                staticRouting->AddHostRouteTo(receiverAddress,
                                              if03.GetAddress(1),
                                              d03.Get(0)->GetIfIndex(),
                                              30);
            }
            else if (i == 1)
            {
                staticRouting->AddHostRouteTo(receiverAddress,
                                              if14.GetAddress(1),
                                              d14.Get(0)->GetIfIndex(),
                                              10);
            }
            else if (i == 2)
            {
                staticRouting->AddHostRouteTo(receiverAddress,
                                              if24.GetAddress(1),
                                              d24.Get(0)->GetIfIndex(),
                                              10);
            }
            else if (i == 3)
            {
                staticRouting->AddHostRouteTo(receiverAddress,
                                              if34.GetAddress(1),
                                              d34.Get(0)->GetIfIndex(),
                                              10);
            }
            else if (i == 4)
            {
                staticRouting->AddHostRouteTo(receiverAddress, d45.Get(0)->GetIfIndex(), 10);
            }

            Ptr<OspfApp> ospf = CreateObject<OspfApp>();
            ospf->SetRouting(staticRouting);
            nodes.Get(i)->AddApplication(ospf);
            ospfApps[i] = ospf;
        }

        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(nodes.Get(0));
        provider->SetOspfApp(ospfApps[0]);

        const bool ok = provider->BuildMrPaths(srcNodeId, dstNodeId, 3);
        NS_TEST_ASSERT_MSG_EQ(ok, true, "Expected to build pathId=1/2/3");
        if (!ok)
        {
            return;
        }

        NS_TEST_ASSERT_MSG_EQ(provider->HasMrPath(srcNodeId, dstNodeId, 1), true, "Missing pathId=1");
        NS_TEST_ASSERT_MSG_EQ(provider->HasMrPath(srcNodeId, dstNodeId, 2), true, "Missing pathId=2");
        NS_TEST_ASSERT_MSG_EQ(provider->HasMrPath(srcNodeId, dstNodeId, 3), true, "Missing pathId=3");

        const auto path1 = provider->GetMrPathNodes(srcNodeId, dstNodeId, 1);
        const auto path2 = provider->GetMrPathNodes(srcNodeId, dstNodeId, 2);
        const auto path3 = provider->GetMrPathNodes(srcNodeId, dstNodeId, 3);

        auto toEdgeSequence = [](const std::vector<uint32_t>& nodesInPath) {
            std::vector<std::pair<uint32_t, uint32_t>> edges;
            if (nodesInPath.size() < 2)
            {
                return edges;
            }
            edges.reserve(nodesInPath.size() - 1);
            for (size_t i = 0; i + 1 < nodesInPath.size(); ++i)
            {
                const uint32_t a = std::min(nodesInPath[i], nodesInPath[i + 1]);
                const uint32_t b = std::max(nodesInPath[i], nodesInPath[i + 1]);
                edges.emplace_back(a, b);
            }
            return edges;
        };

        const auto path1Edges = toEdgeSequence(path1);
        const auto path2Edges = toEdgeSequence(path2);
        const auto path3Edges = toEdgeSequence(path3);
        const bool path2EdgesEqualPath1 = (path2Edges == path1Edges);
        const bool path3EdgesEqualPath1 = (path3Edges == path1Edges);
        const bool path3EdgesEqualPath2 = (path3Edges == path2Edges);
        NS_TEST_ASSERT_MSG_EQ(path2EdgesEqualPath1,
                              false,
                              "pathId=2 edge sequence should differ from pathId=1");
        NS_TEST_ASSERT_MSG_EQ(path3EdgesEqualPath1,
                              false,
                              "pathId=3 edge sequence should differ from pathId=1");
        NS_TEST_ASSERT_MSG_EQ(path3EdgesEqualPath2,
                              false,
                              "pathId=3 edge sequence should differ from pathId=2");

        const bool path1UsesMerge = std::find(path1.begin(), path1.end(), mergeNodeId) != path1.end();
        const bool path2UsesMerge = std::find(path2.begin(), path2.end(), mergeNodeId) != path2.end();
        const bool path3UsesMerge = std::find(path3.begin(), path3.end(), mergeNodeId) != path3.end();
        NS_TEST_ASSERT_MSG_EQ(path1UsesMerge, true, "pathId=1 should pass through merge node");
        NS_TEST_ASSERT_MSG_EQ(path2UsesMerge, true, "pathId=2 should allow shared merge node");
        NS_TEST_ASSERT_MSG_EQ(path3UsesMerge, true, "pathId=3 should allow shared merge node");

        NS_TEST_ASSERT_MSG_EQ(path1.size(), 4u, "pathId=1 hop count mismatch");
        NS_TEST_ASSERT_MSG_EQ(path2.size(), 4u, "pathId=2 hop count mismatch");
        NS_TEST_ASSERT_MSG_EQ(path3.size(), 4u, "pathId=3 hop count mismatch");
        NS_TEST_ASSERT_MSG_EQ(path1.front(), srcNodeId, "pathId=1 src mismatch");
        NS_TEST_ASSERT_MSG_EQ(path2.front(), srcNodeId, "pathId=2 src mismatch");
        NS_TEST_ASSERT_MSG_EQ(path3.front(), srcNodeId, "pathId=3 src mismatch");
        NS_TEST_ASSERT_MSG_EQ(path1.back(), dstNodeId, "pathId=1 dst mismatch");
        NS_TEST_ASSERT_MSG_EQ(path2.back(), dstNodeId, "pathId=2 dst mismatch");
        NS_TEST_ASSERT_MSG_EQ(path3.back(), dstNodeId, "pathId=3 dst mismatch");

        std::set<uint32_t> firstHops = {path1[1], path2[1], path3[1]};
        NS_TEST_ASSERT_MSG_EQ(firstHops.size(),
                              3u,
                              "pathId=1/2/3 should use different first-hop edges before merge");

        std::map<std::pair<uint32_t, uint32_t>, Ipv4Address> expected;
        expected[{srcNodeId, n1NodeId}] = if01.GetAddress(1);
        expected[{n1NodeId, srcNodeId}] = if01.GetAddress(0);
        expected[{n1NodeId, mergeNodeId}] = if14.GetAddress(1);
        expected[{mergeNodeId, n1NodeId}] = if14.GetAddress(0);
        expected[{srcNodeId, n2NodeId}] = if02.GetAddress(1);
        expected[{n2NodeId, srcNodeId}] = if02.GetAddress(0);
        expected[{n2NodeId, mergeNodeId}] = if24.GetAddress(1);
        expected[{mergeNodeId, n2NodeId}] = if24.GetAddress(0);
        expected[{srcNodeId, n3NodeId}] = if03.GetAddress(1);
        expected[{n3NodeId, srcNodeId}] = if03.GetAddress(0);
        expected[{n3NodeId, mergeNodeId}] = if34.GetAddress(1);
        expected[{mergeNodeId, n3NodeId}] = if34.GetAddress(0);
        expected[{mergeNodeId, dstNodeId}] = if45.GetAddress(1);
        expected[{dstNodeId, mergeNodeId}] = if45.GetAddress(0);

        auto validateEntries = [&](const std::vector<OspfRsvpRouteProvider::MrPathEntry>& entries,
                                   const std::vector<uint32_t>& pathNodes,
                                   const char* tag) {
            NS_TEST_ASSERT_MSG_EQ(entries.empty(), false, std::string(tag) + " entries should not be empty");
            if (entries.empty())
            {
                return;
            }
            const uint32_t expectedCost = static_cast<uint32_t>(pathNodes.size() - 1);
            for (const auto& entry : entries)
            {
                const bool isAnyAddress = (entry.nextHopAddress == Ipv4Address::GetAny());
                NS_TEST_ASSERT_MSG_EQ(isAnyAddress,
                                      false,
                                      std::string(tag) + " nextHopAddress should not be 0.0.0.0");
                const auto it =
                    expected.find(std::make_pair(entry.currentNodeId, entry.nextHopNodeId));
                const bool edgeFound = (it != expected.end());
                NS_TEST_ASSERT_MSG_EQ(edgeFound, true, std::string(tag) + " edge should exist");
                if (!edgeFound)
                {
                    continue;
                }
                NS_TEST_ASSERT_MSG_EQ(entry.nextHopAddress,
                                      it->second,
                                      std::string(tag) +
                                          " nextHopAddress must be peer interface on current link");
                NS_TEST_ASSERT_MSG_EQ(entry.cost, expectedCost, std::string(tag) + " cost mismatch");
            }
        };

        validateEntries(provider->GetMrPathEntries(srcNodeId, dstNodeId, 2), path2, "pathId=2");
        validateEntries(provider->GetMrPathEntries(srcNodeId, dstNodeId, 3), path3, "pathId=3");
    }
};

TestCase*
CreateRsvpOspfMrAlternatePathsExportTestCase()
{
    return new RsvpOspfMrAlternatePathsExportTestCase();
}

class RsvpOspfMrAlternatePathFailureTestCase : public TestCase
{
  public:
    RsvpOspfMrAlternatePathFailureTestCase()
        : TestCase("OspfRsvpRouteProvider should fail alternate MR path build when topology has no distinct path")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(3);

        PointToPointHelper p2p;
        p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer d01 = p2p.Install(nodes.Get(0), nodes.Get(1));
        NetDeviceContainer d12 = p2p.Install(nodes.Get(1), nodes.Get(2));

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.72.1.0", "255.255.255.0");
        Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
        ipv4.SetBase("10.72.2.0", "255.255.255.0");
        Ipv4InterfaceContainer if12 = ipv4.Assign(d12);

        const uint32_t srcNodeId = nodes.Get(0)->GetId();
        const uint32_t dstNodeId = nodes.Get(2)->GetId();
        const Ipv4Address receiverAddress = if12.GetAddress(1);

        Ipv4StaticRoutingHelper staticRoutingHelper;
        std::vector<Ptr<OspfApp>> ospfApps(nodes.GetN());

        for (uint32_t i = 0; i < nodes.GetN(); ++i)
        {
            Ptr<Ipv4> nodeIpv4 = nodes.Get(i)->GetObject<Ipv4>();
            NS_TEST_ASSERT_MSG_NE(nodeIpv4, nullptr, "Missing IPv4 stack on node");
            Ptr<Ipv4StaticRouting> staticRouting = staticRoutingHelper.GetStaticRouting(nodeIpv4);
            NS_TEST_ASSERT_MSG_NE(staticRouting, nullptr, "Missing static routing table");

            if (i == 0)
            {
                staticRouting->AddHostRouteTo(receiverAddress,
                                              if01.GetAddress(1),
                                              d01.Get(0)->GetIfIndex(),
                                              10);
            }
            else if (i == 1)
            {
                staticRouting->AddHostRouteTo(receiverAddress, d12.Get(0)->GetIfIndex(), 10);
            }

            Ptr<OspfApp> ospf = CreateObject<OspfApp>();
            ospf->SetRouting(staticRouting);
            nodes.Get(i)->AddApplication(ospf);
            ospfApps[i] = ospf;
        }

        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(nodes.Get(0));
        provider->SetOspfApp(ospfApps[0]);

        NS_TEST_ASSERT_MSG_EQ(provider->BuildPrimaryMrPath(srcNodeId, dstNodeId),
                              true,
                              "Primary path should be buildable");
        NS_TEST_ASSERT_MSG_EQ(provider->BuildMrPath(srcNodeId, dstNodeId, 2),
                              false,
                              "pathId=2 should fail when no distinct alternate path exists");
        NS_TEST_ASSERT_MSG_EQ(provider->BuildMrPath(srcNodeId, dstNodeId, 3),
                              false,
                              "pathId=3 should fail when pathId=2 is unavailable");

        NS_TEST_ASSERT_MSG_EQ(provider->HasMrPath(srcNodeId, dstNodeId, 1), true, "pathId=1 missing");
        NS_TEST_ASSERT_MSG_EQ(provider->HasMrPath(srcNodeId, dstNodeId, 2),
                              false,
                              "pathId=2 should not exist");
        NS_TEST_ASSERT_MSG_EQ(provider->HasMrPath(srcNodeId, dstNodeId, 3),
                              false,
                              "pathId=3 should not exist");

        NS_TEST_ASSERT_MSG_EQ(provider->BuildMrPaths(srcNodeId, dstNodeId, 3),
                              false,
                              "BuildMrPaths(maxPaths=3) should fail when alternates are insufficient");
    }
};

TestCase*
CreateRsvpOspfMrAlternatePathFailureTestCase()
{
    return new RsvpOspfMrAlternatePathFailureTestCase();
}

class RsvpOspfMrPathInstallerSuccessTestCase : public TestCase
{
  public:
    RsvpOspfMrPathInstallerSuccessTestCase()
        : TestCase("MR path installer should install pathId=1,2,3 entries into forwarders")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(5);

        PointToPointHelper p2p;
        p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer d01 = p2p.Install(nodes.Get(0), nodes.Get(1));
        NetDeviceContainer d14 = p2p.Install(nodes.Get(1), nodes.Get(4));
        NetDeviceContainer d02 = p2p.Install(nodes.Get(0), nodes.Get(2));
        NetDeviceContainer d24 = p2p.Install(nodes.Get(2), nodes.Get(4));
        NetDeviceContainer d03 = p2p.Install(nodes.Get(0), nodes.Get(3));
        NetDeviceContainer d34 = p2p.Install(nodes.Get(3), nodes.Get(4));

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.73.1.0", "255.255.255.0");
        Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
        ipv4.SetBase("10.73.2.0", "255.255.255.0");
        Ipv4InterfaceContainer if14 = ipv4.Assign(d14);
        ipv4.SetBase("10.73.3.0", "255.255.255.0");
        Ipv4InterfaceContainer if02 = ipv4.Assign(d02);
        ipv4.SetBase("10.73.4.0", "255.255.255.0");
        Ipv4InterfaceContainer if24 = ipv4.Assign(d24);
        ipv4.SetBase("10.73.5.0", "255.255.255.0");
        Ipv4InterfaceContainer if03 = ipv4.Assign(d03);
        ipv4.SetBase("10.73.6.0", "255.255.255.0");
        Ipv4InterfaceContainer if34 = ipv4.Assign(d34);
        (void)if24;
        (void)if34;

        const uint32_t srcNodeId = nodes.Get(0)->GetId();
        const uint32_t dstNodeId = nodes.Get(4)->GetId();
        const uint32_t baseSessionId = 1;
        const uint32_t mrGroupId = 1;
        const Ipv4Address receiverAddress = if14.GetAddress(1);

        Ipv4StaticRoutingHelper staticRoutingHelper;
        std::vector<Ptr<OspfApp>> ospfApps(nodes.GetN());
        std::map<uint32_t, Ptr<RsvpQosForwarder>> forwarders;

        for (uint32_t i = 0; i < nodes.GetN(); ++i)
        {
            Ptr<Ipv4> nodeIpv4 = nodes.Get(i)->GetObject<Ipv4>();
            NS_TEST_ASSERT_MSG_NE(nodeIpv4, nullptr, "Missing IPv4 stack on node");
            Ptr<Ipv4StaticRouting> staticRouting = staticRoutingHelper.GetStaticRouting(nodeIpv4);
            NS_TEST_ASSERT_MSG_NE(staticRouting, nullptr, "Missing static routing table");

            if (i == 0)
            {
                staticRouting->AddHostRouteTo(receiverAddress,
                                              if01.GetAddress(1),
                                              d01.Get(0)->GetIfIndex(),
                                              10);
                staticRouting->AddHostRouteTo(receiverAddress,
                                              if02.GetAddress(1),
                                              d02.Get(0)->GetIfIndex(),
                                              20);
                staticRouting->AddHostRouteTo(receiverAddress,
                                              if03.GetAddress(1),
                                              d03.Get(0)->GetIfIndex(),
                                              30);
            }
            else if (i == 1)
            {
                staticRouting->AddHostRouteTo(receiverAddress, d14.Get(0)->GetIfIndex(), 10);
            }
            else if (i == 2)
            {
                staticRouting->AddHostRouteTo(receiverAddress, d24.Get(0)->GetIfIndex(), 10);
            }
            else if (i == 3)
            {
                staticRouting->AddHostRouteTo(receiverAddress, d34.Get(0)->GetIfIndex(), 10);
            }

            Ptr<OspfApp> ospf = CreateObject<OspfApp>();
            ospf->SetRouting(staticRouting);
            nodes.Get(i)->AddApplication(ospf);
            ospfApps[i] = ospf;

            Ptr<RsvpQosForwarder> fwd = CreateObject<RsvpQosForwarder>();
            nodes.Get(i)->AddApplication(fwd);
            forwarders[nodes.Get(i)->GetId()] = fwd;
        }

        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(nodes.Get(0));
        provider->SetOspfApp(ospfApps[0]);

        NS_TEST_ASSERT_MSG_EQ(provider->BuildMrPaths(srcNodeId, dstNodeId, 3),
                              true,
                              "BuildMrPaths should succeed");
        NS_TEST_ASSERT_MSG_EQ(provider->HasMrPath(srcNodeId, dstNodeId, 1), true, "missing pathId=1");
        NS_TEST_ASSERT_MSG_EQ(provider->HasMrPath(srcNodeId, dstNodeId, 2), true, "missing pathId=2");
        NS_TEST_ASSERT_MSG_EQ(provider->HasMrPath(srcNodeId, dstNodeId, 3), true, "missing pathId=3");

        const MrPathInstallResult install = InstallMrPathTableToForwarders(provider,
                                                                            srcNodeId,
                                                                            dstNodeId,
                                                                            baseSessionId,
                                                                            mrGroupId,
                                                                            3,
                                                                            true);
        NS_TEST_ASSERT_MSG_EQ(install.success, true, "installer should succeed in strict mode");
        NS_TEST_ASSERT_MSG_EQ(install.installedPathCount, 3u, "installed path count mismatch");
        NS_TEST_ASSERT_MSG_EQ(install.installedPathIds.size(), 3u, "installed path ids mismatch");

        NS_TEST_ASSERT_MSG_EQ(install.childSessionIdByPathId.at(1), 101u, "pathId=1 child session mismatch");
        NS_TEST_ASSERT_MSG_EQ(install.childSessionIdByPathId.at(2), 102u, "pathId=2 child session mismatch");
        NS_TEST_ASSERT_MSG_EQ(install.childSessionIdByPathId.at(3), 103u, "pathId=3 child session mismatch");

        for (uint32_t pathId = 1; pathId <= 3; ++pathId)
        {
            const uint32_t childSessionId = install.childSessionIdByPathId.at(pathId);
            const auto entries = provider->GetMrPathEntries(srcNodeId, dstNodeId, pathId);
            NS_TEST_ASSERT_MSG_EQ(entries.empty(), false, "entries should exist for installed path");
            for (const auto& entry : entries)
            {
                auto fit = forwarders.find(entry.currentNodeId);
                const bool hasForwarder = (fit != forwarders.end());
                NS_TEST_ASSERT_MSG_EQ(hasForwarder,
                                      true,
                                      "forwarder should exist on current node");
                if (fit == forwarders.end())
                {
                    continue;
                }
                Ptr<RsvpQosForwarder> fwd = fit->second;
                Ipv4Address installedNextHop = Ipv4Address::GetAny();
                NS_TEST_ASSERT_MSG_EQ(fwd->LookupMrPathNextHop(mrGroupId, pathId, installedNextHop),
                                      true,
                                      "LookupMrPathNextHop should succeed after install");
                NS_TEST_ASSERT_MSG_EQ(installedNextHop,
                                      entry.nextHopAddress,
                                      "Installed nextHop should match MrPathEntry");
                NS_TEST_ASSERT_MSG_EQ(fwd->IsProtectedSession(childSessionId),
                                      true,
                                      "child session should be protected");
                NS_TEST_ASSERT_MSG_EQ(fwd->HasSessionReceiver(childSessionId),
                                      true,
                                      "child session should have receiver mapping");
            }
        }
    }
};

TestCase*
CreateRsvpOspfMrPathInstallerSuccessTestCase()
{
    return new RsvpOspfMrPathInstallerSuccessTestCase();
}

class RsvpOspfMrPathInstallerStrictAndDegradedTestCase : public TestCase
{
  public:
    RsvpOspfMrPathInstallerStrictAndDegradedTestCase()
        : TestCase("MR path installer should fail strict mode and allow degraded mode when paths are insufficient")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(3);

        PointToPointHelper p2p;
        p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer d01 = p2p.Install(nodes.Get(0), nodes.Get(1));
        NetDeviceContainer d12 = p2p.Install(nodes.Get(1), nodes.Get(2));

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.74.1.0", "255.255.255.0");
        Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
        ipv4.SetBase("10.74.2.0", "255.255.255.0");
        Ipv4InterfaceContainer if12 = ipv4.Assign(d12);

        const uint32_t srcNodeId = nodes.Get(0)->GetId();
        const uint32_t midNodeId = nodes.Get(1)->GetId();
        const uint32_t dstNodeId = nodes.Get(2)->GetId();
        const uint32_t baseSessionId = 1;
        const uint32_t mrGroupId = 9;
        const Ipv4Address receiverAddress = if12.GetAddress(1);

        Ipv4StaticRoutingHelper staticRoutingHelper;
        std::vector<Ptr<OspfApp>> ospfApps(nodes.GetN());
        std::map<uint32_t, Ptr<RsvpQosForwarder>> forwarders;

        for (uint32_t i = 0; i < nodes.GetN(); ++i)
        {
            Ptr<Ipv4> nodeIpv4 = nodes.Get(i)->GetObject<Ipv4>();
            NS_TEST_ASSERT_MSG_NE(nodeIpv4, nullptr, "Missing IPv4 stack on node");
            Ptr<Ipv4StaticRouting> staticRouting = staticRoutingHelper.GetStaticRouting(nodeIpv4);
            NS_TEST_ASSERT_MSG_NE(staticRouting, nullptr, "Missing static routing table");

            if (i == 0)
            {
                staticRouting->AddHostRouteTo(receiverAddress,
                                              if01.GetAddress(1),
                                              d01.Get(0)->GetIfIndex(),
                                              10);
            }
            else if (i == 1)
            {
                staticRouting->AddHostRouteTo(receiverAddress, d12.Get(0)->GetIfIndex(), 10);
            }

            Ptr<OspfApp> ospf = CreateObject<OspfApp>();
            ospf->SetRouting(staticRouting);
            nodes.Get(i)->AddApplication(ospf);
            ospfApps[i] = ospf;

            if (i < 2)
            {
                Ptr<RsvpQosForwarder> fwd = CreateObject<RsvpQosForwarder>();
                nodes.Get(i)->AddApplication(fwd);
                forwarders[nodes.Get(i)->GetId()] = fwd;
            }
        }

        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(nodes.Get(0));
        provider->SetOspfApp(ospfApps[0]);
        NS_TEST_ASSERT_MSG_EQ(provider->BuildPrimaryMrPath(srcNodeId, dstNodeId),
                              true,
                              "primary path should exist");

        const MrPathInstallResult strictInstall = InstallMrPathTableToForwarders(provider,
                                                                                  srcNodeId,
                                                                                  dstNodeId,
                                                                                  baseSessionId,
                                                                                  mrGroupId,
                                                                                  3,
                                                                                  true);
        NS_TEST_ASSERT_MSG_EQ(strictInstall.success, false, "strict install should fail");
        NS_TEST_ASSERT_MSG_EQ(strictInstall.installedPathCount, 0u, "strict install must avoid partial install");

        Ipv4Address nh = Ipv4Address::GetAny();
        NS_TEST_ASSERT_MSG_EQ(forwarders[srcNodeId]->LookupMrPathNextHop(mrGroupId, 1, nh),
                              false,
                              "strict failure should not leave mr mapping");
        NS_TEST_ASSERT_MSG_EQ(forwarders[srcNodeId]->IsProtectedSession(101),
                              false,
                              "strict failure should not mark child session protected");

        const MrPathInstallResult degradedInstall = InstallMrPathTableToForwarders(provider,
                                                                                    srcNodeId,
                                                                                    dstNodeId,
                                                                                    baseSessionId,
                                                                                    mrGroupId,
                                                                                    3,
                                                                                    false);
        NS_TEST_ASSERT_MSG_EQ(degradedInstall.success, true, "degraded install should succeed");
        NS_TEST_ASSERT_MSG_EQ(degradedInstall.installedPathCount, 1u, "degraded install should keep one path");
        NS_TEST_ASSERT_MSG_EQ(degradedInstall.installedPathIds.front(), 1u, "only pathId=1 should be installed");
        NS_TEST_ASSERT_MSG_EQ(degradedInstall.childSessionIdByPathId.at(1),
                              101u,
                              "child session for pathId=1 mismatch");

        const auto primaryEntries = provider->GetMrPathEntries(srcNodeId, dstNodeId, 1);
        NS_TEST_ASSERT_MSG_EQ(primaryEntries.size(), 2u, "primary path should contain two hops");
        for (const auto& entry : primaryEntries)
        {
            auto fit = forwarders.find(entry.currentNodeId);
            const bool hasForwarder = (fit != forwarders.end());
            NS_TEST_ASSERT_MSG_EQ(hasForwarder, true, "forwarder should exist on path node");
            if (fit == forwarders.end())
            {
                continue;
            }

            Ipv4Address installedNextHop = Ipv4Address::GetAny();
            NS_TEST_ASSERT_MSG_EQ(fit->second->LookupMrPathNextHop(mrGroupId, 1, installedNextHop),
                                  true,
                                  "pathId=1 mapping should be installed");
            NS_TEST_ASSERT_MSG_EQ(installedNextHop,
                                  entry.nextHopAddress,
                                  "installed nextHop mismatch for pathId=1");
            NS_TEST_ASSERT_MSG_EQ(fit->second->IsProtectedSession(101),
                                  true,
                                  "child session 101 should be protected");
            NS_TEST_ASSERT_MSG_EQ(fit->second->HasSessionReceiver(101),
                                  true,
                                  "child session 101 should have receiver mapping");
        }

        (void)midNodeId;
    }
};

TestCase*
CreateRsvpOspfMrPathInstallerStrictAndDegradedTestCase()
{
    return new RsvpOspfMrPathInstallerStrictAndDegradedTestCase();
}

class RsvpSenderPathUsesRouteProviderTestCase : public TestCase
{
  public:
    RsvpSenderPathUsesRouteProviderTestCase()
        : TestCase("Sender PATH should prefer RsvpRouteProvider nextHop over downstream address")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(3);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> router = nodes.Get(1);
        Ptr<Node> receiver = nodes.Get(2);

        PointToPointHelper p2p;
        p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer d01 = p2p.Install(sender, router);
        NetDeviceContainer d12 = p2p.Install(router, receiver);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.20.1.0", "255.255.255.0");
        Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
        ipv4.SetBase("10.20.2.0", "255.255.255.0");
        Ipv4InterfaceContainer if12 = ipv4.Assign(d12);

        const uint32_t sessionId = 77;
        const Ipv4Address receiverAddress = if12.GetAddress(1);
        const Ipv4Address routerAddress = if01.GetAddress(1);
        const Ipv4Address senderAddress = if01.GetAddress(0);

        Ptr<StaticRsvpRouteProvider> provider = CreateObject<StaticRsvpRouteProvider>();
        provider->AddRoute(receiverAddress, routerAddress, senderAddress, 1, 1);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::SENDER);
        senderApp->SetSessionId(sessionId);
        senderApp->SetDownstreamAddress(Ipv4Address("203.0.113.1")); // Deliberately unreachable fallback.
        senderApp->SetReceiverAddress(receiverAddress);
        senderApp->SetRouteProvider(provider);
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.1));
        senderApp->SetStopTime(Seconds(4.0));

        Ptr<RsvpApp> routerApp = CreateObject<RsvpApp>();
        routerApp->SetRole(RsvpApp::ROUTER);
        routerApp->SetSessionId(sessionId);
        routerApp->SetUpstreamAddress(senderAddress);
        routerApp->SetDownstreamAddress(receiverAddress);
        routerApp->SetTotalCapacity(5);
        router->AddApplication(routerApp);
        routerApp->SetStartTime(Seconds(0.0));
        routerApp->SetStopTime(Seconds(4.0));

        Ptr<RsvpApp> receiverApp = CreateObject<RsvpApp>();
        receiverApp->SetRole(RsvpApp::RECEIVER);
        receiverApp->SetSessionId(sessionId);
        receiverApp->SetUpstreamAddress(if12.GetAddress(0));
        receiverApp->SetRequestedBandwidth(3);
        receiver->AddApplication(receiverApp);
        receiverApp->SetStartTime(Seconds(0.0));
        receiverApp->SetStopTime(Seconds(4.0));

        Simulator::Stop(Seconds(4.2));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(routerApp->HasPathState(sessionId),
                              true,
                              "Router should receive PATH via route provider nextHop");
        NS_TEST_ASSERT_MSG_EQ(senderApp->HasEstablishedReservation(sessionId),
                              true,
                              "Reservation should be established when provider supplies valid nextHop");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpSenderPathUsesRouteProviderTestCase()
{
    return new RsvpSenderPathUsesRouteProviderTestCase();
}

class RsvpIntermediatePathForwardUsesRouteProviderTestCase : public TestCase
{
  public:
    RsvpIntermediatePathForwardUsesRouteProviderTestCase()
        : TestCase("Intermediate routers should forward PATH using RsvpRouteProvider nextHop")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(4);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> r1 = nodes.Get(1);
        Ptr<Node> r2 = nodes.Get(2);
        Ptr<Node> receiver = nodes.Get(3);

        PointToPointHelper p2p;
        p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer d01 = p2p.Install(sender, r1);
        NetDeviceContainer d12 = p2p.Install(r1, r2);
        NetDeviceContainer d23 = p2p.Install(r2, receiver);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.31.1.0", "255.255.255.0");
        Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
        ipv4.SetBase("10.31.2.0", "255.255.255.0");
        Ipv4InterfaceContainer if12 = ipv4.Assign(d12);
        ipv4.SetBase("10.31.3.0", "255.255.255.0");
        Ipv4InterfaceContainer if23 = ipv4.Assign(d23);

        const uint32_t sessionId = 88;
        const Ipv4Address receiverAddress = if23.GetAddress(1);

        Ptr<StaticRsvpRouteProvider> senderProvider = CreateObject<StaticRsvpRouteProvider>();
        senderProvider->AddRoute(receiverAddress, if01.GetAddress(1), if01.GetAddress(0), 1, 1);
        Ptr<StaticRsvpRouteProvider> r1Provider = CreateObject<StaticRsvpRouteProvider>();
        r1Provider->AddRoute(receiverAddress, if12.GetAddress(1), if12.GetAddress(0), 2, 1);
        Ptr<StaticRsvpRouteProvider> r2Provider = CreateObject<StaticRsvpRouteProvider>();
        r2Provider->AddRoute(receiverAddress, if23.GetAddress(1), if23.GetAddress(0), 2, 1);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::SENDER);
        senderApp->SetSessionId(sessionId);
        senderApp->SetReceiverAddress(receiverAddress);
        senderApp->SetDownstreamAddress(Ipv4Address("203.0.113.10"));
        senderApp->SetRouteProvider(senderProvider);
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.1));
        senderApp->SetStopTime(Seconds(5.0));

        Ptr<RsvpApp> r1App = CreateObject<RsvpApp>();
        r1App->SetRole(RsvpApp::ROUTER);
        r1App->SetSessionId(sessionId);
        r1App->SetUpstreamAddress(if01.GetAddress(0));
        r1App->SetDownstreamAddress(Ipv4Address("203.0.113.11"));
        r1App->SetTotalCapacity(5);
        r1App->SetRouteProvider(r1Provider);
        r1->AddApplication(r1App);
        r1App->SetStartTime(Seconds(0.0));
        r1App->SetStopTime(Seconds(5.0));

        Ptr<RsvpApp> r2App = CreateObject<RsvpApp>();
        r2App->SetRole(RsvpApp::ROUTER);
        r2App->SetSessionId(sessionId);
        r2App->SetUpstreamAddress(if12.GetAddress(0));
        r2App->SetDownstreamAddress(Ipv4Address("203.0.113.12"));
        r2App->SetTotalCapacity(5);
        r2App->SetRouteProvider(r2Provider);
        r2->AddApplication(r2App);
        r2App->SetStartTime(Seconds(0.0));
        r2App->SetStopTime(Seconds(5.0));

        Ptr<RsvpApp> receiverApp = CreateObject<RsvpApp>();
        receiverApp->SetRole(RsvpApp::RECEIVER);
        receiverApp->SetSessionId(sessionId);
        receiverApp->SetUpstreamAddress(if23.GetAddress(0));
        receiverApp->SetRequestedBandwidth(3);
        receiver->AddApplication(receiverApp);
        receiverApp->SetStartTime(Seconds(0.0));
        receiverApp->SetStopTime(Seconds(5.0));

        Simulator::Stop(Seconds(5.2));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(r1App->HasPathState(sessionId), true, "R1 should observe PATH");
        NS_TEST_ASSERT_MSG_EQ(r2App->HasPathState(sessionId), true, "R2 should observe PATH");
        NS_TEST_ASSERT_MSG_EQ(receiverApp->HasPathState(sessionId),
                              true,
                              "Receiver should observe PATH when intermediate forwarding uses provider");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpIntermediatePathForwardUsesRouteProviderTestCase()
{
    return new RsvpIntermediatePathForwardUsesRouteProviderTestCase();
}

class RsvpResvReturnsUsingPathStatePreviousHopTestCase : public TestCase
{
  public:
    RsvpResvReturnsUsingPathStatePreviousHopTestCase()
        : TestCase("RESV should return hop-by-hop using PathState.previousHop")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(4);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> r1 = nodes.Get(1);
        Ptr<Node> r2 = nodes.Get(2);
        Ptr<Node> receiver = nodes.Get(3);

        PointToPointHelper p2p;
        p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer d01 = p2p.Install(sender, r1);
        NetDeviceContainer d12 = p2p.Install(r1, r2);
        NetDeviceContainer d23 = p2p.Install(r2, receiver);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.32.1.0", "255.255.255.0");
        Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
        ipv4.SetBase("10.32.2.0", "255.255.255.0");
        Ipv4InterfaceContainer if12 = ipv4.Assign(d12);
        ipv4.SetBase("10.32.3.0", "255.255.255.0");
        Ipv4InterfaceContainer if23 = ipv4.Assign(d23);

        const uint32_t sessionId = 99;
        const Ipv4Address receiverAddress = if23.GetAddress(1);

        Ptr<StaticRsvpRouteProvider> senderProvider = CreateObject<StaticRsvpRouteProvider>();
        senderProvider->AddRoute(receiverAddress, if01.GetAddress(1), if01.GetAddress(0), 1, 1);
        Ptr<StaticRsvpRouteProvider> r1Provider = CreateObject<StaticRsvpRouteProvider>();
        r1Provider->AddRoute(receiverAddress, if12.GetAddress(1), if12.GetAddress(0), 2, 1);
        Ptr<StaticRsvpRouteProvider> r2Provider = CreateObject<StaticRsvpRouteProvider>();
        r2Provider->AddRoute(receiverAddress, if23.GetAddress(1), if23.GetAddress(0), 2, 1);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::SENDER);
        senderApp->SetSessionId(sessionId);
        senderApp->SetReceiverAddress(receiverAddress);
        senderApp->SetDownstreamAddress(Ipv4Address("203.0.113.20"));
        senderApp->SetRouteProvider(senderProvider);
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.1));
        senderApp->SetStopTime(Seconds(6.0));

        Ptr<RsvpApp> r1App = CreateObject<RsvpApp>();
        r1App->SetRole(RsvpApp::ROUTER);
        r1App->SetSessionId(sessionId);
        r1App->SetUpstreamAddress(Ipv4Address("203.0.113.21")); // invalid on purpose
        r1App->SetDownstreamAddress(Ipv4Address("203.0.113.22"));
        r1App->SetTotalCapacity(5);
        r1App->SetRouteProvider(r1Provider);
        r1->AddApplication(r1App);
        r1App->SetStartTime(Seconds(0.0));
        r1App->SetStopTime(Seconds(6.0));

        Ptr<RsvpApp> r2App = CreateObject<RsvpApp>();
        r2App->SetRole(RsvpApp::ROUTER);
        r2App->SetSessionId(sessionId);
        r2App->SetUpstreamAddress(Ipv4Address("203.0.113.23")); // invalid on purpose
        r2App->SetDownstreamAddress(Ipv4Address("203.0.113.24"));
        r2App->SetTotalCapacity(5);
        r2App->SetRouteProvider(r2Provider);
        r2->AddApplication(r2App);
        r2App->SetStartTime(Seconds(0.0));
        r2App->SetStopTime(Seconds(6.0));

        Ptr<RsvpApp> receiverApp = CreateObject<RsvpApp>();
        receiverApp->SetRole(RsvpApp::RECEIVER);
        receiverApp->SetSessionId(sessionId);
        receiverApp->SetUpstreamAddress(Ipv4Address("203.0.113.25")); // invalid on purpose
        receiverApp->SetRequestedBandwidth(3);
        receiver->AddApplication(receiverApp);
        receiverApp->SetStartTime(Seconds(0.0));
        receiverApp->SetStopTime(Seconds(6.0));

        Simulator::Stop(Seconds(6.2));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(receiverApp->HasPathState(sessionId),
                              true,
                              "Receiver should have PATH state for reverse RESV");
        NS_TEST_ASSERT_MSG_EQ(senderApp->HasEstablishedReservation(sessionId),
                              true,
                              "Sender should establish reservation via PathState.previousHop reverse RESV");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpResvReturnsUsingPathStatePreviousHopTestCase()
{
    return new RsvpResvReturnsUsingPathStatePreviousHopTestCase();
}

class RsvpPathTearFollowsPathStateNextHopTestCase : public TestCase
{
  public:
    RsvpPathTearFollowsPathStateNextHopTestCase()
        : TestCase("PathTear should forward hop-by-hop using PathState.nextHop")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(4);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> r1 = nodes.Get(1);
        Ptr<Node> r2 = nodes.Get(2);
        Ptr<Node> receiver = nodes.Get(3);

        PointToPointHelper p2p;
        p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer d01 = p2p.Install(sender, r1);
        NetDeviceContainer d12 = p2p.Install(r1, r2);
        NetDeviceContainer d23 = p2p.Install(r2, receiver);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.33.1.0", "255.255.255.0");
        Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
        ipv4.SetBase("10.33.2.0", "255.255.255.0");
        Ipv4InterfaceContainer if12 = ipv4.Assign(d12);
        ipv4.SetBase("10.33.3.0", "255.255.255.0");
        Ipv4InterfaceContainer if23 = ipv4.Assign(d23);

        const uint32_t sessionId = 109;
        const Ipv4Address receiverAddress = if23.GetAddress(1);

        Ptr<StaticRsvpRouteProvider> senderProvider = CreateObject<StaticRsvpRouteProvider>();
        senderProvider->AddRoute(receiverAddress, if01.GetAddress(1), if01.GetAddress(0), 1, 1);
        Ptr<StaticRsvpRouteProvider> r1Provider = CreateObject<StaticRsvpRouteProvider>();
        r1Provider->AddRoute(receiverAddress, if12.GetAddress(1), if12.GetAddress(0), 2, 1);
        Ptr<StaticRsvpRouteProvider> r2Provider = CreateObject<StaticRsvpRouteProvider>();
        r2Provider->AddRoute(receiverAddress, if23.GetAddress(1), if23.GetAddress(0), 2, 1);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::SENDER);
        senderApp->SetSessionId(sessionId);
        senderApp->SetReceiverAddress(receiverAddress);
        senderApp->SetDownstreamAddress(Ipv4Address("203.0.113.40"));
        senderApp->SetRouteProvider(senderProvider);
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.1));
        senderApp->SetStopTime(Seconds(3.5));

        Ptr<RsvpApp> r1App = CreateObject<RsvpApp>();
        r1App->SetRole(RsvpApp::ROUTER);
        r1App->SetSessionId(sessionId);
        r1App->SetUpstreamAddress(Ipv4Address("203.0.113.41"));
        r1App->SetDownstreamAddress(Ipv4Address("203.0.113.42"));
        r1App->SetTotalCapacity(5);
        r1App->SetRouteProvider(r1Provider);
        r1->AddApplication(r1App);
        r1App->SetStartTime(Seconds(0.0));
        r1App->SetStopTime(Seconds(3.5));

        Ptr<RsvpApp> r2App = CreateObject<RsvpApp>();
        r2App->SetRole(RsvpApp::ROUTER);
        r2App->SetSessionId(sessionId);
        r2App->SetUpstreamAddress(Ipv4Address("203.0.113.43"));
        r2App->SetDownstreamAddress(Ipv4Address("203.0.113.44"));
        r2App->SetTotalCapacity(5);
        r2App->SetRouteProvider(r2Provider);
        r2->AddApplication(r2App);
        r2App->SetStartTime(Seconds(0.0));
        r2App->SetStopTime(Seconds(3.5));

        Ptr<RsvpApp> receiverApp = CreateObject<RsvpApp>();
        receiverApp->SetRole(RsvpApp::RECEIVER);
        receiverApp->SetSessionId(sessionId);
        receiverApp->SetUpstreamAddress(Ipv4Address("203.0.113.45"));
        receiverApp->SetRequestedBandwidth(3);
        receiver->AddApplication(receiverApp);
        receiverApp->SetStartTime(Seconds(0.0));
        receiverApp->SetStopTime(Seconds(3.5));

        bool phase1Established = false;
        bool phase2TornDown = false;

        Simulator::Schedule(
            Seconds(1.8),
            [&phase1Established, senderApp, r1App, r2App, receiverApp, sessionId]() {
                phase1Established = senderApp->HasEstablishedReservation(sessionId) &&
                                    r1App->HasPathState(sessionId) &&
                                    r2App->HasPathState(sessionId) &&
                                    receiverApp->HasPathState(sessionId);
            });

        Simulator::Schedule(Seconds(1.9), [senderApp]() { senderApp->SetPathRefreshEnabled(false); });
        Simulator::Schedule(Seconds(2.0), [r1App, r2App]() {
            r1App->SetRouteProvider(nullptr);
            r2App->SetRouteProvider(nullptr);
        });
        Simulator::Schedule(Seconds(2.1), [senderApp]() { senderApp->SendPathTear(); });

        Simulator::Schedule(
            Seconds(2.7),
            [&phase2TornDown, senderApp, r1App, r2App, receiverApp, sessionId]() {
                phase2TornDown = !senderApp->HasEstablishedReservation(sessionId) &&
                                 !r1App->HasPathState(sessionId) && !r2App->HasPathState(sessionId) &&
                                 !receiverApp->HasPathState(sessionId) &&
                                 !r1App->HasResvState(sessionId) && !r2App->HasResvState(sessionId);
            });

        Simulator::Stop(Seconds(3.2));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(phase1Established,
                              true,
                              "Reservation should be established before PathTear");
        NS_TEST_ASSERT_MSG_EQ(
            phase2TornDown,
            true,
            "PathTear should be forwarded hop-by-hop and clear downstream path/reservation state");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpPathTearFollowsPathStateNextHopTestCase()
{
    return new RsvpPathTearFollowsPathStateNextHopTestCase();
}

class RsvpSoftStateTimeoutReleasesMultihopStateTestCase : public TestCase
{
  public:
    RsvpSoftStateTimeoutReleasesMultihopStateTestCase()
        : TestCase("Multihop RSVP state should be released by soft-state timeout without PathTear")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(4);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> r1 = nodes.Get(1);
        Ptr<Node> r2 = nodes.Get(2);
        Ptr<Node> receiver = nodes.Get(3);

        PointToPointHelper p2p;
        p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer d01 = p2p.Install(sender, r1);
        NetDeviceContainer d12 = p2p.Install(r1, r2);
        NetDeviceContainer d23 = p2p.Install(r2, receiver);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.34.1.0", "255.255.255.0");
        Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
        ipv4.SetBase("10.34.2.0", "255.255.255.0");
        Ipv4InterfaceContainer if12 = ipv4.Assign(d12);
        ipv4.SetBase("10.34.3.0", "255.255.255.0");
        Ipv4InterfaceContainer if23 = ipv4.Assign(d23);

        const uint32_t sessionId = 119;
        const Ipv4Address receiverAddress = if23.GetAddress(1);

        Ptr<StaticRsvpRouteProvider> senderProvider = CreateObject<StaticRsvpRouteProvider>();
        senderProvider->AddRoute(receiverAddress, if01.GetAddress(1), if01.GetAddress(0), 1, 1);
        Ptr<StaticRsvpRouteProvider> r1Provider = CreateObject<StaticRsvpRouteProvider>();
        r1Provider->AddRoute(receiverAddress, if12.GetAddress(1), if12.GetAddress(0), 2, 1);
        Ptr<StaticRsvpRouteProvider> r2Provider = CreateObject<StaticRsvpRouteProvider>();
        r2Provider->AddRoute(receiverAddress, if23.GetAddress(1), if23.GetAddress(0), 2, 1);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::SENDER);
        senderApp->SetSessionId(sessionId);
        senderApp->SetReceiverAddress(receiverAddress);
        senderApp->SetDownstreamAddress(Ipv4Address("203.0.113.50"));
        senderApp->SetRouteProvider(senderProvider);
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.1));
        senderApp->SetStopTime(Seconds(7.0));

        Ptr<RsvpApp> r1App = CreateObject<RsvpApp>();
        r1App->SetRole(RsvpApp::ROUTER);
        r1App->SetSessionId(sessionId);
        r1App->SetUpstreamAddress(Ipv4Address("203.0.113.51"));
        r1App->SetDownstreamAddress(Ipv4Address("203.0.113.52"));
        r1App->SetTotalCapacity(5);
        r1App->SetRouteProvider(r1Provider);
        r1->AddApplication(r1App);
        r1App->SetStartTime(Seconds(0.0));
        r1App->SetStopTime(Seconds(7.0));

        Ptr<RsvpApp> r2App = CreateObject<RsvpApp>();
        r2App->SetRole(RsvpApp::ROUTER);
        r2App->SetSessionId(sessionId);
        r2App->SetUpstreamAddress(Ipv4Address("203.0.113.53"));
        r2App->SetDownstreamAddress(Ipv4Address("203.0.113.54"));
        r2App->SetTotalCapacity(5);
        r2App->SetRouteProvider(r2Provider);
        r2->AddApplication(r2App);
        r2App->SetStartTime(Seconds(0.0));
        r2App->SetStopTime(Seconds(7.0));

        Ptr<RsvpApp> receiverApp = CreateObject<RsvpApp>();
        receiverApp->SetRole(RsvpApp::RECEIVER);
        receiverApp->SetSessionId(sessionId);
        receiverApp->SetUpstreamAddress(Ipv4Address("203.0.113.55"));
        receiverApp->SetRequestedBandwidth(3);
        receiver->AddApplication(receiverApp);
        receiverApp->SetStartTime(Seconds(0.0));
        receiverApp->SetStopTime(Seconds(7.0));

        bool phase1Established = false;
        bool phase2TimedOut = false;

        Simulator::Schedule(
            Seconds(1.8),
            [&phase1Established, senderApp, r1App, r2App, receiverApp, sessionId]() {
                phase1Established = senderApp->HasEstablishedReservation(sessionId) &&
                                    r1App->HasPathState(sessionId) &&
                                    r2App->HasPathState(sessionId) &&
                                    receiverApp->HasPathState(sessionId) &&
                                    r1App->HasResvState(sessionId) && r2App->HasResvState(sessionId);
            });

        Simulator::Schedule(Seconds(1.9), [senderApp]() { senderApp->SetPathRefreshEnabled(false); });

        Simulator::Schedule(
            Seconds(5.8),
            [&phase2TimedOut, senderApp, r1App, r2App, receiverApp, sessionId]() {
                phase2TimedOut = !senderApp->HasEstablishedReservation(sessionId) &&
                                 !senderApp->HasResvState(sessionId) &&
                                 !r1App->HasPathState(sessionId) && !r2App->HasPathState(sessionId) &&
                                 !receiverApp->HasPathState(sessionId) &&
                                 !r1App->HasResvState(sessionId) && !r2App->HasResvState(sessionId) &&
                                 (r1App->GetReservedCapacity() == 0u) &&
                                 (r2App->GetReservedCapacity() == 0u);
            });

        Simulator::Stop(Seconds(6.2));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(phase1Established,
                              true,
                              "Reservation should be established before timeout phase");
        NS_TEST_ASSERT_MSG_EQ(phase2TimedOut,
                              true,
                              "Soft-state timeout should release multihop PATH/RESV state");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpSoftStateTimeoutReleasesMultihopStateTestCase()
{
    return new RsvpSoftStateTimeoutReleasesMultihopStateTestCase();
}

class RsvpPerInterfaceAdmissionAcceptsTestCase : public TestCase
{
  public:
    RsvpPerInterfaceAdmissionAcceptsTestCase()
        : TestCase("Per-interface admission should accept reservation within configured capacities")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(4);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> r1 = nodes.Get(1);
        Ptr<Node> r2 = nodes.Get(2);
        Ptr<Node> receiver = nodes.Get(3);

        PointToPointHelper p2p;
        p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer d01 = p2p.Install(sender, r1);
        NetDeviceContainer d12 = p2p.Install(r1, r2);
        NetDeviceContainer d23 = p2p.Install(r2, receiver);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.35.1.0", "255.255.255.0");
        Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
        ipv4.SetBase("10.35.2.0", "255.255.255.0");
        Ipv4InterfaceContainer if12 = ipv4.Assign(d12);
        ipv4.SetBase("10.35.3.0", "255.255.255.0");
        Ipv4InterfaceContainer if23 = ipv4.Assign(d23);

        const uint32_t sessionId = 129;
        const Ipv4Address receiverAddress = if23.GetAddress(1);
        const uint32_t requestedKbps = 200;
        const uint32_t r1OutIf = 2;
        const uint32_t r2OutIf = 2;

        Ptr<StaticRsvpRouteProvider> senderProvider = CreateObject<StaticRsvpRouteProvider>();
        senderProvider->AddRoute(receiverAddress, if01.GetAddress(1), if01.GetAddress(0), 1, 1);
        Ptr<StaticRsvpRouteProvider> r1Provider = CreateObject<StaticRsvpRouteProvider>();
        r1Provider->AddRoute(receiverAddress, if12.GetAddress(1), if12.GetAddress(0), r1OutIf, 1);
        Ptr<StaticRsvpRouteProvider> r2Provider = CreateObject<StaticRsvpRouteProvider>();
        r2Provider->AddRoute(receiverAddress, if23.GetAddress(1), if23.GetAddress(0), r2OutIf, 1);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::SENDER);
        senderApp->SetSessionId(sessionId);
        senderApp->SetReceiverAddress(receiverAddress);
        senderApp->SetDownstreamAddress(Ipv4Address("203.0.113.60"));
        senderApp->SetRouteProvider(senderProvider);
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.1));
        senderApp->SetStopTime(Seconds(5.0));

        Ptr<RsvpApp> r1App = CreateObject<RsvpApp>();
        r1App->SetRole(RsvpApp::ROUTER);
        r1App->SetSessionId(sessionId);
        r1App->SetUpstreamAddress(Ipv4Address("203.0.113.61"));
        r1App->SetDownstreamAddress(Ipv4Address("203.0.113.62"));
        r1App->SetTotalCapacity(5000);
        r1App->SetInterfaceCapacity(r1OutIf, 1000);
        r1App->SetRouteProvider(r1Provider);
        r1->AddApplication(r1App);
        r1App->SetStartTime(Seconds(0.0));
        r1App->SetStopTime(Seconds(5.0));

        Ptr<RsvpApp> r2App = CreateObject<RsvpApp>();
        r2App->SetRole(RsvpApp::ROUTER);
        r2App->SetSessionId(sessionId);
        r2App->SetUpstreamAddress(Ipv4Address("203.0.113.63"));
        r2App->SetDownstreamAddress(Ipv4Address("203.0.113.64"));
        r2App->SetTotalCapacity(5000);
        r2App->SetInterfaceCapacity(r2OutIf, 1000);
        r2App->SetRouteProvider(r2Provider);
        r2->AddApplication(r2App);
        r2App->SetStartTime(Seconds(0.0));
        r2App->SetStopTime(Seconds(5.0));

        Ptr<RsvpApp> receiverApp = CreateObject<RsvpApp>();
        receiverApp->SetRole(RsvpApp::RECEIVER);
        receiverApp->SetSessionId(sessionId);
        receiverApp->SetUpstreamAddress(Ipv4Address("203.0.113.65"));
        receiverApp->SetRequestedBandwidth(requestedKbps);
        receiver->AddApplication(receiverApp);
        receiverApp->SetStartTime(Seconds(0.0));
        receiverApp->SetStopTime(Seconds(5.0));

        Simulator::Stop(Seconds(5.2));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(senderApp->HasEstablishedReservation(sessionId),
                              true,
                              "Sender should establish reservation with interface admission");
        NS_TEST_ASSERT_MSG_EQ(r1App->GetInterfaceReservedBandwidth(r1OutIf),
                              requestedKbps,
                              "R1 interface reservation should match requested bandwidth");
        NS_TEST_ASSERT_MSG_EQ(r2App->GetInterfaceReservedBandwidth(r2OutIf),
                              requestedKbps,
                              "R2 interface reservation should match requested bandwidth");
        NS_TEST_ASSERT_MSG_EQ(r1App->HasInterfaceReservation(r1OutIf, sessionId),
                              true,
                              "R1 should record interface reservation for session");
        NS_TEST_ASSERT_MSG_EQ(r2App->HasInterfaceReservation(r2OutIf, sessionId),
                              true,
                              "R2 should record interface reservation for session");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpPerInterfaceAdmissionAcceptsTestCase()
{
    return new RsvpPerInterfaceAdmissionAcceptsTestCase();
}

class RsvpPerInterfaceAdmissionRejectsTestCase : public TestCase
{
  public:
    RsvpPerInterfaceAdmissionRejectsTestCase()
        : TestCase("Per-interface admission should reject reservation beyond interface capacity")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(4);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> r1 = nodes.Get(1);
        Ptr<Node> r2 = nodes.Get(2);
        Ptr<Node> receiver = nodes.Get(3);

        PointToPointHelper p2p;
        p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer d01 = p2p.Install(sender, r1);
        NetDeviceContainer d12 = p2p.Install(r1, r2);
        NetDeviceContainer d23 = p2p.Install(r2, receiver);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.36.1.0", "255.255.255.0");
        Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
        ipv4.SetBase("10.36.2.0", "255.255.255.0");
        Ipv4InterfaceContainer if12 = ipv4.Assign(d12);
        ipv4.SetBase("10.36.3.0", "255.255.255.0");
        Ipv4InterfaceContainer if23 = ipv4.Assign(d23);

        const uint32_t sessionId = 139;
        const Ipv4Address receiverAddress = if23.GetAddress(1);
        const uint32_t requestedKbps = 800;
        const uint32_t r1OutIf = 2;
        const uint32_t r2OutIf = 2;

        Ptr<StaticRsvpRouteProvider> senderProvider = CreateObject<StaticRsvpRouteProvider>();
        senderProvider->AddRoute(receiverAddress, if01.GetAddress(1), if01.GetAddress(0), 1, 1);
        Ptr<StaticRsvpRouteProvider> r1Provider = CreateObject<StaticRsvpRouteProvider>();
        r1Provider->AddRoute(receiverAddress, if12.GetAddress(1), if12.GetAddress(0), r1OutIf, 1);
        Ptr<StaticRsvpRouteProvider> r2Provider = CreateObject<StaticRsvpRouteProvider>();
        r2Provider->AddRoute(receiverAddress, if23.GetAddress(1), if23.GetAddress(0), r2OutIf, 1);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::SENDER);
        senderApp->SetSessionId(sessionId);
        senderApp->SetReceiverAddress(receiverAddress);
        senderApp->SetDownstreamAddress(Ipv4Address("203.0.113.70"));
        senderApp->SetRouteProvider(senderProvider);
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.1));
        senderApp->SetStopTime(Seconds(5.0));

        Ptr<RsvpApp> r1App = CreateObject<RsvpApp>();
        r1App->SetRole(RsvpApp::ROUTER);
        r1App->SetSessionId(sessionId);
        r1App->SetUpstreamAddress(Ipv4Address("203.0.113.71"));
        r1App->SetDownstreamAddress(Ipv4Address("203.0.113.72"));
        r1App->SetTotalCapacity(5000);
        r1App->SetInterfaceCapacity(r1OutIf, 1000);
        r1App->SetRouteProvider(r1Provider);
        r1->AddApplication(r1App);
        r1App->SetStartTime(Seconds(0.0));
        r1App->SetStopTime(Seconds(5.0));

        Ptr<RsvpApp> r2App = CreateObject<RsvpApp>();
        r2App->SetRole(RsvpApp::ROUTER);
        r2App->SetSessionId(sessionId);
        r2App->SetUpstreamAddress(Ipv4Address("203.0.113.73"));
        r2App->SetDownstreamAddress(Ipv4Address("203.0.113.74"));
        r2App->SetTotalCapacity(5000);
        r2App->SetInterfaceCapacity(r2OutIf, 500);
        r2App->SetRouteProvider(r2Provider);
        r2->AddApplication(r2App);
        r2App->SetStartTime(Seconds(0.0));
        r2App->SetStopTime(Seconds(5.0));

        Ptr<RsvpApp> receiverApp = CreateObject<RsvpApp>();
        receiverApp->SetRole(RsvpApp::RECEIVER);
        receiverApp->SetSessionId(sessionId);
        receiverApp->SetUpstreamAddress(Ipv4Address("203.0.113.75"));
        receiverApp->SetRequestedBandwidth(requestedKbps);
        receiver->AddApplication(receiverApp);
        receiverApp->SetStartTime(Seconds(0.0));
        receiverApp->SetStopTime(Seconds(5.0));

        Simulator::Stop(Seconds(5.2));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(senderApp->HasEstablishedReservation(sessionId),
                              false,
                              "Sender should not establish reservation when interface rejects");
        NS_TEST_ASSERT_MSG_EQ(r2App->GetInterfaceReservedBandwidth(r2OutIf),
                              0u,
                              "R2 interface reservation should stay zero on rejected reservation");
        NS_TEST_ASSERT_MSG_EQ(r2App->HasInterfaceReservation(r2OutIf, sessionId),
                              false,
                              "Rejected interface admission should not keep a session reservation");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpPerInterfaceAdmissionRejectsTestCase()
{
    return new RsvpPerInterfaceAdmissionRejectsTestCase();
}

class RsvpConcurrentSessionsShareInterfaceCapacityTestCase : public TestCase
{
  public:
    RsvpConcurrentSessionsShareInterfaceCapacityTestCase()
        : TestCase("Concurrent RSVP sessions should share interface capacity without overwriting states")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(3);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> router = nodes.Get(1);
        Ptr<Node> receiver = nodes.Get(2);

        PointToPointHelper p2p;
        p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer d01 = p2p.Install(sender, router);
        NetDeviceContainer d12 = p2p.Install(router, receiver);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.61.1.0", "255.255.255.0");
        Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
        ipv4.SetBase("10.61.2.0", "255.255.255.0");
        Ipv4InterfaceContainer if12 = ipv4.Assign(d12);

        const uint32_t session1 = 1001;
        const uint32_t session2 = 1002;
        const uint32_t requested = 100;
        const uint32_t routerOutIf = 2;
        const Ipv4Address senderAddress = if01.GetAddress(0);
        const Ipv4Address receiverAddress = if12.GetAddress(1);

        Ptr<StaticRsvpRouteProvider> senderProvider = CreateObject<StaticRsvpRouteProvider>();
        senderProvider->AddRoute(receiverAddress, if01.GetAddress(1), senderAddress, 1, 1);
        Ptr<StaticRsvpRouteProvider> routerProvider = CreateObject<StaticRsvpRouteProvider>();
        routerProvider->AddRoute(receiverAddress, if12.GetAddress(1), if12.GetAddress(0), routerOutIf, 1);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::ROUTER);
        senderApp->SetRouteProvider(senderProvider);
        senderApp->SetPathRefreshEnabled(true);
        senderApp->AddSenderSession(session1, senderAddress, receiverAddress, requested);
        senderApp->AddSenderSession(session2, senderAddress, receiverAddress, requested);
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.0));
        senderApp->SetStopTime(Seconds(4.5));

        Ptr<RsvpApp> routerApp = CreateObject<RsvpApp>();
        routerApp->SetRole(RsvpApp::ROUTER);
        routerApp->SetRouteProvider(routerProvider);
        routerApp->SetInterfaceCapacity(routerOutIf, 300);
        router->AddApplication(routerApp);
        routerApp->SetStartTime(Seconds(0.0));
        routerApp->SetStopTime(Seconds(4.5));

        Ptr<RsvpApp> receiverApp = CreateObject<RsvpApp>();
        receiverApp->SetRole(RsvpApp::ROUTER);
        receiverApp->AddReceiverReservation(session1, senderAddress, receiverAddress, requested);
        receiverApp->AddReceiverReservation(session2, senderAddress, receiverAddress, requested);
        receiver->AddApplication(receiverApp);
        receiverApp->SetStartTime(Seconds(0.0));
        receiverApp->SetStopTime(Seconds(4.5));

        bool established = false;
        bool cleaned = false;

        Simulator::Schedule(Seconds(0.2), [senderApp, session1]() { senderApp->StartPathRefresh(session1); });
        Simulator::Schedule(Seconds(0.22), [senderApp, session2]() { senderApp->StartPathRefresh(session2); });

        Simulator::Schedule(Seconds(1.8), [&, senderApp, routerApp, session1, session2, routerOutIf]() {
            established = senderApp->HasEstablishedReservation(session1) &&
                          senderApp->HasEstablishedReservation(session2) &&
                          routerApp->HasInterfaceReservation(routerOutIf, session1) &&
                          routerApp->HasInterfaceReservation(routerOutIf, session2) &&
                          (routerApp->GetInterfaceReservedBandwidth(routerOutIf) == 200u);
        });

        Simulator::Schedule(Seconds(2.2), [senderApp, session1, session2]() {
            senderApp->StopPathRefresh(session1);
            senderApp->StopPathRefresh(session2);
            senderApp->SendPathTear(session1);
            senderApp->SendPathTear(session2);
        });

        Simulator::Schedule(Seconds(3.2), [&, senderApp, routerApp, session1, session2, routerOutIf]() {
            cleaned = !senderApp->HasEstablishedReservation(session1) &&
                      !senderApp->HasEstablishedReservation(session2) &&
                      !routerApp->HasInterfaceReservation(routerOutIf, session1) &&
                      !routerApp->HasInterfaceReservation(routerOutIf, session2) &&
                      (routerApp->GetInterfaceReservedBandwidth(routerOutIf) == 0u);
        });

        Simulator::Stop(Seconds(4.2));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(established,
                              true,
                              "Concurrent sessions should both establish and reserve 200 Kbps total");
        NS_TEST_ASSERT_MSG_EQ(cleaned,
                              true,
                              "Concurrent session teardown should fully release interface reservations");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpConcurrentSessionsShareInterfaceCapacityTestCase()
{
    return new RsvpConcurrentSessionsShareInterfaceCapacityTestCase();
}

class RsvpConcurrentAdmissionRejectDoesNotOverReserveTestCase : public TestCase
{
  public:
    RsvpConcurrentAdmissionRejectDoesNotOverReserveTestCase()
        : TestCase("Concurrent admission reject should not over-reserve interface capacity")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(3);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> router = nodes.Get(1);
        Ptr<Node> receiver = nodes.Get(2);

        PointToPointHelper p2p;
        p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer d01 = p2p.Install(sender, router);
        NetDeviceContainer d12 = p2p.Install(router, receiver);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.62.1.0", "255.255.255.0");
        Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
        ipv4.SetBase("10.62.2.0", "255.255.255.0");
        Ipv4InterfaceContainer if12 = ipv4.Assign(d12);

        const uint32_t session1 = 1101;
        const uint32_t session2 = 1102;
        const uint32_t requested = 200;
        const uint32_t routerOutIf = 2;
        const Ipv4Address senderAddress = if01.GetAddress(0);
        const Ipv4Address receiverAddress = if12.GetAddress(1);

        Ptr<StaticRsvpRouteProvider> senderProvider = CreateObject<StaticRsvpRouteProvider>();
        senderProvider->AddRoute(receiverAddress, if01.GetAddress(1), senderAddress, 1, 1);
        Ptr<StaticRsvpRouteProvider> routerProvider = CreateObject<StaticRsvpRouteProvider>();
        routerProvider->AddRoute(receiverAddress, if12.GetAddress(1), if12.GetAddress(0), routerOutIf, 1);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::ROUTER);
        senderApp->SetRouteProvider(senderProvider);
        senderApp->SetPathRefreshEnabled(true);
        senderApp->AddSenderSession(session1, senderAddress, receiverAddress, requested);
        senderApp->AddSenderSession(session2, senderAddress, receiverAddress, requested);
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.0));
        senderApp->SetStopTime(Seconds(4.5));

        Ptr<RsvpApp> routerApp = CreateObject<RsvpApp>();
        routerApp->SetRole(RsvpApp::ROUTER);
        routerApp->SetRouteProvider(routerProvider);
        routerApp->SetInterfaceCapacity(routerOutIf, 300);
        router->AddApplication(routerApp);
        routerApp->SetStartTime(Seconds(0.0));
        routerApp->SetStopTime(Seconds(4.5));

        Ptr<RsvpApp> receiverApp = CreateObject<RsvpApp>();
        receiverApp->SetRole(RsvpApp::ROUTER);
        receiverApp->AddReceiverReservation(session1, senderAddress, receiverAddress, requested);
        receiverApp->AddReceiverReservation(session2, senderAddress, receiverAddress, requested);
        receiver->AddApplication(receiverApp);
        receiverApp->SetStartTime(Seconds(0.0));
        receiverApp->SetStopTime(Seconds(4.5));

        bool rejectObserved = false;
        bool cleaned = false;

        Simulator::Schedule(Seconds(0.2), [senderApp, session1]() { senderApp->StartPathRefresh(session1); });
        Simulator::Schedule(Seconds(0.25), [senderApp, session2]() { senderApp->StartPathRefresh(session2); });

        Simulator::Schedule(Seconds(1.8), [&, senderApp, routerApp, session1, session2, routerOutIf]() {
            rejectObserved = senderApp->HasEstablishedReservation(session1) &&
                             !senderApp->HasEstablishedReservation(session2) &&
                             routerApp->HasInterfaceReservation(routerOutIf, session1) &&
                             !routerApp->HasInterfaceReservation(routerOutIf, session2) &&
                             (routerApp->GetInterfaceReservedBandwidth(routerOutIf) <= 300u);
        });

        Simulator::Schedule(Seconds(2.2), [senderApp, session1, session2]() {
            senderApp->StopPathRefresh(session1);
            senderApp->StopPathRefresh(session2);
            senderApp->SendPathTear(session1);
            senderApp->SendPathTear(session2);
        });

        Simulator::Schedule(Seconds(3.2), [&, senderApp, routerApp, session1, session2, routerOutIf]() {
            cleaned = !senderApp->HasEstablishedReservation(session1) &&
                      !senderApp->HasEstablishedReservation(session2) &&
                      !routerApp->HasInterfaceReservation(routerOutIf, session1) &&
                      !routerApp->HasInterfaceReservation(routerOutIf, session2) &&
                      (routerApp->GetInterfaceReservedBandwidth(routerOutIf) == 0u);
        });

        Simulator::Stop(Seconds(4.2));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(rejectObserved,
                              true,
                              "Second concurrent session should be rejected without over-reservation");
        NS_TEST_ASSERT_MSG_EQ(cleaned,
                              true,
                              "Rejected/accepted concurrent sessions should both clean up correctly");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpConcurrentAdmissionRejectDoesNotOverReserveTestCase()
{
    return new RsvpConcurrentAdmissionRejectDoesNotOverReserveTestCase();
}

} // namespace ns3
