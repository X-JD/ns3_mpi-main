#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include "ns3/internet-module.h"
#include "ns3/applications-module.h"
#include "ns3/manager-module.h"

using namespace ns3;

int main(int argc, char* argv[])
{
    uint32_t numBusinesses = 100;
    uint16_t port = 9;

    // 假设这些容器你前面已经创建好了
    NodeContainer satellites;
    NodeContainer users;
    NodeContainer gateways;

    // 必须按照这个顺序组合
    NodeContainer allNodes;
    allNodes.Add(satellites);
    allNodes.Add(users);
    allNodes.Add(gateways);

    // 前面应该已经完成：
    // 1. InternetStackHelper.Install(...)
    // 2. 链路安装
    // 3. IP地址分配
    // 4. 路由初始化

    BusinessManagerHelper businessHelper;

    businessHelper.SetBusinessRatios(0.2, 0.5, 0.3);

    businessHelper.SetQoSSubtypeRatios({
        {Command, 0.2},
        {File, 0.2},
        {Streaming, 0.2},
        {Interactive, 0.2},
        {RemoteControl, 0.2}
    });

    businessHelper.SetHighPriorityBandwidth(40.0, 60.0);

    businessHelper.SetQoSDefaultBandwidth(Command, 2.0);
    businessHelper.SetQoSDefaultBandwidth(File, 15.0);
    businessHelper.SetQoSDefaultBandwidth(Streaming, 15.0);
    businessHelper.SetQoSDefaultBandwidthBidirectional(Interactive, 5.0, 5.0);
    businessHelper.SetQoSDefaultBandwidthBidirectional(RemoteControl, 0.01, 0.1);

    businessHelper.ExtractUserPositionsFromNodes(users);

    std::vector<BusinessExt> businesses =
        businessHelper.GenerateBusinesses(
            numBusinesses,
            satellites.GetN(),
            users.GetN(),
            gateways.GetN(),
            0.5,
            0.25,
            0.25
        );

    businessHelper.PrintBusinessList(businesses);
    businessHelper.PrintBusinessStatistics(businesses);

    std::vector<std::vector<uint32_t>> schedules;
    for (uint32_t i = 0; i < businesses.size(); ++i)
    {
        schedules.push_back({10, 60});
    }

    businessHelper.CreateApplicationsWithSchedule(
        businesses,
        schedules,
        allNodes,
        port
    );

    Simulator::Stop(Seconds(100.0));
    Simulator::Run();
    Simulator::Destroy();

    return 0;
}