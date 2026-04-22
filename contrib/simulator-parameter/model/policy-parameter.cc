#include "ns3/core-module.h"
#include"ns3/policy-parameter.h"

using namespace ns3;

TypeId
PolicyConfig::GetTypeId()
{
    static TypeId tid = TypeId("ns3::PolicyConfig")
        .SetParent<Object>()
        .SetGroupName("Satellite")
        .AddConstructor<PolicyConfig>()

        .AddAttribute("IntraDomainRouting",
                      "Intra-domain routing algorithm: min_hops, min_delay, max_profit_single",
                      StringValue("min_hops"),
                      MakeStringAccessor(&PolicyConfig::SetIntraDomainRouting,
                                         &PolicyConfig::GetIntraDomainRouting),
                      MakeStringChecker())

        .AddAttribute("InterDomainRouting",
                      "Inter-domain routing algorithm: min_hops, min_delay, nearest_gateway, max_profit_multi",
                      StringValue("min_hops"),
                      MakeStringAccessor(&PolicyConfig::SetInterDomainRouting,
                                         &PolicyConfig::GetInterDomainRouting),
                      MakeStringChecker())

        .AddAttribute("GatewayScheduling",
                      "Gateway scheduling strategy: longest_visible, nearest_distance, max_profit_scheduling",
                      StringValue("nearest_distance"),
                      MakeStringAccessor(&PolicyConfig::SetGatewayScheduling,
                                         &PolicyConfig::GetGatewayScheduling),
                      MakeStringChecker())

        .AddAttribute("QueueScheduling",
                      "Queue scheduling strategy: WFQ, PQ, FFQ",
                      StringValue("WFQ"),
                      MakeStringAccessor(&PolicyConfig::SetQueueScheduling,
                                         &PolicyConfig::GetQueueScheduling),
                      MakeStringChecker());

    return tid;
}
