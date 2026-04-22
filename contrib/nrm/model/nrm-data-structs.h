#ifndef NRM_DATA_STRUCTS_H
#define NRM_DATA_STRUCTS_H

#include "ns3/ipv4-address.h"
#include "ns3/nstime.h"
#include "ns3/vector.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>
#include <unordered_map> // Added for unordered_map

// Include nlohmann/json
#include <nlohmann/json.hpp>

namespace ns3
{

// Forward declaration for the serialization function
struct NrmInputData;
std::string SerializeNrmInputDataToJson(const NrmInputData& data);

// JSON conversion functions for ns3 types should be directly in the ns3 namespace

// For ns3::Vector
inline void
to_json(nlohmann::json& j, const Vector& v)
{
    j = nlohmann::json{{"x", v.x}, {"y", v.y}, {"z", v.z}};
}

inline void
from_json(const nlohmann::json& j, Vector& v)
{
    j.at("x").get_to(v.x);
    j.at("y").get_to(v.y);
    j.at("z").get_to(v.z);
}

// For ns3::Ipv4Address
inline void
to_json(nlohmann::json& j, const Ipv4Address& ip)
{
    std::stringstream ss;
    ip.Print(ss);
    j = ss.str();
}

inline void
from_json(const nlohmann::json& j, Ipv4Address& ip)
{
    ip = Ipv4Address(j.get<std::string>().c_str());
}

// For ns3::Time (converting to/from milliseconds as discussed)
inline void
to_json(nlohmann::json& j, const Time& t)
{
    j = t.GetMilliSeconds();
}

inline void
from_json(const nlohmann::json& j, Time& t)
{
    t = MilliSeconds(j.get<double>());
}

// 定义业务类型的枚举
enum BusinessType {
    UserToUser = 1,      // 用户之间的业务
    UserToGateway = 2,   // 用户到信关站的业务
    GatewayToUser = 3    // 信关站到用户的业务
};

struct NetworkLink {
    int LinkID;
    int ConnectedFrom;
    int ConnectedTo;
    double TotalBandwidth;
    double RemainingBandwidth;
};

struct UserConnection {
    int UserID;
    int ConnectedSatellite;
    double UplinkSlotsUsed;
    double DownlinkSlotsUsed;
};

struct NetworkResources {
    std::map<int, NetworkLink> Links;
    std::map<int, UserConnection> UserConnections;
    std::map<int, std::vector<std::pair<int, double>>> Graph;
};

struct Business {
    int BusinessID;
    int SourceUserID;
    int DestinationUserID;
    double RequiredBandwidth;
    double Weight;
    double UplinkRatio;
    double DownlinkRatio;
    BusinessType Type;
};

struct NrmInputData {
    NetworkResources Resources;
    std::vector<Business> Businesses;
};

// 定义 AcceptedBusinessesData 结构体
struct AcceptedBusinessesData
{
    std::unordered_map<int, std::vector<int>> businesses;
};

// JSON 序列化支持
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(NetworkLink, LinkID, ConnectedFrom, ConnectedTo, TotalBandwidth, RemainingBandwidth)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(UserConnection, UserID, ConnectedSatellite, UplinkSlotsUsed, DownlinkSlotsUsed)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(NetworkResources, Links, UserConnections, Graph)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Business, BusinessID, SourceUserID, DestinationUserID, RequiredBandwidth, Weight, UplinkRatio, DownlinkRatio, Type)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(NrmInputData, Resources, Businesses)

inline void to_json(nlohmann::json& j, const AcceptedBusinessesData& data)
{
    j = nlohmann::json{{"businesses", data.businesses}};
}

inline void from_json(const nlohmann::json& j, AcceptedBusinessesData& data)
{
    j.at("businesses").get_to(data.businesses);
}

} // namespace ns3

#endif // NRM_DATA_STRUCTS_H