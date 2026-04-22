#include "ns3/evaluation.h"
#include "ns3/network-capacity-evaluator.h"
#include "ns3/network-complexity-evaluator.h"
#include "ns3/network-elasticity-evaluator.h"
#include "ns3/network-resilience-evaluator.h"
#include "ns3/service-contribution-evaluator.h"
#include "ns3/test.h"

using namespace ns3;

/**
 * \defgroup evaluation-tests Tests for evaluation
 * \ingroup evaluation
 * \ingroup tests
 */

class EvaluationTestCase1 : public TestCase
{
  public:
    EvaluationTestCase1();
    ~EvaluationTestCase1() override;

  private:
    void DoRun() override;
};

EvaluationTestCase1::EvaluationTestCase1()
    : TestCase("Evaluation test case (basic object creation)")
{
}

EvaluationTestCase1::~EvaluationTestCase1()
{
}

void
EvaluationTestCase1::DoRun()
{
    Ptr<Evaluation> evaluation = CreateObject<Evaluation>();
    NS_TEST_ASSERT_MSG_NE(evaluation, nullptr, "Evaluation object should be created");
    evaluation->SetLabel("smoke");
    NS_TEST_ASSERT_MSG_EQ(evaluation->GetLabel(), "smoke", "Label should round-trip");
}

class EvaluationTestSuite : public TestSuite
{
  public:
    EvaluationTestSuite();
};

class ServiceContributionEvaluatorTestCase : public TestCase
{
  public:
    ServiceContributionEvaluatorTestCase();

  private:
    void DoRun() override;
};

class NetworkResilienceEvaluatorTestCase : public TestCase
{
  public:
    NetworkResilienceEvaluatorTestCase();

  private:
    void DoRun() override;
};

class NetworkCapacityEvaluatorTestCase : public TestCase
{
  public:
    NetworkCapacityEvaluatorTestCase();

  private:
    void DoRun() override;
};

class NetworkComplexityEvaluatorTestCase : public TestCase
{
  public:
    NetworkComplexityEvaluatorTestCase();

  private:
    void DoRun() override;
};

EvaluationTestSuite::EvaluationTestSuite()
    : TestSuite("evaluation", UNIT)
{
    AddTestCase(new EvaluationTestCase1, TestCase::QUICK);
    AddTestCase(new ServiceContributionEvaluatorTestCase, TestCase::QUICK);
    AddTestCase(new NetworkResilienceEvaluatorTestCase, TestCase::QUICK);
    AddTestCase(new NetworkCapacityEvaluatorTestCase, TestCase::QUICK);
    AddTestCase(new NetworkComplexityEvaluatorTestCase, TestCase::QUICK);
}

static EvaluationTestSuite sevaluationTestSuite;

ServiceContributionEvaluatorTestCase::ServiceContributionEvaluatorTestCase()
    : TestCase("Service contribution should follow effective projection allocation")
{
}

void
ServiceContributionEvaluatorTestCase::DoRun()
{
    BusinessContributionInput businessA;
    businessA.businessId = 1;
    businessA.priorityWeight = 2.0;
    businessA.carriedTraffic = 5.0;
    businessA.sourcePosition = Vector(0.0, 0.0, 0.0);
    businessA.destinationPosition = Vector(10.0, 0.0, 0.0);
    businessA.hops = {
        {10, 11, "LEO-A", "LEO-A", Vector(0.0, 0.0, 0.0), Vector(4.0, 0.0, 0.0)},
        {11, 12, "LEO-A", "LEO-B", Vector(4.0, 0.0, 0.0), Vector(10.0, 0.0, 0.0)},
    };

    BusinessContributionInput businessB;
    businessB.businessId = 2;
    businessB.priorityWeight = 1.0;
    businessB.carriedTraffic = 4.0;
    businessB.sourcePosition = Vector(0.0, 0.0, 0.0);
    businessB.destinationPosition = Vector(4.0, 0.0, 0.0);
    businessB.hops = {
        {20, 21, "LEO-A", "LEO-A", Vector(0.0, 0.0, 0.0), Vector(2.0, 0.0, 0.0)},
        {21, 22, "LEO-A", "LEO-A", Vector(2.0, 0.0, 0.0), Vector(4.0, 0.0, 0.0)},
    };

    const ContributionRateResult result =
        ServiceContributionEvaluator::EvaluateByEffectiveProjection({businessA, businessB});

    NS_TEST_ASSERT_MSG_EQ_TOL(result.totalRevenue, 14.0, 1e-9, "Unexpected total revenue");
    NS_TEST_ASSERT_MSG_EQ_TOL(result.constellationRevenue.at("LEO-A"),
                              8.0,
                              1e-9,
                              "Unexpected revenue for LEO-A");
    NS_TEST_ASSERT_MSG_EQ_TOL(result.constellationRevenue.at("LEO-B"),
                              6.0,
                              1e-9,
                              "Unexpected revenue for LEO-B");
    NS_TEST_ASSERT_MSG_EQ_TOL(result.constellationContributionRate.at("LEO-A"),
                              8.0 / 14.0,
                              1e-9,
                              "Unexpected contribution rate for LEO-A");
    NS_TEST_ASSERT_MSG_EQ_TOL(result.constellationContributionRate.at("LEO-B"),
                              6.0 / 14.0,
                              1e-9,
                              "Unexpected contribution rate for LEO-B");
}

NetworkResilienceEvaluatorTestCase::NetworkResilienceEvaluatorTestCase()
    : TestCase("Ring topology should be more resilient than star topology")
{
}

void
NetworkResilienceEvaluatorTestCase::DoRun()
{
    const RecoveryRatioResult recovery =
        NetworkElasticityEvaluator::Recover(80.0, 100.0, 0.1, 60.0, 10.0);
    NS_TEST_ASSERT_MSG_EQ(recovery.valid, true, "Recovery result should be valid");
    NS_TEST_ASSERT_MSG_EQ_TOL(recovery.boundaryThreshold,
                              0.81,
                              1e-9,
                              "Unexpected default recovery threshold");
    NS_TEST_ASSERT_MSG_EQ_TOL(recovery.recoveryRatio,
                              0.8,
                              1e-9,
                              "Unexpected recovery ratio");
    NS_TEST_ASSERT_MSG_EQ(recovery.meetsBoundary,
                          false,
                          "Recovery ratio should not meet the default threshold");

    Graph starGraph(5);
    for (int leaf = 1; leaf <= 4; ++leaf)
    {
        starGraph.addEdge(0, leaf, 1.0);
        starGraph.addEdge(leaf, 0, 1.0);
    }

    Graph ringGraph(5);
    for (int i = 0; i < 5; ++i)
    {
        const int next = (i + 1) % 5;
        ringGraph.addEdge(i, next, 1.0);
        ringGraph.addEdge(next, i, 1.0);
    }

    const std::vector<uint32_t> nodeIds = {0, 1, 2, 3, 4};
    const StructuralResilienceResult star =
        NetworkElasticityEvaluator::Struct(starGraph, nodeIds);
    const StructuralResilienceResult ring =
        NetworkElasticityEvaluator::Struct(ringGraph, nodeIds);

    NS_TEST_ASSERT_MSG_LT(star.resilienceScore,
                          ring.resilienceScore,
                          "Ring topology should have higher resilience score");
    NS_TEST_ASSERT_MSG_LT(star.normalizedStructuralEntropy,
                          ring.normalizedStructuralEntropy,
                          "Ring topology should have more even betweenness distribution");
    NS_TEST_ASSERT_MSG_LT(star.averageDegree,
                          ring.averageDegree,
                          "Ring topology should have higher average degree");
}

NetworkCapacityEvaluatorTestCase::NetworkCapacityEvaluatorTestCase()
    : TestCase("Network capacity evaluator should support service capacity and ISL load balance")
{
}

NetworkComplexityEvaluatorTestCase::NetworkComplexityEvaluatorTestCase()
    : TestCase("Network complexity evaluator should support single and multi-domain cost effectiveness")
{
}

void
NetworkCapacityEvaluatorTestCase::DoRun()
{
    const std::vector<EffectiveServiceFlowSample> samples = {
        {1, 100, 100, 100000, 100000, 1.0, false},
        {2, 100, 97, 100000, 97000, 2.0, false},
        {3, 100, 99, 200000, 198000, 1.5, true},
    };

    const EffectiveServiceCapacitySummaryResult summary =
        NetworkCapacityEvaluator::EvaluateAll(samples, 10.0, 0.01);

    NS_TEST_ASSERT_MSG_EQ(summary.singleDomain.evaluatedFlowCount,
                          2u,
                          "Unexpected single-domain evaluated flow count");
    NS_TEST_ASSERT_MSG_EQ(summary.singleDomain.qualifiedFlowCount,
                          1u,
                          "Unexpected single-domain qualified flow count");
    NS_TEST_ASSERT_MSG_EQ_TOL(summary.singleDomain.effectiveServiceCapacityBps,
                              80000.0,
                              1e-9,
                              "Unexpected single-domain effective service capacity");
    NS_TEST_ASSERT_MSG_EQ_TOL(summary.singleDomain.weightedEffectiveServiceCapacityBps,
                              80000.0,
                              1e-9,
                              "Unexpected weighted single-domain effective service capacity");
    NS_TEST_ASSERT_MSG_EQ_TOL(summary.singleDomain.networkPacketLossRate,
                              3.0 / 200.0,
                              1e-9,
                              "Unexpected aggregate single-domain packet loss rate");
    NS_TEST_ASSERT_MSG_EQ(summary.singleDomain.networkLossThresholdExceeded,
                          true,
                          "Single-domain aggregate packet loss threshold should be exceeded");

    NS_TEST_ASSERT_MSG_EQ(summary.crossDomain.evaluatedFlowCount,
                          1u,
                          "Unexpected cross-domain evaluated flow count");
    NS_TEST_ASSERT_MSG_EQ(summary.crossDomain.qualifiedFlowCount,
                          1u,
                          "Unexpected cross-domain qualified flow count");
    NS_TEST_ASSERT_MSG_EQ_TOL(summary.crossDomain.effectiveServiceCapacityBps,
                              158400.0,
                              1e-9,
                              "Unexpected cross-domain effective service capacity");
    NS_TEST_ASSERT_MSG_EQ(summary.crossDomain.networkLossThresholdExceeded,
                          false,
                          "Cross-domain aggregate packet loss threshold should not be exceeded");

    const std::vector<IslTrafficWindowSample> linkSamples = {
        {10, 100.0, 10.0, {50, 100}},
        {11, 100.0, 10.0, {120, 20}},
    };

    const LoadBalanceResult loadBalance =
        NetworkCapacityEvaluator::EvaluateLoadBalance(linkSamples, 0.8);

    NS_TEST_ASSERT_MSG_EQ(loadBalance.totalLinks, 2u, "Unexpected ISL link count");
    NS_TEST_ASSERT_MSG_EQ_TOL(loadBalance.totalCongestedSeconds,
                              10.0,
                              1e-9,
                              "Unexpected total congested seconds");
    NS_TEST_ASSERT_MSG_EQ_TOL(loadBalance.congestionRatio,
                              0.25,
                              1e-9,
                              "Unexpected ISL congestion ratio");
    NS_TEST_ASSERT_MSG_EQ_TOL(loadBalance.balanceScore,
                              0.75,
                              1e-9,
                              "Unexpected load balance score");
}

void
NetworkComplexityEvaluatorTestCase::DoRun()
{
    const SingleDomainCostEffectivenessInput single = {
        90.0, 10u, 4u, 50.0, 40.0, 1u, 30.0, 20.0};
    const SingleDomainCostEffectivenessResult singleResult =
        NetworkComplexityEvaluator::EvaluateSingle(single);

    NS_TEST_ASSERT_MSG_EQ(singleResult.valid, true, "Single-domain result should be valid");
    NS_TEST_ASSERT_MSG_EQ_TOL(singleResult.totalNetworkCapacityBps,
                              10.0 * (4.0 * 40.0 + 1.0 * 20.0),
                              1e-9,
                              "Unexpected single-domain total capacity");
    NS_TEST_ASSERT_MSG_EQ_TOL(singleResult.costEffectiveness,
                              90.0 / 1800.0,
                              1e-9,
                              "Unexpected single-domain cost effectiveness");

    CrossDomainCostEffectivenessInput multi;
    multi.effectiveServiceCapacityBps = 45.0;
    multi.gatewayLinks = {{10.0, 20.0}, {30.0, 25.0}, {12.0, 12.0}};
    const CrossDomainCostEffectivenessResult multiResult =
        NetworkComplexityEvaluator::EvaluateMulti(multi);

    NS_TEST_ASSERT_MSG_EQ(multiResult.valid, true, "Cross-domain result should be valid");
    NS_TEST_ASSERT_MSG_EQ_TOL(multiResult.totalGatewayCapacityBps,
                              10.0 + 25.0 + 12.0,
                              1e-9,
                              "Unexpected cross-domain total capacity");
    NS_TEST_ASSERT_MSG_EQ_TOL(multiResult.costEffectiveness,
                              45.0 / 47.0,
                              1e-9,
                              "Unexpected cross-domain cost effectiveness");
}
