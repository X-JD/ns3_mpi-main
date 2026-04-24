/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-metric-helper.h"
#include "ns3/ospf-probe-helper.h"
#include "ns3/point-to-point-module.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

using namespace ns3;

namespace
{

void
DumpRouteExportSummary(const NodeContainer& nodes, std::filesystem::path outputDir)
{
    std::ofstream out(outputDir / "export-routes-summary.txt", std::ios::trunc);
    out << "OSPF ExportRoutes summary" << std::endl;

    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<OspfApp> app = DynamicCast<OspfApp>(nodes.Get(i)->GetApplication(0));
        if (!app)
        {
            continue;
        }

        app->PrintRouting(outputDir, "node-" + std::to_string(i) + ".print-routing.txt");
        const auto routes = app->ExportRoutes();
        out << "node=" << i << " exported_routes=" << routes.size() << std::endl;
        std::cout << "[ExportRoutes] node=" << i << " exported_routes=" << routes.size() << std::endl;

        const uint32_t sampleCount = std::min<uint32_t>(3, routes.size());
        for (uint32_t j = 0; j < sampleCount; ++j)
        {
            const auto& route = routes[j];
            out << "  sample[" << j << "] dest=" << route.dest << "/" << route.mask
                << " gw=" << route.gateway << " if=" << route.interfaceIndex
                << " metric=" << route.metric << " host=" << route.isHost
                << " gatewayRoute=" << route.isGateway << std::endl;
        }
    }
}

} // namespace

int
main(int argc, char* argv[])
{
    CommandLine cmd(__FILE__);
    cmd.Parse(argc, argv);

    const std::filesystem::path outputDir = "results/ospf-step2-export-probe";
    std::filesystem::create_directories(outputDir);

    NodeContainer satellites;
    satellites.Create(3);

    InternetStackHelper internet;
    internet.Install(satellites);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue("100Mbps"));
    p2p.SetChannelAttribute("Delay", StringValue("2ms"));

    NetDeviceContainer link01 = p2p.Install(satellites.Get(0), satellites.Get(1));
    NetDeviceContainer link12 = p2p.Install(satellites.Get(1), satellites.Get(2));

    Ipv4AddressHelper address;
    address.SetBase("10.0.0.0", "255.255.255.252");
    address.Assign(link01);
    address.NewNetwork();
    address.Assign(link12);

    OspfApp::MetricsAdjList metrics(satellites.GetN());
    SetSymmetricMetric(&metrics, 0, 1, 10);
    SetSymmetricMetric(&metrics, 1, 2, 10);

    OspfAppHelper ospfHelper;
    ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(1)));
    ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(4)));
    ospfHelper.SetAttribute("LSUInterval", TimeValue(Seconds(1)));
    ApplicationContainer ospfApps = OspfApp::SetAllNodesMetrices(ospfHelper, satellites, &metrics);
    ospfApps.Start(Seconds(0.5));
    ospfApps.Stop(Seconds(8.0));

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<OspfApp> app = DynamicCast<OspfApp>(satellites.Get(i)->GetApplication(0));
        app->SetArea(1);
    }

    const auto neighborProbe = OspfProbeHelper::ProbeSatelliteNeighborMappings(satellites);
    {
        std::ofstream out(outputDir / "probe-summary.txt", std::ios::trunc);
        OspfProbeHelper::PrintNeighborMappingSummary(neighborProbe, out, 6);
        OspfProbeHelper::PrintNeighborMappingSummary(neighborProbe, std::cout, 6);

        std::vector<BusinessExt> syntheticBusinesses{
            BusinessExt{1, 1, 0, 2, 10.0, 1.0, 0.0, 0.0, UserToUser, QoSGuaranteed, 1, Command, -1},
            BusinessExt{2, 2, 2, 0, 10.0, 1.0, 0.0, 0.0, UserToUser, QoSGuaranteed, 1, Command, -1}};
        ApplicationContainer syntheticClients;

        const auto flowProbe =
            OspfProbeHelper::ProbeBusinessFlowBinding(syntheticBusinesses, syntheticClients);
        OspfProbeHelper::PrintBusinessFlowBindingSummary(flowProbe, out);
        OspfProbeHelper::PrintBusinessFlowBindingSummary(flowProbe, std::cout);

        Graph syntheticGraph(3);
        syntheticGraph.UserToSatelliteMap[satellites.Get(0)->GetId()] = satellites.Get(1)->GetId();
        syntheticGraph.GatewayToSatelliteMap[satellites.Get(2)->GetId()] = satellites.Get(1)->GetId();
        NodeContainer fakeUsers;
        fakeUsers.Add(satellites.Get(0));
        NodeContainer fakeGateways;
        fakeGateways.Add(satellites.Get(2));
        const auto accessProbe =
            OspfProbeHelper::ProbeAccessSatelliteMappings(syntheticGraph, fakeUsers, fakeGateways);
        OspfProbeHelper::PrintAccessSatelliteMappingSummary(accessProbe, out);
        OspfProbeHelper::PrintAccessSatelliteMappingSummary(accessProbe, std::cout);
    }

    Simulator::Schedule(Seconds(7.5), &DumpRouteExportSummary, satellites, outputDir);
    Simulator::Stop(Seconds(8.0));
    Simulator::Run();
    Simulator::Destroy();
    return 0;
}
