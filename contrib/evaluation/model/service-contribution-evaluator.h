#ifndef SERVICE_CONTRIBUTION_EVALUATOR_H
#define SERVICE_CONTRIBUTION_EVALUATOR_H

#include "ns3/vector.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ns3
{

enum class ContributionBasis
{
    EFFECTIVE_PROJECTION_ADVANCE
};

struct ContributionHop
{
    uint32_t fromNodeId{0};
    uint32_t toNodeId{0};
    std::string fromConstellation;
    std::string toConstellation;
    Vector fromPosition{0.0, 0.0, 0.0};
    Vector toPosition{0.0, 0.0, 0.0};
};

struct BusinessContributionInput
{
    uint32_t businessId{0};
    double priorityWeight{0.0};
    double carriedTraffic{0.0};
    Vector sourcePosition{0.0, 0.0, 0.0};
    Vector destinationPosition{0.0, 0.0, 0.0};
    std::vector<ContributionHop> hops;
};

struct BusinessContributionBreakdown
{
    uint32_t businessId{0};
    double serviceRevenue{0.0};
    std::map<std::string, double> basisValueByConstellation;
    std::map<std::string, double> allocationFactorByConstellation;
    std::map<std::string, double> allocatedRevenueByConstellation;
};

struct ContributionRateResult
{
    ContributionBasis basis{ContributionBasis::EFFECTIVE_PROJECTION_ADVANCE};
    double totalRevenue{0.0};
    std::map<std::string, double> constellationRevenue;
    std::map<std::string, double> constellationContributionRate;
    std::vector<BusinessContributionBreakdown> businessBreakdowns;
};

class ServiceContributionEvaluator
{
  public:
    static double CalculateServiceRevenue(const BusinessContributionInput& business);

    static BusinessContributionBreakdown
    EvaluateBusinessByEffectiveProjection(const BusinessContributionInput& business);

    static ContributionRateResult
    EvaluateByEffectiveProjection(const std::vector<BusinessContributionInput>& businesses);

  private:
    static std::string ResolveAttributedConstellation(const ContributionHop& hop);
};

} // namespace ns3

#endif // SERVICE_CONTRIBUTION_EVALUATOR_H
