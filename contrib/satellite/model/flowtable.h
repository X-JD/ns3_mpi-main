#ifndef FLOWTABLE_H
#define FLOWTABLE_H

#include "ns3/ipv4-address.h"
#include "ns3/ipv4-header.h"
#include <string>
#include <unordered_map>
#include <vector>

namespace ns3 {

// 定义 FlowEntry 结构
struct FlowEntry
{
    Ipv4Address dstIp;       // 目标 IP 地址
    Ipv4Address gwIp;        // 下一跳 IP 地址
    int priority;            // 优先级
    std::string action;      // 动作（如 "forward", "drop"）
    int outputPort;          // 输出端口
    int outNodeIndex;        // 输出节点索引
    uint32_t flowId;         // 流标识

    // 构造函数（带 FlowId）
    FlowEntry(Ipv4Address dst, Ipv4Address gw, int pri, std::string act, int port, int index, uint32_t id)
        : dstIp(dst), gwIp(gw), priority(pri), action(act), outputPort(port), outNodeIndex(index), flowId(id) {}

    // 构造函数（无 FlowId）
    FlowEntry(Ipv4Address dst, Ipv4Address gw, int pri, std::string act, int port, int index)
        : dstIp(dst), gwIp(gw), priority(pri), action(act), outputPort(port), outNodeIndex(index), flowId(9999999) {}

    // 构造函数（带 FlowId，从字符串初始化）
    FlowEntry(std::string dst, std::string gw, std::string pri, std::string act, std::string port, std::string index, std::string id)
        : dstIp(dst.c_str()), gwIp(gw.c_str()), priority(std::stoi(pri)), action(act), outputPort(std::stoi(port)), outNodeIndex(std::stoi(index)), flowId(std::stoi(id)) {}

    // 构造函数（不带 FlowId，从字符串初始化）
    FlowEntry(std::string dst, std::string gw, std::string pri, std::string act, std::string port, std::string index)
        : dstIp(dst.c_str()), gwIp(gw.c_str()), priority(std::stoi(pri)), action(act), outputPort(std::stoi(port)), outNodeIndex(std::stoi(index)), flowId(9999999) {}

    // 默认构造函数
    FlowEntry() : priority(0), outputPort(0), outNodeIndex(0), flowId(9999999) {}
};

class FlowTable
{
public:
    struct DebugMatchResult
    {
        bool matched{false};
        bool fromOldTable{false};
        bool matchedByFlowId{false};
        bool blockedOldSatelliteDownlink{false};
        uint32_t matchedKey{0};
        FlowEntry entry;
    };

    FlowTable();

    void AddFlowEntry(FlowEntry entry); // 添加流表条目
    std::pair<int, Ipv4Address> MatchFlow(Ipv4Address dstIp, uint32_t flowId); // 修改匹配逻辑
    std::pair<int, Ipv4Address> MatchFlowForSatellite(Ipv4Address dstIp, uint32_t flowId);
    void PrintFlowTable();
    void ClearFlowTable();
    std::vector<std::pair<uint32_t, FlowEntry>> ExportNewFlowEntries() const;
    std::vector<std::pair<uint32_t, FlowEntry>> ExportOldFlowEntries() const;
    DebugMatchResult LookupFlowForDebug(Ipv4Address dstIp, uint32_t flowId, bool forSatellite) const;

private:
    const FlowEntry* FindEntryInTable(const std::unordered_map<uint32_t, FlowEntry>& table,
                                      Ipv4Address dstIp,
                                      uint32_t flowId) const;
    const std::pair<const uint32_t, FlowEntry>*
    FindEntryWithKeyInTable(const std::unordered_map<uint32_t, FlowEntry>& table,
                            Ipv4Address dstIp,
                            uint32_t flowId,
                            bool* matchedByFlowId) const;
    std::pair<int, Ipv4Address> MatchInTable(const std::unordered_map<uint32_t, FlowEntry>& table,
                                             Ipv4Address dstIp,
                                             uint32_t flowId) const;

    std::unordered_map<uint32_t, FlowEntry> m_newFlowEntries; // 当前生效的新流表
    std::unordered_map<uint32_t, FlowEntry> m_oldFlowEntries; // 上一版本流表（回退匹配）
};

} // namespace ns3

#endif // FLOWTABLE_H
