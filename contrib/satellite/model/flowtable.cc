#include "flowtable.h"
#include "ns3/log.h"
#include <algorithm>
#include <iostream>
#include <utility>
#include <vector>

NS_LOG_COMPONENT_DEFINE("FlowTable");

namespace ns3 {

namespace
{

void
PrintEntryMap(std::ostream& os,
              const std::string& label,
              const std::unordered_map<uint32_t, FlowEntry>& table)
{
    os << label << " size=" << table.size() << '\n';
    if (table.empty())
    {
        os << "(empty)\n";
        return;
    }

    std::vector<std::pair<uint32_t, FlowEntry>> orderedEntries(table.begin(), table.end());
    std::sort(orderedEntries.begin(),
              orderedEntries.end(),
              [](const auto& lhs, const auto& rhs) { return lhs.first < rhs.first; });

    for (const auto& [key, entry] : orderedEntries)
    {
        os << "key=" << key << " dst=" << entry.dstIp << " gw=" << entry.gwIp
           << " priority=" << entry.priority << " action=" << entry.action
           << " outputPort=" << entry.outputPort << " outNodeIndex=" << entry.outNodeIndex
           << " flowId=" << entry.flowId << '\n';
    }
}

} // namespace

FlowTable::FlowTable()
{
    m_newFlowEntries.clear();
    m_oldFlowEntries.clear();
}

void
FlowTable::AddFlowEntry(FlowEntry entry)
{
    if (entry.flowId != 9999999)
    {
        // 如果 FlowId 被设置，则使用 FlowId 作为键
        m_newFlowEntries[entry.flowId] = entry;
    }
    else
    {
        // 否则使用目标 IP 作为键
        m_newFlowEntries[entry.dstIp.Get()] = entry;
    }
}

const FlowEntry*
FlowTable::FindEntryInTable(const std::unordered_map<uint32_t, FlowEntry>& table,
                           Ipv4Address dstIp,
                           uint32_t flowId) const
{
    if (flowId != 9999999)
    {
        auto it = table.find(flowId);
        if (it != table.end())
        {
            return &it->second;
        }
    }

    auto it = table.find(dstIp.Get());
    if (it != table.end())
    {
        return &it->second;
    }

    return nullptr;
}

std::pair<int, Ipv4Address>
FlowTable::MatchInTable(const std::unordered_map<uint32_t, FlowEntry>& table,
                        Ipv4Address dstIp,
                        uint32_t flowId) const
{
    // 优先匹配 FlowId
    if (flowId != 9999999)
    {
        auto it = table.find(flowId);
        if (it != table.end())
        {
            const FlowEntry& entry = it->second;
            if (entry.action == "forward")
            {
                NS_LOG_INFO("Forwarding packet based on FlowId");
                return {entry.outputPort, entry.gwIp};
            }
            else if (entry.action == "drop")
            {
                NS_LOG_INFO("Dropping packet based on FlowId");
                return {-1, Ipv4Address::GetZero()};
            }
            else if (entry.action == "change")
            {
                NS_LOG_INFO("Changing flow table based on FlowId");
                return {-3, Ipv4Address::GetZero()};
            }
        }
    }

    // 如果 FlowId 匹配失败，则回退到目标 IP 匹配
    auto it = table.find(dstIp.Get());
    if (it != table.end())
    {
        const FlowEntry& entry = it->second;
        if (entry.action == "forward")
        {
            NS_LOG_INFO("Forwarding packet based on destination IP");
            return {entry.outputPort, entry.gwIp};
        }
        else if (entry.action == "drop")
        {
            NS_LOG_INFO("Dropping packet based on destination IP");
            return {-1, Ipv4Address::GetZero()};
        }
        else if (entry.action == "change")
        {
            NS_LOG_INFO("Changing flow table based on destination IP");
            return {-3, Ipv4Address::GetZero()};
        }
    }

    return {-100, Ipv4Address::GetZero()};
}

std::pair<int, Ipv4Address>
FlowTable::MatchFlow(Ipv4Address dstIp, uint32_t flowId)
{
    NS_LOG_INFO("MatchFlow: dstIp: " << dstIp << " flowId: " << flowId);

    // 先匹配新流表，再回退匹配旧流表
    auto out = MatchInTable(m_newFlowEntries, dstIp, flowId);
    if (out.first != -100)
    {
        return out;
    }

    out = MatchInTable(m_oldFlowEntries, dstIp, flowId);
    if (out.first != -100)
    {
        return out;
    }

    NS_LOG_INFO("No matching flow entry found");
    return {-100, Ipv4Address::GetZero()};
}

std::pair<int, Ipv4Address>
FlowTable::MatchFlowForSatellite(Ipv4Address dstIp, uint32_t flowId)
{
    NS_LOG_INFO("MatchFlowForSatellite: dstIp: " << dstIp << " flowId: " << flowId);

    auto out = MatchInTable(m_newFlowEntries, dstIp, flowId);
    if (out.first != -100)
    {
        return out;
    }

    const FlowEntry* oldEntry = FindEntryInTable(m_oldFlowEntries, dstIp, flowId);
    if (oldEntry == nullptr)
    {
        NS_LOG_INFO("No matching flow entry found");
        return {-100, Ipv4Address::GetZero()};
    }

    if (oldEntry->outputPort >= 0 && oldEntry->outputPort < 6)
    {
        NS_LOG_INFO("Old flow entry on satellite downlink is blocked");
        return {-4, Ipv4Address::GetZero()};
    }

    return MatchInTable(m_oldFlowEntries, dstIp, flowId);
}

void
FlowTable::PrintFlowTable()
{
    PrintEntryMap(std::cout, "[newFlowEntries]", m_newFlowEntries);
    PrintEntryMap(std::cout, "[oldFlowEntries]", m_oldFlowEntries);
}

void
FlowTable::ClearFlowTable()
{
    // 每次更新时将当前 new 变为 old，然后写入新的 new。
    m_oldFlowEntries = std::move(m_newFlowEntries);
    m_newFlowEntries.clear();
}

} // namespace ns3
