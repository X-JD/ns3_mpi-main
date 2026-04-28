#include "business-manager-helper.h"

#include "ns3/internet-module.h"
#include "ns3/mobility-module.h"
#include "ns3/mpi-interface.h"
#include "ns3/on-off-helper.h"
#include "ns3/packet-sink-helper.h"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <mpi.h>
#include <numeric>
#include <random>
#include <sstream>
#include <cctype>
#include <unordered_set>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("BusinessManagerHelper");

namespace
{

std::string
Trim(const std::string& s)
{
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos)
    {
        return "";
    }
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

std::vector<std::string>
SplitString(const std::string& input, char delimiter)
{
    std::vector<std::string> parts;
    std::stringstream ss(input);
    std::string part;
    while (std::getline(ss, part, delimiter))
    {
        parts.push_back(Trim(part));
    }
    return parts;
}

bool
ParseBusinessWindows(const std::string& windowsToken, std::vector<uint32_t>& schedule)
{
    schedule.clear();
    std::stringstream ss(windowsToken);
    std::string segment;
    while (std::getline(ss, segment, ','))
    {
        segment = Trim(segment);
        if (segment.empty())
        {
            continue;
        }
        size_t dash = segment.find('-');
        if (dash == std::string::npos)
        {
            return false;
        }
        std::string startStr = Trim(segment.substr(0, dash));
        std::string stopStr = Trim(segment.substr(dash + 1));
        if (startStr.empty() || stopStr.empty())
        {
            return false;
        }
        int64_t start = 0;
        int64_t stop = 0;
        try
        {
            start = std::stoll(startStr);
            stop = std::stoll(stopStr);
        }
        catch (const std::exception&)
        {
            return false;
        }
        if (start < 0 || stop <= start)
        {
            return false;
        }
        schedule.push_back(static_cast<uint32_t>(start));
        schedule.push_back(static_cast<uint32_t>(stop));
    }
    return !schedule.empty() && (schedule.size() % 2 == 0);
}

bool
ParseSizedToken(const std::string& token,
                const std::string& expectedUnit,
                double& value,
                std::string& normalizedUnit)
{
    std::string trimmed = Trim(token);
    if (trimmed.empty())
    {
        return false;
    }

    size_t splitPos = 0;
    while (splitPos < trimmed.size() &&
           (std::isdigit(static_cast<unsigned char>(trimmed[splitPos])) || trimmed[splitPos] == '.'))
    {
        ++splitPos;
    }
    if (splitPos == 0 || splitPos == trimmed.size())
    {
        return false;
    }

    try
    {
        value = std::stod(trimmed.substr(0, splitPos));
    }
    catch (const std::exception&)
    {
        return false;
    }

    normalizedUnit = trimmed.substr(splitPos);
    std::transform(normalizedUnit.begin(),
                   normalizedUnit.end(),
                   normalizedUnit.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return normalizedUnit == expectedUnit;
}

bool
ParseDataAmountMbit(const std::string& token, double& amountMbit)
{
    std::string unit;
    return ParseSizedToken(token, "mbit", amountMbit, unit);
}

bool
ParseRateMbps(const std::string& token, double& rateMbps)
{
    std::string unit;
    return ParseSizedToken(token, "mbps", rateMbps, unit);
}

bool
ResolveRoutingNodeToken(const std::string& token,
                        uint32_t satelliteCount,
                        uint32_t userCount,
                        uint32_t gatewayCount,
                        int& nodeIndex)
{
    std::string trimmed = Trim(token);
    if (trimmed.size() < 3)
    {
        return false;
    }

    if (trimmed.rfind("YG", 0) == 0)
    {
        int satelliteNumber = 0;
        try
        {
            satelliteNumber = std::stoi(trimmed.substr(2));
        }
        catch (const std::exception&)
        {
            return false;
        }
        if (satelliteNumber <= 0 || satelliteNumber > static_cast<int>(satelliteCount))
        {
            return false;
        }
        nodeIndex = satelliteNumber - 1;
        return true;
    }

    if (trimmed.rfind("GW", 0) == 0)
    {
        int gatewayNumber = 0;
        try
        {
            gatewayNumber = std::stoi(trimmed.substr(2));
        }
        catch (const std::exception&)
        {
            return false;
        }
        if (gatewayNumber <= 0 || gatewayNumber > static_cast<int>(gatewayCount))
        {
            return false;
        }
        nodeIndex = static_cast<int>(satelliteCount + userCount + gatewayNumber - 1);
        return true;
    }

    return false;
}

} // namespace

BusinessManagerHelper::BusinessManagerHelper()
    : m_highPriorityRatio(0.2),
      m_qosRatio(0.5),
      m_bestEffortRatio(0.3),
      m_highPriorityWeight(20.0),
      m_highPriorityMinBandwidth(40.0),
      m_highPriorityMaxBandwidth(60.0),
      m_gen(230)
{
    // 默认QoS子类型比例
    m_qosSubtypeRatios = {{Command, 0.2},
                          {File, 0.2},
                          {Streaming, 0.2},
                          {Interactive, 0.2},
                          {RemoteControl, 0.2}};
    // 默认带宽
    m_qosDefaultBandwidth = {{File, 15.0},
                             {Streaming, 15.0},
                             {Command, 2.0},
                             {Interactive, 5.0},
                             {RemoteControl, 10.0}};
    // 默认双向带宽（Interactive 和 RemoteControl）
    m_qosUplinkBandwidth = {{Interactive, 5.0},      // Interactive 上行 5Mbps
                            {RemoteControl, 0.01}};   // RemoteControl 上行 10kbps
    m_qosDownlinkBandwidth = {{Interactive, 5.0},    // Interactive 下行 5Mbps
                              {RemoteControl, 0.1}};  // RemoteControl 下行 100kbps
    // 默认业务权重
    m_qosWeights = {{Command, 2.0},
                    {File, 1.0},
                    {Streaming, 3.0},
                    {Interactive, 4.0},
                    {RemoteControl, 5.0}};
}

void
BusinessManagerHelper::SetBusinessRatios(double highPriorityRatio,
                                         double qosRatio,
                                         double bestEffortRatio)
{
    m_highPriorityRatio = highPriorityRatio;
    m_qosRatio = qosRatio;
    m_bestEffortRatio = bestEffortRatio;
}

void
BusinessManagerHelper::SetBusinessRatios(double highPriorityRatio, double qosRatio)
{
    m_highPriorityRatio = highPriorityRatio;
    m_qosRatio = qosRatio;
    m_bestEffortRatio = 0.0; // 尽力而为默认为0
}

void
BusinessManagerHelper::SetQoSSubtypeRatios(
    const std::map<QoSBusinessSubtype, double>& subtypeRatios)
{
    m_qosSubtypeRatios = subtypeRatios;
}

void
BusinessManagerHelper::SetQoSDefaultBandwidth(QoSBusinessSubtype subtype, double bandwidthMbps)
{
    m_qosDefaultBandwidth[subtype] = bandwidthMbps;
}

void
BusinessManagerHelper::SetQoSDefaultBandwidthBidirectional(QoSBusinessSubtype subtype, 
                                                            double uplinkBandwidthMbps, 
                                                            double downlinkBandwidthMbps)
{
    m_qosUplinkBandwidth[subtype] = uplinkBandwidthMbps;
    m_qosDownlinkBandwidth[subtype] = downlinkBandwidthMbps;
}

void
BusinessManagerHelper::SetBusinessWeights(double highPriorityWeight, double fileWeight,
                                         double streamingWeight, double commandWeight, 
                                         double interactiveWeight, double remoteControlWeight)
{
    m_highPriorityWeight = highPriorityWeight;
    m_qosWeights[File] = fileWeight;
    m_qosWeights[Streaming] = streamingWeight;
    m_qosWeights[Command] = commandWeight;
    m_qosWeights[Interactive] = interactiveWeight;  
    m_qosWeights[RemoteControl] = remoteControlWeight;
}

void
BusinessManagerHelper::SetHighPriorityBandwidth(double minBandwidthMbps, double maxBandwidthMbps)
{
    m_highPriorityMinBandwidth = minBandwidthMbps;
    m_highPriorityMaxBandwidth = maxBandwidthMbps;
}

void
BusinessManagerHelper::SetUserPositions(const std::vector<Vector>& userPositions)
{
    m_userPositions = userPositions;
    m_hasUserPositions = true;
}

void
BusinessManagerHelper::ExtractUserPositionsFromNodes(const NodeContainer& users)
{
    m_userPositions.clear();
    for (uint32_t i = 0; i < users.GetN(); i++)
    {
        Vector pos = users.Get(i)->GetObject<MobilityModel>()->GetPosition();
        m_userPositions.push_back(pos);
    }
    m_hasUserPositions = true;
    std::cout << "[业务生成器] 从NodeContainer中提取了 " << m_userPositions.size() << " 个用户位置信息" << std::endl;
}

double
BusinessManagerHelper::CalculateUserDistance(int user1Index, int user2Index) const
{
    if (!m_hasUserPositions || 
        user1Index < 0 || user1Index >= static_cast<int>(m_userPositions.size()) ||
        user2Index < 0 || user2Index >= static_cast<int>(m_userPositions.size()))
    {
        return 0.0; // 如果没有位置信息或索引无效，返回0
    }
    
    const Vector& pos1 = m_userPositions[user1Index];
    const Vector& pos2 = m_userPositions[user2Index];
    
    // 计算欧几里得距离
    double dx = pos1.x - pos2.x;
    double dy = pos1.y - pos2.y;
    double dz = pos1.z - pos2.z;
    
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

std::pair<int, int>
BusinessManagerHelper::GenerateUserToUserPair(int userStartID, uint32_t numUsers, double minDistanceKm)
{
    const double minDistanceM = minDistanceKm * 1000.0; // 转换为米
    const uint32_t maxAttempts = 1000; // 最大尝试次数，避免无限循环
    
    int src = userStartID + m_gen() % numUsers;
    int dst;
    uint32_t attempts = 0;
    
    do
    {
        dst = userStartID + m_gen() % numUsers;
        attempts++;
        
        // 如果尝试次数过多，降低距离要求
        if (attempts > maxAttempts)
        {
            std::cerr << "[业务生成器] 警告：无法找到满足" << minDistanceKm 
                      << "km距离约束的用户对，使用当前选择。" << std::endl;
            break;
        }
        
        // 如果选择了不同的用户，检查距离约束
        if (dst != src && m_hasUserPositions)
        {
            // 将全局ID转换为用户索引
            int srcIndex = src - userStartID;
            int dstIndex = dst - userStartID;
            
            double distance = CalculateUserDistance(srcIndex, dstIndex);
            if (distance >= minDistanceM)
            {
                break; // 满足距离约束
            }
        }
        else if (dst != src && !m_hasUserPositions)
        {
            // 如果没有位置信息，直接使用不同的用户
            break;
        }
    } while (dst == src || attempts < maxAttempts);
    
    return std::make_pair(src, dst);
}

std::vector<BusinessExt>
BusinessManagerHelper::GenerateBusinesses(uint32_t numBusinesses,
                                          uint32_t numSatellites,
                                          uint32_t numUsers,
                                          uint32_t numGateways,
                                          double ratioU2U,
                                          double ratioU2G,
                                          double ratioG2U)
{
    std::vector<BusinessExt> businesses;
    if (numSatellites <= 0 || numUsers <= 0 || numGateways <= 0 || numBusinesses == 0)
    {
        std::cerr << "[业务生成器] 输入参数无效，无法生成业务。" << std::endl;
        return businesses;
    }
    double sumType = m_highPriorityRatio + m_qosRatio + m_bestEffortRatio;
    if (std::abs(sumType - 1.0) > 1e-6)
    {
        std::cerr << "[业务生成器] 三大业务类型比例之和应为1。" << std::endl;
        return businesses;
    }
    double sumLabel = ratioU2U + ratioU2G + ratioG2U;
    if (std::abs(sumLabel - 1.0) > 1e-6)
    {
        std::cerr << "[业务生成器] U2U/U2G/G2U比例之和应为1。" << std::endl;
        return businesses;
    }
    // 计算每类业务数量
    uint32_t numHigh = static_cast<uint32_t>(numBusinesses * m_highPriorityRatio);
    uint32_t numQoS = static_cast<uint32_t>(numBusinesses * m_qosRatio);
    uint32_t numBest = numBusinesses - numHigh - numQoS;
    // QoS子类型分布 - 按比例严格分配
    std::vector<QoSBusinessSubtype> qosSubtypes = {Command,
                                                   File,
                                                   Streaming,
                                                   Interactive,
                                                   RemoteControl};
    
    // 计算每种QoS子类型的精确业务数量
    std::map<QoSBusinessSubtype, uint32_t> qosSubtypeCounts;
    uint32_t remainingQoS = numQoS;
    
    for (size_t i = 0; i < qosSubtypes.size(); ++i)
    {
        QoSBusinessSubtype subtype = qosSubtypes[i];
        double ratio = m_qosSubtypeRatios[subtype];
        uint32_t count = static_cast<uint32_t>(numQoS * ratio);
        
        // 最后一个子类型分配剩余的所有业务，确保总数正确
        if (i == qosSubtypes.size() - 1)
        {
            count = remainingQoS;
        }
        else
        {
            remainingQoS -= count;
        }
        
        qosSubtypeCounts[subtype] = count;
    }
    // 业务标签分布
    std::vector<double> labelRatios = {ratioU2U, ratioU2G, ratioG2U};
    std::discrete_distribution<> labelDist(labelRatios.begin(), labelRatios.end());
    int userStartID = numSatellites;
    int gatewayStartID = numSatellites + numUsers;
    uint32_t flowID = 0;
    uint32_t businessID = 0;
    // 高优先级业务
    for (uint32_t i = 0; i < numHigh; ++i)
    {
        int label = labelDist(m_gen);
        BusinessType type = static_cast<BusinessType>(label + 1); // 1:U2U 2:U2G 3:G2U
        int src = -1, dst = -1;
        if (type == UserToUser)
        {
            auto pair = GenerateUserToUserPair(userStartID, numUsers);
            src = pair.first;
            dst = pair.second;
        }
        else if (type == UserToGateway)
        {
            src = userStartID + m_gen() % numUsers;
            dst = gatewayStartID + m_gen() % numGateways;
        }
        else if (type == GatewayToUser)
        {
            src = gatewayStartID + m_gen() % numGateways;
            dst = userStartID + m_gen() % numUsers;
        }
        // 高优先级业务带宽，使用配置的最小和最大带宽
        double bandwidthRange = m_highPriorityMaxBandwidth - m_highPriorityMinBandwidth;
        double bw = m_highPriorityMinBandwidth + (m_gen() % (static_cast<uint32_t>(bandwidthRange) + 1));
        BusinessExt b = {static_cast<int>(flowID), // 流ID（原来的BusinessID字段）
                         static_cast<int>(businessID),
                         src,
                         dst,
                         bw,
                         m_highPriorityWeight,
                         0.0,
                         0.0,
                         type,
                         HighPriority,
                         0,
                         Command,
                         -1};
        flowID++;
        businesses.push_back(b);
        businessID++; // 每个高优先级业务占用一个业务ID
    }
    // QoS保障业务 - 按子类型严格分配
    for (const auto& subtype : qosSubtypes)
    {
        uint32_t subtypeCount = qosSubtypeCounts[subtype];
        
        for (uint32_t i = 0; i < subtypeCount; ++i)
        {
            int label = labelDist(m_gen);
            BusinessType type = static_cast<BusinessType>(label + 1);
            int src = -1, dst = -1;
            if (type == UserToUser)
            {
                auto pair = GenerateUserToUserPair(userStartID, numUsers);
                src = pair.first;
                dst = pair.second;
            }
            else if (type == UserToGateway)
            {
                src = userStartID + m_gen() % numUsers;
                dst = gatewayStartID + m_gen() % numGateways;
            }
            else if (type == GatewayToUser)
            {
                src = gatewayStartID + m_gen() % numGateways;
                dst = userStartID + m_gen() % numUsers;
            }
            int qosLevel = 1 + (m_gen() % 6); // 1~6级优先级

            double bw = m_qosDefaultBandwidth[subtype];
        if (subtype == Interactive && type == UserToUser)
        {
            // 实时交互类，生成两个业务（A->B和B->A），Subtype仍为Interactive，PairID相同，共享业务ID
            // 使用双向带宽配置（如果有）
            double uplinkBw = m_qosUplinkBandwidth.count(subtype) > 0 ? m_qosUplinkBandwidth[subtype] : bw;
            double downlinkBw = m_qosDownlinkBandwidth.count(subtype) > 0 ? m_qosDownlinkBandwidth[subtype] : bw;
            
            int pairId = static_cast<int>(businessID);
            int currentBusinessID = static_cast<int>(businessID);
            // A->B (下行)
            BusinessExt b1 = {static_cast<int>(flowID),
                              currentBusinessID,
                              src,
                              dst,
                              downlinkBw,
                              m_qosWeights[Interactive],
                              0.0,
                              0.0,
                              UserToUser,
                              QoSGuaranteed,
                              qosLevel,
                              Interactive,
                              pairId};
            flowID++;
            // B->A (上行)
            BusinessExt b2 = {static_cast<int>(flowID),
                              currentBusinessID,
                              dst,
                              src,
                              uplinkBw,
                              m_qosWeights[Interactive],
                              0.0,
                              0.0,
                              UserToUser,
                              QoSGuaranteed,
                              qosLevel,
                              Interactive,
                              pairId};
            flowID++;
            businesses.push_back(b1);
            businesses.push_back(b2);
            businessID++; // 一个双向业务占用一个业务ID
        }
        else if (subtype == RemoteControl && type == UserToUser)
        {
            // 远程操控类，生成两个业务（A->B下行100kbps，B->A上行10kbps），Subtype均为RemoteControl，PairID相同，共享业务ID
            // 使用双向带宽配置（如果有）
            double uplinkBw = m_qosUplinkBandwidth.count(subtype) > 0 ? m_qosUplinkBandwidth[subtype] : 0.01;
            double downlinkBw = m_qosDownlinkBandwidth.count(subtype) > 0 ? m_qosDownlinkBandwidth[subtype] : 0.1;
            
            int pairId = static_cast<int>(businessID);
            int currentBusinessID = static_cast<int>(businessID);
            // A->B（下行）
            BusinessExt b1 = {static_cast<int>(flowID),
                              currentBusinessID,
                              src,
                              dst,
                              downlinkBw,
                              m_qosWeights[RemoteControl],
                              0.0,
                              0.0,
                              UserToUser,
                              QoSGuaranteed,
                              qosLevel,
                              RemoteControl,
                              pairId};
            flowID++;
            // B->A（上行）
            BusinessExt b2 = {static_cast<int>(flowID),
                              currentBusinessID,
                              dst,
                              src,
                              uplinkBw,
                              m_qosWeights[RemoteControl],
                              0.0,
                              0.0,
                              UserToUser,
                              QoSGuaranteed,
                              qosLevel,
                              RemoteControl,
                              pairId};
            flowID++;
            businesses.push_back(b1);
            businesses.push_back(b2);
            businessID++; // 一个双向业务占用一个业务ID
        }
        else if (subtype == File)
        {
            BusinessExt b = {static_cast<int>(flowID), // 流ID（原来的BusinessID字段）
                             static_cast<int>(businessID),
                             src,
                             dst,
                             bw,
                             m_qosWeights[File],
                             0.0,
                             0.0,
                             type,
                             QoSGuaranteed,
                             qosLevel,
                             subtype,
                             -1}; // 业务ID
            flowID++;
            businesses.push_back(b);
            businessID++; // 每个QoS业务占用一个业务ID
        }
        else if (subtype == Streaming)
        {
            BusinessExt b = {static_cast<int>(flowID), // 流ID（原来的BusinessID字段）
                             static_cast<int>(businessID),
                             src,
                             dst,
                             bw,
                             m_qosWeights[Streaming],
                             0.0,
                             0.0,
                             type,
                             QoSGuaranteed,
                             qosLevel,
                             subtype,
                             -1}; // 业务ID
            flowID++;
            businesses.push_back(b);
            businessID++; // 每个QoS业务占用一个业务ID
        }
        else if (subtype == Command)
        {
            BusinessExt b = {static_cast<int>(flowID), // 流ID（原来的BusinessID字段）
                             static_cast<int>(businessID),
                             src,
                             dst,
                             bw,
                             m_qosWeights[Command],
                             0.0,
                             0.0,
                              type,
                              QoSGuaranteed,
                              qosLevel,
                              subtype,
                              -1}; // 业务ID
            flowID++;
            businesses.push_back(b);
            businessID++; // 每个QoS业务占用一个业务ID
        }
        }
    }
    // 尽力而为业务
    for (uint32_t i = 0; i < numBest; ++i)
    {
        int label = labelDist(m_gen);
        BusinessType type = static_cast<BusinessType>(label + 1);
        int src = -1, dst = -1;
        if (type == UserToUser)
        {
            auto pair = GenerateUserToUserPair(userStartID, numUsers);
            src = pair.first;
            dst = pair.second;
        }
        else if (type == UserToGateway)
        {
            src = userStartID + m_gen() % numUsers;
            dst = gatewayStartID + m_gen() % numGateways;
        }
        else if (type == GatewayToUser)
        {
            src = gatewayStartID + m_gen() % numGateways;
            dst = userStartID + m_gen() % numUsers;
        }
        double bw = 1.0 + (m_gen() % 10);          // 尽力而为业务带宽1~10Mbps
        BusinessExt b = {static_cast<int>(flowID), // 流ID（原来的BusinessID字段）
                         static_cast<int>(businessID),
                         src,
                         dst,
                         bw,
                         1.0,
                         0.0,
                         0.0,
                         type,
                         BestEffort,
                         0,
                         Command,
                         -1}; // 业务ID
        flowID++;
        businesses.push_back(b);
        businessID++; // 每个尽力而为业务占用一个业务ID
    }

    // 按源节点ID对业务进行分类
    int totalSources = numUsers + numGateways + numSatellites;
    m_businesses_per_src.assign(totalSources, std::vector<BusinessExt>());

    // 清空并保存所有业务到m_allBusinesses
    m_allBusinesses.clear();
    for (const auto& b : businesses)
    {
        if (b.SourceUserID >= 0 && b.SourceUserID < totalSources)
        {
            m_businesses_per_src[b.SourceUserID].push_back(b);
        }
        // 保存到m_allBusinesses映射中，使用流ID作为键
        m_allBusinesses[b.FlowID] = b;
    }

    return businesses;
}

void
BusinessManagerHelper::PrintBusinessList(const std::vector<BusinessExt>& businesses)
{
    std::cout << "\n=== 生成的业务列表 ===" << std::endl;
    std::cout << "总业务数: " << businesses.size() << std::endl;
    std::cout
        << "流ID\t业务ID\t源节点\t目标节点\t业务类型\t主要类型\tQoS子类型\t优先级\t带宽需求\t权重\t"
           "上行比例\t下行比例\t配对ID"
        << std::endl;
    std::cout << "------\t------\t------\t------\t------\t------\t------\t------\t------\t------\t-"
                 "-----\t-"
                 "-----\t------"
              << std::endl;

    for (const auto& business : businesses)
    {
        std::string businessTypeName;
        switch (business.Type)
        {
        case UserToUser:
            businessTypeName = "U2U";
            break;
        case UserToGateway:
            businessTypeName = "U2G";
            break;
        case GatewayToUser:
            businessTypeName = "G2U";
            break;
        default:
            businessTypeName = "Unknown";
            break;
        }

        std::string majorTypeName;
        switch (business.MajorType)
        {
        case HighPriority:
            majorTypeName = "高优先级";
            break;
        case QoSGuaranteed:
            majorTypeName = "QoS保障";
            break;
        case BestEffort:
            majorTypeName = "尽力而为";
            break;
        default:
            majorTypeName = "Unknown";
            break;
        }

        std::string qosSubtypeName;
        if (business.MajorType == QoSGuaranteed)
        {
            switch (business.Subtype)
            {
            case Command:
                qosSubtypeName = "Command";
                break;
            case File:
                qosSubtypeName = "File";
                break;
            case Streaming:
                qosSubtypeName = "Streaming";
                break;
            case Interactive:
                qosSubtypeName = "Interactive";
                break;
            case RemoteControl:
                qosSubtypeName = "RemoteControl";
                break;
            default:
                qosSubtypeName = "Unknown";
                break;
            }
        }
        else
        {
            qosSubtypeName = "N/A";
        }

        std::cout << business.FlowID << "\t" << business.BusinessID << "\t" << business.SourceUserID
                  << "\t" << business.DestinationUserID << "\t" << businessTypeName << "\t"
                  << majorTypeName << "\t" << qosSubtypeName << "\t" << business.QoSLevel << "\t"
                  << business.RequiredBandwidth << "\t" << business.Weight << "\t"
                  << business.UplinkRatio << "\t" << business.DownlinkRatio << "\t"
                  << business.PairID << std::endl;
    }
}

void
BusinessManagerHelper::PrintBusinessStatistics(const std::vector<BusinessExt>& businesses)
{
    if (businesses.empty())
    {
        std::cout << "没有业务数据可统计" << std::endl;
        return;
    }

    // 统计业务类型分布
    std::map<int, int> businessTypeCount;
    std::map<QoSBusinessSubtype, int> qosSubtypeCount;
    std::map<BusinessMajorType, int> majorTypeCount;
    std::map<int, int> pairIdCount;

    for (const auto& business : businesses)
    {
        businessTypeCount[business.Type]++;
        qosSubtypeCount[business.Subtype]++;
        majorTypeCount[business.MajorType]++;
        if (business.PairID != -1)
        {
            pairIdCount[business.PairID]++;
        }
    }

    std::cout << "\n=== 业务类型统计 ===" << std::endl;
    for (const auto& [type, count] : businessTypeCount)
    {
        std::string typeName;
        switch (type)
        {
        case UserToUser:
            typeName = "U2U";
            break;
        case UserToGateway:
            typeName = "U2G";
            break;
        case GatewayToUser:
            typeName = "G2U";
            break;
        default:
            typeName = "Unknown";
            break;
        }
        std::cout << typeName << ": " << count << " 个 (" << (double)count / businesses.size() * 100
                  << "%)" << std::endl;
    }

    std::cout << "\n=== 主要业务类型统计 ===" << std::endl;
    for (const auto& [type, count] : majorTypeCount)
    {
        std::string typeName;
        switch (type)
        {
        case HighPriority:
            typeName = "高优先级";
            break;
        case QoSGuaranteed:
            typeName = "QoS保障";
            break;
        case BestEffort:
            typeName = "尽力而为";
            break;
        default:
            typeName = "Unknown";
            break;
        }
        std::cout << typeName << ": " << count << " 个 (" << (double)count / businesses.size() * 100
                  << "%)" << std::endl;
    }

    std::cout << "\n=== QoS子类型统计 ===" << std::endl;
    for (const auto& [subtype, count] : qosSubtypeCount)
    {
        std::string subtypeName;
        switch (subtype)
        {
        case Command:
            subtypeName = "Command";
            break;
        case File:
            subtypeName = "File";
            break;
        case Streaming:
            subtypeName = "Streaming";
            break;
        case Interactive:
            subtypeName = "Interactive";
            break;
        case RemoteControl:
            subtypeName = "RemoteControl";
            break;
        default:
            subtypeName = "Unknown";
            break;
        }
        std::cout << subtypeName << ": " << count << " 个 ("
                  << (double)count / businesses.size() * 100 << "%)" << std::endl;
    }

    if (!pairIdCount.empty())
    {
        std::cout << "\n=== 配对业务统计 ===" << std::endl;
        std::cout << "配对业务组数: " << pairIdCount.size() << std::endl;
        int totalPairedBusinesses = 0;
        for (const auto& [pairId, count] : pairIdCount)
        {
            totalPairedBusinesses += count;
        }
        std::cout << "配对业务总数: " << totalPairedBusinesses << " 个 ("
                  << (double)totalPairedBusinesses / businesses.size() * 100 << "%)" << std::endl;
    }

    // 带宽统计
    double totalBandwidth = 0.0;
    double maxBandwidth = 0.0;
    double minBandwidth = std::numeric_limits<double>::max();

    for (const auto& business : businesses)
    {
        totalBandwidth += business.RequiredBandwidth;
        maxBandwidth = std::max(maxBandwidth, business.RequiredBandwidth);
        minBandwidth = std::min(minBandwidth, business.RequiredBandwidth);
    }

    std::cout << "\n=== 带宽统计 ===" << std::endl;
    std::cout << "总带宽需求: " << totalBandwidth << " Mbps" << std::endl;
    std::cout << "平均带宽: " << totalBandwidth / businesses.size() << " Mbps" << std::endl;
    std::cout << "最大带宽: " << maxBandwidth << " Mbps" << std::endl;
    std::cout << "最小带宽: " << minBandwidth << " Mbps" << std::endl;
}

void
BusinessManagerHelper::GenerateServer(NodeContainer users, NodeContainer gateways)
{
    for (uint32_t i = 0; i < users.GetN(); i++)
    {
        MyUdpServerHelper server(9);
        m_serverApps.Add(server.Install(users.Get(i)));
    }
    for (uint32_t i = 0; i < gateways.GetN(); i++)
    {
        MyUdpServerHelper server(9);
        m_serverApps.Add(server.Install(gateways.Get(i)));
    }
    m_serverApps.Start(Seconds(0.0));
    m_serverApps.Stop(Seconds(50000.0));
}

void
BusinessManagerHelper::UpdateClient(NodeContainer allNodes)
{
    uint32_t systemId;
    if (MpiInterface::IsEnabled())
    {
        systemId = MpiInterface::GetSystemId();
    }
    else
        systemId = 0;
    std::cout << "m_user_in_rank->size(): " << m_user_in_rank->size() << std::endl;
    int count = 0;
    m_clientApps = ApplicationContainer(); // 清空之前的客户端应用容器
    // 按照业务表，在每个用户、信关站、卫星对应的子网下创建应用程序
    for (uint32_t i = 0; i < m_user_in_rank->size(); i++)
    {
        if (systemId == i)
        {
            for (uint32_t j = 0; j < (*m_user_in_rank)[i].size(); j++)
            {
                uint32_t user_id = (*m_user_in_rank)[i][j];
                for (uint32_t k = 0; k < m_businesses_per_src[user_id].size(); k++)
                {
                    std::cout << "m_businesses_per_src[user_id].size(): "
                              << m_businesses_per_src[user_id].size() << std::endl;
                    BusinessExt business = m_businesses_per_src[user_id][k];
                    MyUdpClientHelper client(allNodes.Get(business.DestinationUserID)
                                                 ->GetObject<Ipv4>()
                                                 ->GetAddress(1, 0)
                                                 .GetLocal(),
                                             9);
                    client.SetAttribute("MaxPackets", UintegerValue(1));
                    double interval = 8.0 * 1024.0 / (business.RequiredBandwidth);
                    // std::cout << "interval: " << interval << std::endl;
                    client.SetAttribute("Interval", TimeValue(MicroSeconds(interval)));
                    client.SetAttribute("PacketSize", UintegerValue(1024));
                    auto app = client.Install(allNodes.Get(user_id));
                    // m_clientApps.Add(app); // 添加到客户端应用容器
                    DynamicCast<MyUdpClient>(app.Get(0))->SetFlowId(business.FlowID);
                    // app.Stop(Seconds(0.0));

                    app.Start(Seconds(0.0));
                    app.Stop(Seconds(1.0));
                    // std::cout << "user_id: " << user_id
                    //           << " business.DestinationUserID: " << business.DestinationUserID
                    //           << std::endl;
                    count++;
                    // 差统计
                }
            }
        }
    }
    // m_clientApps.Start(Seconds(5.0));
    // m_clientApps.Stop(Seconds(6.0));
    std::cout << "count: " << count << std::endl;
    std::cout << "m_clientApps.GetN(): " << m_clientApps.GetN() << std::endl;
}

void
BusinessManagerHelper::SetUserInRank(std::vector<std::vector<uint32_t>>* user_in_rank)
{
    m_user_in_rank = user_in_rank;
}

ApplicationContainer
BusinessManagerHelper::GetClientApps(uint32_t flowId)
{
    ApplicationContainer clientApps;
    for (uint32_t i = 0; i < m_clientApps.GetN(); i++)
    {
        Ptr<MyUdpClient> client = DynamicCast<MyUdpClient>(m_clientApps.Get(i));
        if (client->GetFlowId() == flowId)
        {
            clientApps.Add(m_clientApps.Get(i));
            break;
        }
    }
    return clientApps;
}

ApplicationContainer
BusinessManagerHelper::GetServerApps(uint32_t flowId)
{
    ApplicationContainer serverApps;
    for (uint32_t i = 0; i < m_serverApps.GetN(); i++)
    {
        Ptr<MyUdpServer> server = DynamicCast<MyUdpServer>(m_serverApps.Get(i));
        std::vector<uint32_t> flowIds = server->GetFlowIds();
        if (std::find(flowIds.begin(), flowIds.end(), flowId) != flowIds.end())
        {
            serverApps.Add(m_serverApps.Get(i));
            break;
        }
    }
    return serverApps;
}

void
BusinessManagerHelper::CreateApplicationsWithSchedule(
    const std::vector<BusinessExt>& businesses,
    const std::vector<std::vector<uint32_t>>& businessSchedules,
    NodeContainer allNodes,
    uint16_t port)
{
    if (businesses.empty() || businessSchedules.empty())
    {
        std::cerr << "[MyUdp应用创建器] 业务列表或时间表为空，无法创建应用。" << std::endl;
        return;
    }

    // 清空之前的应用容器
    m_clientApps = ApplicationContainer();
    m_serverApps = ApplicationContainer();

    // 获取当前MPI进程ID（分布式仿真中需要）
    bool isMpiEnabled = false;
    uint32_t currentSystemId = 0;
#ifdef NS3_MPI
    if (MpiInterface::IsEnabled())
    {
        isMpiEnabled = true;
        currentSystemId = MpiInterface::GetSystemId();
    }
#endif

    // 创建MyUdpServer服务器应用（只给属于当前进程的节点创建）
    for (uint32_t i = 0; i < allNodes.GetN(); ++i)
    {
        Ptr<Node> node = allNodes.Get(i);
        // 在MPI模式下，只给属于当前进程的节点创建服务器应用
        // 在非MPI模式下，给所有节点创建服务器应用
        if (!isMpiEnabled || node->GetSystemId() == currentSystemId)
        {
            MyUdpServerHelper server(port);
            m_serverApps.Add(server.Install(node));
        }
    }
    m_serverApps.Start(Seconds(0.0));
    m_serverApps.Stop(Seconds(50000.0));

    NS_LOG_INFO("[MyUdp应用创建器] 开始创建MyUdp应用，共 " << businesses.size() << " 个业务");

    // 为每个业务创建OnOff应用
    for (size_t i = 0; i < businesses.size(); ++i)
    {
        const BusinessExt& business = businesses[i];
        // const std::vector<uint32_t>& schedule = businessSchedules[business.BusinessID];
        const std::vector<uint32_t>& schedule = businessSchedules[i];
        // 检查时间表格式是否正确（应该是偶数个时间点）
        if (schedule.size() % 2 != 0)
        {
            NS_LOG_WARN("[MyUdp应用创建器] 流 " << business.FlowID
                                                << " (业务ID:" << business.BusinessID
                                                << ") 的时间表格式错误，时间点数量应为偶数。");
            continue;
        }

        // 检查源节点和目标节点是否有效
        if (business.SourceUserID < 0 ||
            business.SourceUserID >= static_cast<int>(allNodes.GetN()) ||
            business.DestinationUserID < 0 ||
            business.DestinationUserID >= static_cast<int>(allNodes.GetN()))
        {
            NS_LOG_WARN("[MyUdp应用创建器] 流 " << business.FlowID
                                                << " (业务ID:" << business.BusinessID
                                                << ") 的源节点或目标节点ID无效。");
            continue;
        }

        // 获取目标节点的IP地址
        Ptr<Node> destNode = allNodes.Get(business.DestinationUserID);
        Ptr<Ipv4> destIpv4 = destNode->GetObject<Ipv4>();
        if (!destIpv4)
        {
            NS_LOG_WARN("[MyUdp应用创建器] 流 "
                        << business.FlowID << " (业务ID:" << business.BusinessID << ") 的目标节点 "
                        << business.DestinationUserID << " 没有IPv4对象。");
            continue;
        }

        Ipv4Address destAddress = destIpv4->GetAddress(1, 0).GetLocal();

        // 根据时间表设置应用的启动和停止时间
        for (size_t j = 0; j < schedule.size(); j += 2)
        {
            if (j + 1 < schedule.size())
            {
                uint32_t startTime = schedule[j] + 1;    // 直接使用实际时间（秒）
                uint32_t stopTime = schedule[j + 1] + 1; // 直接使用实际时间（秒）
                // std::cout << "startTime: " << startTime << " stopTime: " << stopTime << std::endl;

                if (startTime < 70 )
                {
                    // 创建MyUdpClient应用
                    MyUdpClientHelper client(destAddress, port);

                    // 设置应用参数
                    client.SetAttribute("MaxPackets", UintegerValue(1));    // 调试用
                    double interval = 8.0 * 10240.0 / (business.RequiredBandwidth);
                    client.SetAttribute("Interval", TimeValue(MicroSeconds(interval)));
                    client.SetAttribute("PacketSize", UintegerValue(1024));

                    // 安装应用到源节点（只给属于当前进程的节点创建客户端应用）
                    Ptr<Node> srcNode = allNodes.Get(business.SourceUserID);
                    // 在MPI模式下，只给属于当前进程的源节点创建客户端应用
                    // 在非MPI模式下，给所有源节点创建客户端应用
                    if (!isMpiEnabled || srcNode->GetSystemId() == currentSystemId)
                    {
                        ApplicationContainer app = client.Install(srcNode);
                        // 设置流ID
                        DynamicCast<MyUdpClient>(app.Get(0))->SetFlowId(business.FlowID);
                        if (stopTime > 71)
                            stopTime = 71;
                        app.Start(Seconds(startTime));
                        app.Stop(Seconds(stopTime));

                        NS_LOG_INFO("[MyUdp应用创建器] 流 "
                                    << business.FlowID << " (业务ID:" << business.BusinessID
                                    << ", 源:" << business.SourceUserID << " -> 目标:"
                                    << business.DestinationUserID << ") 创建成功，时间窗口 "
                                    << j / 2 + 1 << ": " << startTime << "s - " << stopTime << "s");
                        m_clientApps.Add(app);
                    }
                    else
                    {
                        NS_LOG_DEBUG("[MyUdp应用创建器] 流 "
                                     << business.FlowID << " (业务ID:" << business.BusinessID
                                     << ") 的源节点 " << business.SourceUserID
                                     << " 不属于当前进程 " << currentSystemId << "，跳过创建客户端应用");
                    }
                }
                else
                {
                    NS_LOG_WARN("[MyUdp应用创建器] 流 "
                                << business.FlowID << " (业务ID:" << business.BusinessID
                                << ") 时间窗口 " << j / 2 + 1 << " 的起始时间超出可仿真范围。");
                }
            }
        }
    }

    NS_LOG_INFO("[MyUdp应用创建器] MyUdp应用创建完成，共创建 " << m_clientApps.GetN()
                                                               << " 个客户端应用");
}

void
BusinessManagerHelper::CreateApplicationsWithTimeRanges(
    const std::vector<BusinessExt>& businesses,
    const std::vector<std::pair<double, double>>& businessWindows,
    NodeContainer allNodes,
    uint16_t port)
{
    if (businesses.empty() || businessWindows.empty() || businesses.size() != businessWindows.size())
    {
        std::cerr << "[MyUdp应用创建器] 业务列表或时间范围无效，无法创建应用。" << std::endl;
        return;
    }

    m_clientApps = ApplicationContainer();
    m_serverApps = ApplicationContainer();

    bool isMpiEnabled = false;
    uint32_t currentSystemId = 0;
#ifdef NS3_MPI
    if (MpiInterface::IsEnabled())
    {
        isMpiEnabled = true;
        currentSystemId = MpiInterface::GetSystemId();
    }
#endif

    for (uint32_t i = 0; i < allNodes.GetN(); ++i)
    {
        Ptr<Node> node = allNodes.Get(i);
        if (!isMpiEnabled || node->GetSystemId() == currentSystemId)
        {
            MyUdpServerHelper server(port);
            m_serverApps.Add(server.Install(node));
        }
    }
    m_serverApps.Start(Seconds(0.0));
    m_serverApps.Stop(Seconds(50000.0));

    for (size_t i = 0; i < businesses.size(); ++i)
    {
        const BusinessExt& business = businesses[i];
        double startTime = businessWindows[i].first;
        double stopTime = businessWindows[i].second;
        if (startTime < 0.0 || stopTime <= startTime)
        {
            NS_LOG_WARN("[MyUdp应用创建器] 流 " << business.FlowID << " 的起止时间无效。");
            continue;
        }
        if (business.SourceUserID < 0 ||
            business.SourceUserID >= static_cast<int>(allNodes.GetN()) ||
            business.DestinationUserID < 0 ||
            business.DestinationUserID >= static_cast<int>(allNodes.GetN()))
        {
            NS_LOG_WARN("[MyUdp应用创建器] 流 " << business.FlowID << " 的源节点或目标节点ID无效。");
            continue;
        }

        Ptr<Node> destNode = allNodes.Get(business.DestinationUserID);
        Ptr<Ipv4> destIpv4 = destNode->GetObject<Ipv4>();
        if (!destIpv4 || destIpv4->GetNInterfaces() <= 1)
        {
            NS_LOG_WARN("[MyUdp应用创建器] 流 " << business.FlowID << " 的目标节点IPv4接口无效。");
            continue;
        }

        Ipv4Address destAddress = destIpv4->GetAddress(1, 0).GetLocal();
        MyUdpClientHelper client(destAddress, port);
        client.SetAttribute("MaxPackets", UintegerValue(100));
        double intervalMicroSeconds = 8.0 * 1024.0 / business.RequiredBandwidth;
        client.SetAttribute("Interval", TimeValue(MicroSeconds(intervalMicroSeconds)));
        client.SetAttribute("PacketSize", UintegerValue(1024));

        Ptr<Node> srcNode = allNodes.Get(business.SourceUserID);
        if (!isMpiEnabled || srcNode->GetSystemId() == currentSystemId)
        {
            ApplicationContainer app = client.Install(srcNode);
            DynamicCast<MyUdpClient>(app.Get(0))->SetFlowId(business.FlowID);
            app.Start(Seconds(startTime));
            app.Stop(Seconds(stopTime));
            m_clientApps.Add(app);
        }
    }
}

void
BusinessManagerHelper::InstallApplicationsWithTimeRanges(
    const std::vector<BusinessExt>& businesses,
    const std::vector<std::pair<double, double>>& timeRanges,
    NodeContainer nodes,
    uint16_t port)
{
    CreateApplicationsWithTimeRanges(businesses, timeRanges, nodes, port);
}

std::pair<ApplicationContainer, ApplicationContainer>
BusinessManagerHelper::CreateApplicationsFromBusinessFile(const std::string& businessFilePath,
                                                          NodeContainer allNodes,
                                                          const NodeContainer& users,
                                                          const NodeContainer& gateways,
                                                          std::vector<BusinessExt>* loadedBusinesses,
                                                          uint16_t port)
{
    std::ifstream in(businessFilePath);
    if (!in.is_open())
    {
        std::cerr << "[业务文件解析] 无法打开业务文件: " << businessFilePath << std::endl;
        m_serverApps = ApplicationContainer();
        m_clientApps = ApplicationContainer();
        return {m_serverApps, m_clientApps};
    }

    std::unordered_set<int> userIds;
    for (uint32_t i = 0; i < users.GetN(); ++i)
    {
        userIds.insert(static_cast<int>(users.Get(i)->GetId()));
    }
    std::unordered_set<int> gatewayIds;
    for (uint32_t i = 0; i < gateways.GetN(); ++i)
    {
        gatewayIds.insert(static_cast<int>(gateways.Get(i)->GetId()));
    }

    std::vector<BusinessExt> businesses;
    std::vector<std::vector<uint32_t>> schedules;
    std::string line;
    uint32_t flowId = 0;
    uint32_t lineNo = 0;
    while (std::getline(in, line))
    {
        ++lineNo;
        line = Trim(line);
        if (line.empty() || line[0] == '#')
        {
            continue;
        }

        std::istringstream iss(line);
        int businessId = -1;
        int src = -1;
        int dst = -1;
        double bandwidthMbps = 0.0;
        std::string windowsToken;
        if (!(iss >> businessId >> src >> dst >> bandwidthMbps >> windowsToken))
        {
            std::cerr << "[业务文件解析] 第 " << lineNo
                      << " 行格式错误。期望格式: businessId srcNodeId dstNodeId bandwidthMbps "
                         "start-stop[,start-stop,...]"
                      << std::endl;
            continue;
        }

        std::vector<uint32_t> schedule;
        if (!ParseBusinessWindows(windowsToken, schedule))
        {
            std::cerr << "[业务文件解析] 第 " << lineNo << " 行时间窗解析失败: " << windowsToken
                      << std::endl;
            continue;
        }

        if (src < 0 || dst < 0 || src >= static_cast<int>(allNodes.GetN()) ||
            dst >= static_cast<int>(allNodes.GetN()))
        {
            std::cerr << "[业务文件解析] 第 " << lineNo << " 行节点ID越界: src=" << src
                      << " dst=" << dst << " allNodes=" << allNodes.GetN() << std::endl;
            continue;
        }

        BusinessType type = UserToUser;
        bool srcIsUser = userIds.find(src) != userIds.end();
        bool dstIsUser = userIds.find(dst) != userIds.end();
        bool srcIsGateway = gatewayIds.find(src) != gatewayIds.end();
        bool dstIsGateway = gatewayIds.find(dst) != gatewayIds.end();
        if (srcIsUser && dstIsGateway)
        {
            type = UserToGateway;
        }
        else if (srcIsGateway && dstIsUser)
        {
            type = GatewayToUser;
        }

        BusinessExt b = {static_cast<int>(flowId),
                         businessId,
                         src,
                         dst,
                         bandwidthMbps,
                         1.0,
                         0.0,
                         0.0,
                         type,
                         QoSGuaranteed,
                         1,
                         Command,
                         -1};
        businesses.push_back(b);
        schedules.push_back(schedule);
        ++flowId;
    }
    in.close();

    if (businesses.empty())
    {
        std::cerr << "[业务文件解析] 未读取到有效业务，文件: " << businessFilePath << std::endl;
        m_serverApps = ApplicationContainer();
        m_clientApps = ApplicationContainer();
        if (loadedBusinesses)
        {
            loadedBusinesses->clear();
        }
        return {m_serverApps, m_clientApps};
    }

    m_allBusinesses.clear();
    for (const auto& b : businesses)
    {
        m_allBusinesses[b.FlowID] = b;
    }

    CreateApplicationsWithSchedule(businesses, schedules, allNodes, port);

    if (loadedBusinesses)
    {
        *loadedBusinesses = businesses;
    }

    return {m_serverApps, m_clientApps};
}

std::pair<ApplicationContainer, ApplicationContainer>
BusinessManagerHelper::CreateApplicationsFromRoutingFile(
    const std::string& routingFilePath,
    NodeContainer allNodes,
    const NodeContainer& satellites,
    const NodeContainer& users,
    const NodeContainer& gateways,
    std::vector<BusinessExt>* loadedBusinesses,
    std::unordered_map<int, std::vector<int>>* loadedPaths,
    uint16_t port)
{
    std::ifstream in(routingFilePath);
    if (!in.is_open())
    {
        std::cerr << "[routing文件解析] 无法打开文件: " << routingFilePath << std::endl;
        m_serverApps = ApplicationContainer();
        m_clientApps = ApplicationContainer();
        return {m_serverApps, m_clientApps};
    }

    std::vector<BusinessExt> businesses;
    std::vector<std::pair<double, double>> businessWindows;
    std::unordered_map<int, std::vector<int>> businessPaths;
    std::unordered_set<int> seenBusinessIds;

    std::string line;
    uint32_t lineNo = 0;
    while (std::getline(in, line))
    {
        ++lineNo;
        line = Trim(line);
        if (line.empty() || line[0] == '#')
        {
            continue;
        }

        std::vector<std::string> columns = SplitString(line, ';');
        if (columns.size() < 6)
        {
            std::cerr << "[routing文件解析] 第 " << lineNo << " 行列数不足，已跳过。" << std::endl;
            continue;
        }

        int businessId = -1;
        double dataAmountMbit = 0.0;
        double startTime = 0.0;
        double rateMbps = 0.0;
        try
        {
            businessId = std::stoi(columns[0]);
            startTime = std::stod(columns[3]);
        }
        catch (const std::exception&)
        {
            std::cerr << "[routing文件解析] 第 " << lineNo << " 行业务ID或起始时间无效，已跳过。"
                      << std::endl;
            continue;
        }
        if (businessId < 0 || seenBusinessIds.find(businessId) != seenBusinessIds.end())
        {
            std::cerr << "[routing文件解析] 第 " << lineNo << " 行业务ID无效或重复，已跳过。"
                      << std::endl;
            continue;
        }
        if (!ParseDataAmountMbit(columns[2], dataAmountMbit) || dataAmountMbit <= 0.0)
        {
            std::cerr << "[routing文件解析] 第 " << lineNo << " 行数据量无效，已跳过: " << columns[2]
                      << std::endl;
            continue;
        }
        if (!ParseRateMbps(columns[4], rateMbps) || rateMbps <= 0.0)
        {
            std::cerr << "[routing文件解析] 第 " << lineNo << " 行速率无效，已跳过: " << columns[4]
                      << std::endl;
            continue;
        }

        std::vector<std::string> routeTokens;
        size_t routePos = 0;
        while (routePos <= columns[5].size())
        {
            size_t nextPos = columns[5].find("->", routePos);
            std::string token = Trim(columns[5].substr(routePos, nextPos - routePos));
            if (!token.empty())
            {
                routeTokens.push_back(token);
            }
            if (nextPos == std::string::npos)
            {
                break;
            }
            routePos = nextPos + 2;
        }
        if (routeTokens.empty())
        {
            std::cerr << "[routing文件解析] 第 " << lineNo << " 行路由为空，已跳过。" << std::endl;
            continue;
        }

        std::vector<int> path;
        bool validPath = true;
        for (const auto& token : routeTokens)
        {
            int nodeIndex = -1;
            if (!ResolveRoutingNodeToken(token,
                                         satellites.GetN(),
                                         users.GetN(),
                                         gateways.GetN(),
                                         nodeIndex) ||
                nodeIndex < 0 || nodeIndex >= static_cast<int>(allNodes.GetN()))
            {
                std::cerr << "[routing文件解析] 第 " << lineNo << " 行节点标识无效，已跳过: " << token
                          << std::endl;
                validPath = false;
                break;
            }
            path.push_back(nodeIndex);
        }
        if (!validPath)
        {
            continue;
        }

        int src = path.front();
        int dst = path.back();
        BusinessType type = UserToUser;
        if (src >= static_cast<int>(satellites.GetN() + users.GetN()) &&
            dst < static_cast<int>(satellites.GetN() + users.GetN()))
        {
            type = GatewayToUser;
        }
        else if (src < static_cast<int>(satellites.GetN() + users.GetN()) &&
                 dst >= static_cast<int>(satellites.GetN() + users.GetN()))
        {
            type = UserToGateway;
        }

        double stopTime = startTime + dataAmountMbit / rateMbps;
        BusinessExt business = {businessId,
                                businessId,
                                src,
                                dst,
                                rateMbps,
                                1.0,
                                0.0,
                                0.0,
                                type,
                                QoSGuaranteed,
                                1,
                                Command,
                                -1};

        businesses.push_back(business);
        businessWindows.emplace_back(startTime, stopTime);
        businessPaths[businessId] = path;
        seenBusinessIds.insert(businessId);
    }
    in.close();

    if (businesses.empty())
    {
        std::cerr << "[routing文件解析] 未读取到有效业务，文件: " << routingFilePath << std::endl;
        m_serverApps = ApplicationContainer();
        m_clientApps = ApplicationContainer();
        if (loadedBusinesses)
        {
            loadedBusinesses->clear();
        }
        if (loadedPaths)
        {
            loadedPaths->clear();
        }
        return {m_serverApps, m_clientApps};
    }

    m_allBusinesses.clear();
    for (const auto& business : businesses)
    {
        m_allBusinesses[business.FlowID] = business;
    }

    CreateApplicationsWithTimeRanges(businesses, businessWindows, allNodes, port);

    if (loadedBusinesses)
    {
        *loadedBusinesses = businesses;
    }
    if (loadedPaths)
    {
        *loadedPaths = businessPaths;
    }

    return {m_serverApps, m_clientApps};
}

} // namespace ns3
