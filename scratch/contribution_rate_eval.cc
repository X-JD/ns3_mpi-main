#include "ns3/core-module.h"
#include "ns3/evaluation-module.h"

#include <iomanip>
#include <iostream>

using namespace ns3;

int
main(int argc, char* argv[])
{
    CommandLine cmd(__FILE__);
    cmd.Parse(argc, argv);

    std::vector<BusinessContributionInput> businesses;

    BusinessContributionInput business1;
    business1.businessId = 101;
    business1.priorityWeight = 2.0;
    business1.carriedTraffic = 12.0;
    business1.sourcePosition = Vector(0.0, 0.0, 0.0);
    business1.destinationPosition = Vector(12.0, 0.0, 0.0);
    business1.hops = {
        {1, 101, "", "LEO-A", Vector(0.0, 0.0, 0.0), Vector(2.0, 0.0, 0.0)},
        {101, 102, "LEO-A", "LEO-A", Vector(2.0, 0.0, 0.0), Vector(6.0, 0.0, 0.0)},
        {102, 201, "LEO-A", "MEO-B", Vector(6.0, 0.0, 0.0), Vector(12.0, 0.0, 0.0)},
        {201, 2, "MEO-B", "", Vector(12.0, 0.0, 0.0), Vector(12.0, 0.0, 0.0)},
    };
    businesses.push_back(business1);

    BusinessContributionInput business2;
    business2.businessId = 102;
    business2.priorityWeight = 1.5;
    business2.carriedTraffic = 8.0;
    business2.sourcePosition = Vector(0.0, 0.0, 0.0);
    business2.destinationPosition = Vector(8.0, 6.0, 0.0);
    business2.hops = {
        {3, 103, "", "LEO-A", Vector(0.0, 0.0, 0.0), Vector(3.0, 2.0, 0.0)},
        {103, 202, "LEO-A", "MEO-B", Vector(3.0, 2.0, 0.0), Vector(8.0, 6.0, 0.0)},
        {202, 4, "MEO-B", "", Vector(8.0, 6.0, 0.0), Vector(8.0, 6.0, 0.0)},
    };
    businesses.push_back(business2);

    const ContributionRateResult result =
        ServiceContributionEvaluator::EvaluateByEffectiveProjection(businesses);

    std::cout << std::fixed << std::setprecision(6);
    std::cout << "TotalRevenue: " << result.totalRevenue << '\n';

    std::cout << "ConstellationRevenue:" << '\n';
    for (const auto& [constellation, revenue] : result.constellationRevenue)
    {
        std::cout << "  " << constellation << ": " << revenue << '\n';
    }

    std::cout << "ConstellationContributionRate:" << '\n';
    for (const auto& [constellation, rate] : result.constellationContributionRate)
    {
        std::cout << "  " << constellation << ": " << rate << '\n';
    }

    std::cout << "BusinessBreakdown:" << '\n';
    for (const auto& business : result.businessBreakdowns)
    {
        std::cout << "  Business " << business.businessId << " revenue=" << business.serviceRevenue
                  << '\n';
        for (const auto& [constellation, factor] : business.allocationFactorByConstellation)
        {
            const double allocated = business.allocatedRevenueByConstellation.at(constellation);
            const double basis = business.basisValueByConstellation.at(constellation);
            std::cout << "    " << constellation << " basis=" << basis << " beta=" << factor
                      << " allocated=" << allocated << '\n';
        }
    }

    return 0;
}
