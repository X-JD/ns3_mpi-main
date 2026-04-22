//
// Created by kuxia on 24-11-21.
//

#include "timeslottable.h"
# include "ns3/simulator.h"
using namespace ns3;
TypeId
TimeSlotTable::GetTypeId(){
    static TypeId tid = TypeId("TimeSlotTable")
                            .SetParent<Object>()
                            .SetGroupName("satellite")
                            .AddConstructor<TimeSlotTable>();
    return tid;
}
TimeSlotTable::TimeSlotTable(){}

TimeSlotTable::~TimeSlotTable(){}

void TimeSlotTable::SetAttribute(std::vector<int> timeslottable, uint32_t slot_duration,uint32_t slot_time)
{
     m_timeslottable = timeslottable;
     m_slot_duration = slot_duration;
     m_slot_time = slot_time;
}

bool TimeSlotTable::IsInTimeslot()
{
    int current_time_ms = Simulator::Now().GetMilliSeconds(); // 将当前时间转换为毫秒
    int start_time_ms = m_timeslottable[0] * 1000; // 开始时间
    for (size_t i = 1; i < m_timeslottable.size(); ++i) {
        // 计算时隙的开始和结束时间
        int slot_start_ms = start_time_ms + m_timeslottable[i] * m_slot_time;
        int slot_end_ms = slot_start_ms + m_slot_time;
        
        if (current_time_ms >= slot_start_ms && current_time_ms < slot_end_ms) {
            return true; // 当前时刻在时隙内
        }
    }

    return false; // 当前时刻不在时隙内
}

Time
TimeSlotTable::CalculateTimeToNextSlot()
{
    
    int current_time_ms = Simulator::Now().GetMilliSeconds(); // 当前时间转换为毫秒
    int start_time_ms = m_timeslottable[0];               // 用户时隙表的开始时间
                                                          
    for (size_t i = 1; i < m_timeslottable.size(); ++i) {
        // 计算时隙的开始时间
        int slot_start_ms = start_time_ms + m_timeslottable[i] * m_slot_time;

        // 如果当前时间小于时隙的开始时间，返回时间差
        if (current_time_ms < slot_start_ms) {
            return MilliSeconds(slot_start_ms - current_time_ms);
        }
    }

    // 如果所有时隙都在当前时间之前，返回到下一轮第一个时隙的时间差
    int first_slot_start_ms = start_time_ms + m_timeslottable[1] * m_slot_time;
    int next_cycle_start_ms = first_slot_start_ms + m_slot_duration;
    return MilliSeconds(next_cycle_start_ms - current_time_ms);
}
