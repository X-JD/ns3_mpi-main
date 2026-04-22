#include "ns3/core-module.h"
#include"ns3/gateway-parameter.h"

using namespace ns3;

TypeId
GatewayConfig::GetTypeId()
{
    static TypeId tid = TypeId("ns3::GatewayConfig")
        .SetParent<Object>()
        .SetGroupName("Satellite")
        .AddConstructor<GatewayConfig>()

        .AddAttribute("Uplink",
                      "Uplink bandwidth (bps)",
                      IntegerValue(1e6),
                      MakeIntegerAccessor(&GatewayConfig::GetUplink, &GatewayConfig::SetUplink),
                      MakeIntegerChecker<int>())

        .AddAttribute("Downlink",
                      "Downlink bandwidth (bps)",
                      IntegerValue(1e6),
                      MakeIntegerAccessor(&GatewayConfig::GetDownlink, &GatewayConfig::SetDownlink),
                      MakeIntegerChecker<int>())

        .AddAttribute("MinElevation",
                      "Minimum elevation angle (degrees)",
                      DoubleValue(10.0),
                      MakeDoubleAccessor(&GatewayConfig::GetMinElevation, &GatewayConfig::SetMinElevation),
                      MakeDoubleChecker<double>(0.0, 90.0))

        .AddAttribute("MaxElevation",
                      "Maximum elevation angle (degrees)",
                      DoubleValue(90.0),
                      MakeDoubleAccessor(&GatewayConfig::GetMaxElevation, &GatewayConfig::SetMaxElevation),
                      MakeDoubleChecker<double>(0.0, 90.0));

    return tid;
}
