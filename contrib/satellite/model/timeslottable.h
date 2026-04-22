//
// Created by kuxia on 24-11-21.
//

#ifndef NS3_TIMESLOTTABLE_H
#define NS3_TIMESLOTTABLE_H
#include"ns3/core-module.h"
using namespace ns3;
class TimeSlotTable:public Object
{
  public:
    static TypeId GetTypeId (void);
    TimeSlotTable();
    void SetAttribute(std::vector<int> timeslottable,uint32_t slot_duration,uint32_t slot_time);
    ~TimeSlotTable();
    Time CalculateTimeToNextSlot();
    bool IsInTimeslot();
    std::vector<int> m_timeslottable;
    uint32_t m_slot_duration;
    uint32_t m_slot_time;

};
#endif // NS3_TIMESLOTTABLE_H
