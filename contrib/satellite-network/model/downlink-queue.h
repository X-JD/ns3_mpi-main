#ifndef DOWNLINK_QUEUE_H
#define DOWNLINK_QUEUE_H

#include "ns3/drop-tail-queue.h"
#include "ns3/queue.h"

#include <map>
#include <queue>
#include <vector>

namespace ns3
{

template <typename Item>
class DownlinkQueue : public Queue<Item>
{
    typedef std::vector<DropTailQueue<Item>> QueuePool;
    typedef std::queue<Address> QueueDests;
    typedef std::vector<QueueDests> QueueDestsPool;

  public:
    static TypeId GetTypeId();
    DownlinkQueue();
    DownlinkQueue(uint32_t queue_pool_size,
                  uint32_t queue_max_size,
                  uint32_t slot_size,
                  uint32_t queue_count);
    DownlinkQueue(const DownlinkQueue& other);
    ~DownlinkQueue();

    // 确定这个时隙的队列索引
    void GetThisSlotQueueIndexRR();
    bool Enqueue(Ptr<Item> item) override;
    Ptr<Item> Dequeue(void) override;
    Ptr<Item> Remove() override;
    Ptr<const Item> Peek() const override;

    void SetQueuePoolSize(uint32_t size);
    void SetQueueMaxSize(uint32_t size);

    uint32_t GetPacketIndex(Ptr<Item> item);

    void ResetQueuePool();
    void ReleaseQueue(uint32_t queueIndex);

    bool PushDest(Address dest);
    Address PopDest();

    void UpdateUserQueueMapping();

    using Queue<Item>::GetContainer;
    using Queue<Item>::DoEnqueue;
    using Queue<Item>::DoDequeue;
    using Queue<Item>::DoRemove;
    using Queue<Item>::DoPeek;


    QueuePool m_queue_pool;  // 队列池
    uint32_t m_queue_pool_size; // 队列池大小
    uint32_t m_queue_index;    // 队列索引
    uint32_t m_queue_count;    // 队列数量
    uint32_t m_queue_max_size; // 队列最大大小
    uint32_t m_slot_size;      // 时隙大小 us
    uint32_t m_slot_count;     // 时隙数量
    uint32_t m_slot_index;     // 时隙索引

    //NS_LOG_TEMPLATE_DECLARE; //!< redefinition of the log component

    QueueDestsPool m_queue_dest_pool;

    std::map<uint32_t, uint32_t> m_userindex_2_queueindex;
    std::map<Ipv4Address, uint32_t>* m_dstipv4_2_userindex;

    std::vector<uint32_t> m_current_link_userindex; // 当前连接的用户索引
    std::vector<uint32_t> m_before_link_userindex;  // 上一次更新连接的用户索引
};

} // namespace ns3

#endif