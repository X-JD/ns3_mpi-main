#include "ns3/core-module.h"
#include "ns3/dynamic-module.h"
#include "ns3/evaluation-module.h"
#include "ns3/manager-module.h"
#include "ns3/mobility-module.h"
#include "ns3/network-module.h"
#include "ns3/simulator-parameter-module.h"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <vector>

using namespace ns3;

namespace
{

void
PrintResilienceResult(const StructuralResilienceResult& result, uint32_t topK)
{
    std::vector<std::pair<uint32_t, double>> rankedNodes(result.rawBetweennessByNode.begin(),
                                                         result.rawBetweennessByNode.end());
    std::sort(rankedNodes.begin(),
              rankedNodes.end(),
              [](const auto& lhs, const auto& rhs) {
                  if (lhs.second != rhs.second)
                  {
                      return lhs.second > rhs.second;
                  }
                  return lhs.first < rhs.first;
              });

    std::cout << std::fixed << std::setprecision(6);
    std::cout << "NodeCount: " << result.nodeCount << '\n';
    std::cout << "EdgeCount: " << result.edgeCount << '\n';
    std::cout << "AverageDegree: " << result.averageDegree << '\n';
    std::cout << "MaxDegree: " << result.maxDegree << '\n';
    std::cout << "BetweennessSum: " << result.betweennessSum << '\n';
    std::cout << "StructuralEntropy: " << result.structuralEntropy << '\n';
    std::cout << "NormalizedStructuralEntropy: " << result.normalizedStructuralEntropy << '\n';
    std::cout << "Gamma: " << result.gamma << '\n';
    std::cout << "ResilienceScore: " << result.resilienceScore << '\n';
    std::cout << "TopBetweennessNodes:" << '\n';

    const uint32_t limit = std::min<uint32_t>(topK, rankedNodes.size());
    for (uint32_t i = 0; i < limit; ++i)
    {
        const uint32_t nodeId = rankedNodes[i].first;
        const double raw = rankedNodes[i].second;
        const double normalized = result.normalizedBetweennessByNode.at(nodeId);
        const uint32_t degree = result.degreeByNode.at(nodeId);
        std::cout << "  node=" << nodeId << " degree=" << degree << " rawBC=" << raw
                  << " p=" << normalized << '\n';
    }
}

void
EvaluateSingleDomainSnapshot(const NodeContainer& satellites,
                             const NodeContainer& users,
                             const NodeContainer& gateways,
                             const NodeContainer& nocc,
                             const ConstellationConfig& constellation,
                             double alpha,
                             double beta,
                             double gamma,
                             uint32_t topK)
{
    Graph graph = GenerateGraphDGM(satellites, users, gateways, nocc, constellation);

    std::vector<uint32_t> satelliteNodeIds;
    satelliteNodeIds.reserve(satellites.GetN());
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        satelliteNodeIds.push_back(satellites.Get(i)->GetId());
    }

    const StructuralResilienceResult result =
        NetworkElasticityEvaluator::Struct(graph, satelliteNodeIds, alpha, beta, gamma);

    std::cout << "SnapshotTime: " << Simulator::Now().GetSeconds() << "s" << '\n';
    std::cout << "Constellation: " << constellation.domainName << '\n';
    PrintResilienceResult(result, topK);
}

} // namespace

int
main(int argc, char* argv[])
{
    std::string configFile = "scratch/config_DGM300.json";
    double snapshotTime = 0.0;
    double alpha = 1.0;
    double beta = 1.0;
    double gamma = 0.0;
    uint32_t topK = 10;

    CommandLine cmd(__FILE__);
    cmd.AddValue("configFile", "配置文件路径", configFile);
    cmd.AddValue("snapshotTime", "取拓扑快照的仿真时刻（秒）", snapshotTime);
    cmd.AddValue("alpha", "韧性指标中的结构熵权重参数 alpha", alpha);
    cmd.AddValue("beta", "韧性指标中的平均连通度权重参数 beta", beta);
    cmd.AddValue("gamma", "韧性指标中的归一化参数 gamma，0 表示使用最大连通度", gamma);
    cmd.AddValue("topK", "打印介数最高的前 K 个节点", topK);
    cmd.Parse(argc, argv);

    ConstellationConfig constellation;
    UserConfig user;
    GatewayConfig gateway;
    std::vector<Coordinate3D> gatewayCoords;
    Vector ignoredNoccLocation;
    BusinessConfig business;
    uint32_t numBusinesses = 0;
    uint32_t slotDuration = 0;
    uint32_t slotTime = 0;
    double simulateEnd = 0.0;
    std::string algoType;
    int orbitNum = 0;
    int orbitSat = 0;

    LoadConfigFromFile(configFile,
                       constellation,
                       user,
                       gateway,
                       gatewayCoords,
                       ignoredNoccLocation,
                       business,
                       numBusinesses,
                       slotDuration,
                       slotTime,
                       simulateEnd,
                       algoType,
                       orbitNum,
                       orbitSat);

    SatelliteManagerHelper satMgr;
    NodeContainer satellites = satMgr.GenerateSat(constellation.tle);
    satMgr.AssignSystemId(satellites, constellation.orbitNum, constellation.orbitSat, 1);

    UserManagerHelper userMgr;
    PosList gatewayPosList;
    for (const auto& coord : gatewayCoords)
    {
        gatewayPosList.emplace_back(coord.lon, coord.lat, coord.height);
    }
    userMgr.SetUserDistribution(user.totalUser, uniform);
    userMgr.SetUserPosList(user.userPositions);
    userMgr.SetGate(static_cast<double>(gatewayCoords.size()), gatewayPosList);
    userMgr.SetGatewayBps(DataRate(gateway.uplink), DataRate(gateway.downlink));
    userMgr.SetUserLinkRate(DataRate("500Mbps"));

    NodeContainer users = userMgr.GenerateUser();
    NodeContainer gateways = userMgr.GenerateGateway();
    NodeContainer nocc;

    Simulator::Schedule(Seconds(snapshotTime),
                        [=]() {
                            EvaluateSingleDomainSnapshot(satellites,
                                                         users,
                                                         gateways,
                                                         nocc,
                                                         constellation,
                                                         alpha,
                                                         beta,
                                                         gamma,
                                                         topK);
                        });
    Simulator::Stop(Seconds(snapshotTime + 0.001));
    Simulator::Run();
    Simulator::Destroy();
    return 0;
}
