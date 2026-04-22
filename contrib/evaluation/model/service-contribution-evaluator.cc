#include "service-contribution-evaluator.h"

#include "ns3/log.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("ServiceContributionEvaluator");

namespace
{

constexpr double EPSILON = 1e-9;

Vector
Subtract(const Vector& lhs, const Vector& rhs)
{
    return Vector(lhs.x - rhs.x, lhs.y - rhs.y, lhs.z - rhs.z);
}

double
Dot(const Vector& lhs, const Vector& rhs)
{
    return lhs.x * rhs.x + lhs.y * rhs.y + lhs.z * rhs.z;
}

double
Norm(const Vector& vector)
{
    return std::sqrt(Dot(vector, vector));
}

} // namespace

double
ServiceContributionEvaluator::CalculateServiceRevenue(const BusinessContributionInput& business)
{
    return std::max(0.0, business.priorityWeight) * std::max(0.0, business.carriedTraffic);
}

BusinessContributionBreakdown
ServiceContributionEvaluator::EvaluateBusinessByEffectiveProjection(
    const BusinessContributionInput& business)
{
    BusinessContributionBreakdown breakdown;
    breakdown.businessId = business.businessId;
    breakdown.serviceRevenue = CalculateServiceRevenue(business);

    const Vector endToEnd = Subtract(business.destinationPosition, business.sourcePosition);
    const double endToEndNorm = Norm(endToEnd);
    std::set<std::string> traversedConstellations;

    for (const auto& hop : business.hops)
    {
        const std::string attributedConstellation = ResolveAttributedConstellation(hop);
        if (attributedConstellation.empty())
        {
            continue;
        }

        traversedConstellations.insert(attributedConstellation);

        if (endToEndNorm <= EPSILON)
        {
            continue;
        }

        const Vector hopVector = Subtract(hop.toPosition, hop.fromPosition);
        const double projectedAdvance = Dot(hopVector, endToEnd) / endToEndNorm;
        breakdown.basisValueByConstellation[attributedConstellation] +=
            std::max(0.0, projectedAdvance);
    }

    double totalBasis = 0.0;
    for (const auto& [constellation, value] : breakdown.basisValueByConstellation)
    {
        totalBasis += value;
    }

    if (totalBasis <= EPSILON && !traversedConstellations.empty())
    {
        NS_LOG_WARN("Business " << business.businessId
                                << " has no positive effective projection; using equal split.");
        for (const auto& constellation : traversedConstellations)
        {
            breakdown.basisValueByConstellation[constellation] = 1.0;
        }
        totalBasis = static_cast<double>(traversedConstellations.size());
    }

    if (totalBasis <= EPSILON)
    {
        return breakdown;
    }

    for (const auto& [constellation, basisValue] : breakdown.basisValueByConstellation)
    {
        const double factor = basisValue / totalBasis;
        breakdown.allocationFactorByConstellation[constellation] = factor;
        breakdown.allocatedRevenueByConstellation[constellation] = factor * breakdown.serviceRevenue;
    }

    return breakdown;
}

ContributionRateResult
ServiceContributionEvaluator::EvaluateByEffectiveProjection(
    const std::vector<BusinessContributionInput>& businesses)
{
    ContributionRateResult result;

    for (const auto& business : businesses)
    {
        BusinessContributionBreakdown breakdown = EvaluateBusinessByEffectiveProjection(business);
        result.totalRevenue += breakdown.serviceRevenue;

        for (const auto& [constellation, revenue] : breakdown.allocatedRevenueByConstellation)
        {
            result.constellationRevenue[constellation] += revenue;
        }

        result.businessBreakdowns.push_back(std::move(breakdown));
    }

    if (result.totalRevenue <= EPSILON)
    {
        return result;
    }

    for (const auto& [constellation, revenue] : result.constellationRevenue)
    {
        result.constellationContributionRate[constellation] = revenue / result.totalRevenue;
    }

    return result;
}

std::string
ServiceContributionEvaluator::ResolveAttributedConstellation(const ContributionHop& hop)
{
    if (hop.fromConstellation.empty())
    {
        return hop.toConstellation;
    }

    if (hop.toConstellation.empty())
    {
        return hop.fromConstellation;
    }

    if (hop.fromConstellation == hop.toConstellation)
    {
        return hop.fromConstellation;
    }

    // Cross-domain forwarding is attributed to the downstream constellation.
    return hop.toConstellation;
}

} // namespace ns3
