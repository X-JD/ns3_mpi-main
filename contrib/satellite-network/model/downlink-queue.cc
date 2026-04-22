#include "downlink-queue.h"
#include "ns3/core-module.h"
#include "ns3/simulator.h"
#include "ns3/packet.h"
#include "ns3/queue.h"
#include "ns3/ipv4-header.h"
#include "ns3/address.h"
#include "ns3/log.h"
#include "ns3/drop-tail-queue.h"
#include "ns3/ipv4-address.h"
#include "ns3/ipv4-address-helper.h"
namespace ns3
{
NS_LOG_COMPONENT_DEFINE ("DownlinkQueue");

NS_OBJECT_TEMPLATE_CLASS_DEFINE(DownlinkQueue, Packet);
    
template <typename Item>
TypeId
DownlinkQueue<Item>::GetTypeId()
{
    static TypeId tid =
        TypeId(GetTemplateClassName<DownlinkQueue<Item>>())
            .SetParent<Queue<Item>>()
            .SetGroupName("downlinkqueue")
            .AddAttribute("QueuePoolSize",
                          "The size of the queue pool",
                          QueueSizeValue(QueueSize("100p")),
                          MakeUintegerAccessor(&DownlinkQueue<Item>::m_queue_pool_size),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("QueueMaxSize",
                          "The max size of the queue",
                          QueueSizeValue(QueueSize("100p")),
                          MakeUintegerAccessor(&DownlinkQueue<Item>::m_queue_max_size),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("SlotSize",
                          "The size of the slot",
                          QueueSizeValue(QueueSize("100p")),
                          MakeUintegerAccessor(&DownlinkQueue<Item>::m_slot_size),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("QueueCount",
                          "The count of the queue",
                          QueueSizeValue(QueueSize("100p")),
                          MakeUintegerAccessor(&DownlinkQueue<Item>::m_queue_count),
                          MakeUintegerChecker<uint32_t>());

    return tid;
}

template <typename Item>
DownlinkQueue<Item>::DownlinkQueue()
{
    NS_LOG_FUNCTION(this);
    m_dstipv4_2_userindex = new std::map<Ipv4Address, uint32_t>();
}

template <typename Item>
DownlinkQueue<Item>::DownlinkQueue(uint32_t queue_pool_size,
                                   uint32_t queue_max_size,
                                   uint32_t slot_size,
                                   uint32_t queue_count)
{
    NS_LOG_FUNCTION(this);
    m_queue_pool_size = queue_pool_size;
    m_queue_max_size = queue_max_size;
    m_slot_size = slot_size;
    m_queue_count = queue_count;
    m_queue_pool.resize(m_queue_count);
    m_queue_dest_pool.resize(m_queue_count);
    m_dstipv4_2_userindex = new std::map<Ipv4Address, uint32_t>();
    for (uint32_t i = 0; i < m_queue_count; i++)
    {
        m_queue_pool[i].SetMaxSize(QueueSize(QueueSizeUnit::PACKETS,m_queue_max_size));
        m_queue_dest_pool[i] = std::queue<Address>();
    }
}

template <typename Item>
DownlinkQueue<Item>::~DownlinkQueue()
{
    NS_LOG_FUNCTION(this);
}

template <typename Item>
void
DownlinkQueue<Item>::GetThisSlotQueueIndexRR()
{
    // 每隔m_slot_size时间，时隙索引加1
    uint32_t usercount = 0;
    while (m_queue_pool[m_queue_index].GetNPackets() == 0 && usercount < m_queue_count)
    {
        
        m_queue_index = (m_queue_index + 1) % m_queue_count;
        usercount++;
        // if(m_queue_pool[m_queue_index].GetNPackets()!=0){
        //     std::cout<<"m_queue_index: "<<m_queue_index<<" m_queue_pool[m_queue_index].GetNPackets(): "<<m_queue_pool[m_queue_index].GetNPackets()<<std::endl;
        // }
    }
    //std::cout<<"usercount: "<<usercount<<std::endl;
    if (usercount == m_queue_count)
    {
        m_queue_index = 0;
    }

    m_slot_index++;
    Simulator::Schedule(MicroSeconds(m_slot_size),
                        &DownlinkQueue<Item>::GetThisSlotQueueIndexRR,
                        this);
}

template <typename Item>
bool
DownlinkQueue<Item>::Enqueue(Ptr<Item> item)
{
    NS_LOG_FUNCTION(this << item);
    uint32_t packet_enqueue_index = GetPacketIndex(item);
    return m_queue_pool[packet_enqueue_index].Enqueue(item);
}

template <typename Item>
Ptr<Item>
DownlinkQueue<Item>::Dequeue()
{
    NS_LOG_FUNCTION(this);
    return m_queue_pool[m_queue_index].Dequeue();
}

template <typename Item>
Ptr<Item>
DownlinkQueue<Item>::Remove()
{
    return m_queue_pool[m_queue_index].Remove();
}

template <typename Item>
Ptr<const Item>
DownlinkQueue<Item>::Peek() const
{
    NS_LOG_FUNCTION(this);
    return m_queue_pool[m_queue_index].Peek();
}

template <typename Item>
void
DownlinkQueue<Item>::SetQueuePoolSize(uint32_t size)
{
    m_queue_pool_size = size;
}

template <typename Item>
void
DownlinkQueue<Item>::SetQueueMaxSize(uint32_t size)
{
    m_queue_max_size = size;
}

// 获取包的队列索引
template <typename Item>
uint32_t
DownlinkQueue<Item>::GetPacketIndex(Ptr<Item> item)
{
    // TODO:根据包头信息获取入队
    Ipv4Header header;
    item->PeekHeader(header);
    Ipv4Address dstIp = header.GetDestination();
    uint32_t userindex = m_dstipv4_2_userindex->at(dstIp);
    return m_userindex_2_queueindex[userindex];
}

// 重置队列池状态，每次切星行为发生时调用
template <typename Item>
void
DownlinkQueue<Item>::ResetQueuePool()
{
    m_queue_pool.clear();
    m_queue_pool.resize(m_queue_count);
    for (uint32_t i = 0; i < m_queue_count; i++)
    {
        m_queue_pool[i].SetMaxSize(QueueSize(QueueSizeUnit::PACKETS,m_queue_max_size));
        m_queue_dest_pool[i] = std::queue<Address>();
    }
}

template <typename Item>
bool
DownlinkQueue<Item>::PushDest(Address dest)
{
    m_queue_dest_pool[m_queue_index].push(dest);
    return true;
}

template <typename Item>
Address
DownlinkQueue<Item>::PopDest()
{
    Address dest = m_queue_dest_pool[m_queue_index].front();
    m_queue_dest_pool[m_queue_index].pop();
    return dest;
}

template <typename Item>
void
DownlinkQueue<Item>::UpdateUserQueueMapping()
{
    std::set<uint32_t> current_users(m_current_link_userindex.begin(),
                                     m_current_link_userindex.end());

    //  释放断开的用户队列编号
    std::set<uint32_t> freed_queues;
    for (uint32_t user : m_before_link_userindex)
    {
        if (current_users.find(user) == current_users.end())
        {
            auto it = m_userindex_2_queueindex.find(user);
            if (it != m_userindex_2_queueindex.end())
            {
                uint32_t queueIndex = it->second;
                freed_queues.insert(queueIndex);
                ReleaseQueue(queueIndex); // 释放队列资源
                m_userindex_2_queueindex.erase(it);
            }
        }
    }

    // 找出当前已使用的队列编号
    std::set<uint32_t> used_queues;
    for (const auto& kv : m_userindex_2_queueindex)
    {
        used_queues.insert(kv.second);
    }

    // 为新用户分配空闲队列编号
    for (uint32_t user : m_current_link_userindex)
    {
        if (m_userindex_2_queueindex.find(user) == m_userindex_2_queueindex.end())
        {
            uint32_t assigned_queue = m_queue_count;

            // 优先使用释放的队列
            if (!freed_queues.empty())
            {
                assigned_queue = *freed_queues.begin();
                freed_queues.erase(freed_queues.begin());
            }
            else
            {
                for (uint32_t q = 0; q < m_queue_count; ++q)
                {
                    if (used_queues.find(q) == used_queues.end())
                    {
                        assigned_queue = q;
                        break;
                    }
                }
            }

            if (assigned_queue < m_queue_count)
            {
                m_userindex_2_queueindex[user] = assigned_queue;
                used_queues.insert(assigned_queue);
            }
            else
            {
                std::cerr << "[DownlinkQueue] 队列数不足，无法为用户 " << user << " 分配队列！"
                          << std::endl;
            }
        }
    }

    // 更新“上一轮”用户状态
    m_before_link_userindex = m_current_link_userindex;
}

template <typename Item>
void
DownlinkQueue<Item>::ReleaseQueue(uint32_t queueIndex)
{
    if (queueIndex >= m_queue_pool.size())
    {
        std::cerr << "[ReleaseQueue] 无效队列编号：" << queueIndex << std::endl;
        return;
    }
    m_queue_pool[queueIndex].Flush();
    std::queue<Address>& dests = m_queue_dest_pool[queueIndex];
    while (!dests.empty())
    {
        dests.pop();
    }
}

} // namespace ns3
