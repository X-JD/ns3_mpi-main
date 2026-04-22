#include "ns3/core-module.h"
#include"ns3/business-parameter.h"

using namespace ns3;

TypeId
BusinessConfig::GetTypeId(void)
{
    static TypeId tid = TypeId("ns3::BusinessConfig")
        .SetParent<Object>()
        .SetGroupName("Satellite")
        .AddConstructor<BusinessConfig>()

        .AddAttribute("Type",
                      "Business type identifier",
                      IntegerValue(0),
                      MakeIntegerAccessor(&BusinessConfig::GetType, &BusinessConfig::SetType),
                      MakeIntegerChecker<int>())

        .AddAttribute("Ratio",
                      "Resource ratio for this traffic class (0 ~ 1)",
                      DoubleValue(0.5),
                      MakeDoubleAccessor(&BusinessConfig::GetRatio, &BusinessConfig::SetRatio),
                      MakeDoubleChecker<double>(0.0, 1.0))

        .AddAttribute("MaxDelay",
                      "Maximum allowed delay (ms)",
                      IntegerValue(100),
                      MakeIntegerAccessor(&BusinessConfig::GetMaxDelay, &BusinessConfig::SetMaxDelay),
                      MakeIntegerChecker<int>())

        .AddAttribute("MaxJitter",
                      "Maximum allowed jitter (ms)",
                      IntegerValue(20),
                      MakeIntegerAccessor(&BusinessConfig::GetMaxJitter, &BusinessConfig::SetMaxJitter),
                      MakeIntegerChecker<int>())

        .AddAttribute("LossRate",
                      "Maximum allowed packet loss rate (0 ~ 1)",
                      DoubleValue(0.01),
                      MakeDoubleAccessor(&BusinessConfig::GetLossRate, &BusinessConfig::SetLossRate),
                      MakeDoubleChecker<double>(0.0, 1.0));

    return tid;
}

