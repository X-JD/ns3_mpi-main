#include "ns3/core-module.h"
#include"ns3/user-parameter.h"
#include <fstream>
#include <sstream>
using namespace ns3;

TypeId
UserConfig::GetTypeId()
{
  static TypeId tid = TypeId("ns3::UserConfig")
    .SetParent<Object>()
    .SetGroupName("Satellite")
    .AddConstructor<UserConfig>()

    .AddAttribute("Uplink",
                  "Uplink bandwidth (bps)",
                  IntegerValue(1000000),
                  MakeIntegerAccessor(&UserConfig::GetUplink, &UserConfig::SetUplink),
                  MakeIntegerChecker<int>())

    .AddAttribute("Downlink",
                  "Downlink bandwidth (bps)",
                  IntegerValue(1000000),
                  MakeIntegerAccessor(&UserConfig::GetDownlink, &UserConfig::SetDownlink),
                  MakeIntegerChecker<int>())

    .AddAttribute("MinElevation",
                  "Minimum elevation angle (degrees)",
                  DoubleValue(10.0),
                  MakeDoubleAccessor(&UserConfig::GetMinElevation, &UserConfig::SetMinElevation),
                  MakeDoubleChecker<double>(0.0, 90.0))

    .AddAttribute("MaxElevation",
                  "Maximum elevation angle (degrees)",
                  DoubleValue(90.0),
                  MakeDoubleAccessor(&UserConfig::GetMaxElevation, &UserConfig::SetMaxElevation),
                  MakeDoubleChecker<double>(0.0, 90.0))

    .AddAttribute("InterferenceGEO",
                  "Interference avoidance angle for GEO (degrees)",
                  DoubleValue(0.0),
                  MakeDoubleAccessor(&UserConfig::GetInterferenceGEO, &UserConfig::SetInterferenceGEO),
                  MakeDoubleChecker<double>(0.0, 90.0))

    .AddAttribute("RangeMin",
                  "Uniform range min value",
                  IntegerValue(10),
                  MakeIntegerAccessor(&UserConfig::GetRangeMin, &UserConfig::SetRangeMin),
                  MakeIntegerChecker<int>())

    .AddAttribute("RangeMax",
                  "Uniform range max value",
                  IntegerValue(100),
                  MakeIntegerAccessor(&UserConfig::GetRangeMax, &UserConfig::SetRangeMax),
                  MakeIntegerChecker<int>())

    .AddAttribute("MinLongitude",
                  "Minimum longitude of region",
                  DoubleValue(-180.0),
                  MakeDoubleAccessor(&UserConfig::GetMinLongitude, &UserConfig::SetMinLongitude),
                  MakeDoubleChecker<double>(-180.0, 180.0))

    .AddAttribute("MaxLongitude",
                  "Maximum longitude of region",
                  DoubleValue(180.0),
                  MakeDoubleAccessor(&UserConfig::GetMaxLongitude, &UserConfig::SetMaxLongitude),
                  MakeDoubleChecker<double>(-180.0, 180.0))

    .AddAttribute("MinLatitude",
                  "Minimum latitude of region",
                  DoubleValue(-60.0),
                  MakeDoubleAccessor(&UserConfig::GetMinLatitude, &UserConfig::SetMinLatitude),
                  MakeDoubleChecker<double>(-90.0, 90.0))

    .AddAttribute("MaxLatitude",
                  "Maximum latitude of region",
                  DoubleValue(60.0),
                  MakeDoubleAccessor(&UserConfig::GetMaxLatitude, &UserConfig::SetMaxLatitude),
                  MakeDoubleChecker<double>(-90.0, 90.0))

    .AddAttribute("TotalUser",
                  "Total number of users",
                  UintegerValue(5),
                  MakeUintegerAccessor(&UserConfig::GetTotalUser, &UserConfig::SetTotalUser),
                  MakeUintegerChecker<uint32_t>());

  return tid;
}

void UserConfig::LoadUserLocations(const std::string& filename) {
    std::ifstream infile(filename);
    if (!infile.is_open()) {
        std::cerr << "无法打开用户位置文件: " << filename << std::endl;
        return;
    }
    
    // 清空现有位置信息
    userPositions.clear();
    
    std::string line;
    // 读取每个用户的位置（每行一个用户，格式：x,y,z）
    while (std::getline(infile, line)) {
        if (line.empty()) continue;
        std::istringstream pos_iss(line);
        double x, y, z;
        char c1, c2;
        if (pos_iss >> x >> c1 >> y >> c2 >> z) {
            userPositions.emplace_back(std::vector<double>{x, y, z});
        }
    }
    
    // 更新用户总数为位置数量
    totalUser = userPositions.size();
    
    std::cout << "成功加载 " << totalUser << " 个用户位置" << std::endl;
}