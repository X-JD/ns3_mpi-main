#include "wfq-queue-disc.h"

#include "ns3/ipv4-queue-disc-item.h"
#include "ns3/log.h"
#include "ns3/queue.h"
#include "ns3/simulator.h"
#include <ns3/core-module.h>

#include <algorithm>
#include <iterator>
// #include"ns3/socket.h"
#include "ns3/object-factory.h"

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("WfqQueueDisc");

ATTRIBUTE_HELPER_CPP(Weightmap);

NS_OBJECT_ENSURE_REGISTERED(WfqQueueDisc);

std::ostream&
operator<<(std::ostream& os, const Weightmap& weightmap)
{
    std::copy(weightmap.begin(), weightmap.end() - 1, std::ostream_iterator<uint16_t>(os, " "));
    os << weightmap.back();
    return os;
}

std::istream&
operator>>(std::istream& is, Weightmap& weightmap)
{
    for (int i = 0; i < 5; i++)
    {
        if (!(is >> weightmap[i]))
        {
            NS_FATAL_ERROR("Incomplete weightmap specification ("
                           << i << " values provided, 16 required)");
        }
    }
    return is;
}

// TypeId WfqQueueDisc::GetTypeId(void) {
//   static TypeId tid = TypeId("ns3::WfqQueueDisc")
//     .SetParent<QueueDisc>()
//     .SetGroupName("TrafficControl")
//     .AddConstructor<WfqQueueDisc>()
//     .AddAttribute("Nflows",
//                   "The number of flows.",
//                   UintegerValue(5),
//                   MakeUintegerAccessor(&WfqQueueDisc::m_Nflows),
//                   MakeUintegerChecker<uint32_t>())
//     .AddAttribute("Weightmap",
//                   "The weight to flow mapping.",
//                   WeightmapValue(Weightmap{{1,1,1,1,1}}),
//                   MakeWeightmapAccessor(&WfqQueueDisc::m_weights2flow),
//                   MakeWeightmapChecker());
//   return tid;
// }
TypeId
WfqQueueDisc::GetTypeId()
{
    static TypeId tid = TypeId("ns3::WfqQueueDisc")
                            .SetParent<QueueDisc>()
                            .SetGroupName("TrafficControl")
                            .AddConstructor<WfqQueueDisc>()
                            .AddAttribute("Rate",
                                          "The rate of the flow.",
                                          DoubleValue(5000000.0),
                                          MakeDoubleAccessor(&WfqQueueDisc::rate),
                                          MakeDoubleChecker<double>());
    return tid;
}

WfqQueueDisc::WfqQueueDisc()
    : QueueDisc(QueueDiscSizePolicy::MULTIPLE_QUEUES, QueueSizeUnit::PACKETS)
{
    m_Nflows = 5;

    NS_LOG_FUNCTION(this);

    m_weights2flow.resize(m_Nflows);

    for (uint32_t i = 0; i < m_Nflows; i++)
    {
        m_weights2flow[i] = 1;

        m_beginTime.push_back(0.0);

        Timequeue tq;

        m_virtualTime.push_back(tq);
    }
}

WfqQueueDisc::~WfqQueueDisc()
{
    NS_LOG_FUNCTION(this);
}

void
WfqQueueDisc::SetWeight(Weightmap weights)
{
    m_weights2flow.resize(weights.size());

    m_weights2flow = weights;

    m_Nflows = weights.size();

    for (uint32_t i = 0; i < m_Nflows; i++)
    {
        m_beginTime.push_back(0.0);

        Timequeue tq;

        m_virtualTime.push_back(tq);
    }
    NS_LOG_INFO("SetWeight - Weightmap: " << weights);
}

double
WfqQueueDisc::testwfq()
{
    return 1.0;
}

void
WfqQueueDisc::SetFlowWeight(uint32_t flowId, uint32_t weight)
{
    m_weights2flow[flowId] = weight;
}

bool
WfqQueueDisc::DoEnqueue(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this << item);

    uint32_t flowId = GetFlowId(item);

    bool retval = GetInternalQueue(flowId)->Enqueue(item);

    if (!retval)
    {
        NS_LOG_INFO("Packet enqueue failed. Check the size of the internal queues");
        return false;
    }


    double arrivalTime = Simulator::Now().GetSeconds();
    
    double currentTime = m_beginTime[flowId];

    double finishTime = arrivalTime > currentTime
                            ? arrivalTime + (item->GetSize() / m_weights2flow[flowId] / rate * 8)
                            : currentTime + (item->GetSize() / m_weights2flow[flowId] / rate * 8);

    m_beginTime[flowId] = finishTime;

    m_virtualTime[flowId].push(finishTime);

    NS_LOG_INFO("Enqueue - Arrival Time: " << arrivalTime << ", Virtual Finish Time: " << finishTime
                                           << ", Queue ID: " << flowId
                                           << ",Flow weight:" << m_weights2flow[flowId]
                                           << ",Packet size:" << item->GetSize() << std::endl);

    return true;
}

Ptr<QueueDiscItem>
WfqQueueDisc::DoDequeue(void)
{
    NS_LOG_FUNCTION(this);

    double minFinishTime = std::numeric_limits<double>::max();

    uint32_t minFlowId = 0;

    for (uint32_t i = 0; i < m_Nflows; i++)
    {
        if (!m_virtualTime[i].empty() && m_virtualTime[i].front() < minFinishTime)
        {
            minFinishTime = m_virtualTime[i].front();

            minFlowId = i;
        }
    }

    Ptr<QueueDiscItem> item;

    if (item == GetInternalQueue(minFlowId)->Dequeue())
    {
        double virtualFinishTime = m_virtualTime[minFlowId].front();

        m_virtualTime[minFlowId].pop();

        NS_LOG_INFO("Dequeue - Virtual Finish Time: "
                    << virtualFinishTime << ", Queue ID: " << minFlowId
                    << ",Packet Size:" << item->GetSize() << std::endl);

        if (m_virtualTime[minFlowId].empty())
        {
            m_beginTime[minFlowId] = 0.0;
        }
    }

    return item;
}

Ptr<const QueueDiscItem>
WfqQueueDisc::DoPeek(void) const
{
    NS_LOG_FUNCTION(this);

    double minFinishTime = std::numeric_limits<double>::max();

    uint32_t minFlowId = 0;

    for (uint32_t i = 0; i < m_Nflows; i++)
    {
        if (!m_virtualTime[i].empty() && m_virtualTime[i].front() < minFinishTime)
        {
            minFinishTime = m_virtualTime[i].front();

            minFlowId = i;
        }
    }

    auto item = GetInternalQueue(minFlowId)->Peek();

    return item;
}

bool
WfqQueueDisc::CheckConfig(void)
{
    NS_LOG_FUNCTION(this);

    if (GetNInternalQueues() == 0)
    {
        NS_LOG_ERROR("WfqQueueDisc needs at least one internal queue");

        return false;
    }
    return true;
}

uint32_t
WfqQueueDisc::GetFlowId(Ptr<QueueDiscItem> item) const
{
    // 使用 ns3::UniformRandomVariable 生成 0 到 4 的随机数
    Ptr<UniformRandomVariable> uv = CreateObject<UniformRandomVariable>();
    uv->SetAttribute("Min", DoubleValue(0));
    uv->SetAttribute("Max", DoubleValue(4));
    return uv->GetInteger();
}

void
WfqQueueDisc::InitializeParams()
{
    NS_LOG_FUNCTION(this);
}

void
WfqQueueDisc::Status(){
    std::cout << "WfqQueueDisc Status" << std::endl;
    std::cout << "the number of flows: " << m_Nflows << std::endl;
    std::cout << "the weight of the flows: " << m_weights2flow << std::endl;
    std::cout << "the rate of the flow: " << rate <<" bps"<< std::endl;
}
} // namespace ns3
