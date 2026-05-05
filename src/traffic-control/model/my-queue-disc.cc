#include "my-queue-disc.h"
#include "ns3/log.h"
#include "ns3/packet.h"
#include "ns3/drop-tail-queue.h"
#include "ns3/object-factory.h"

namespace ns3 {

NS_LOG_COMPONENT_DEFINE ("MyQueueDisc");

NS_OBJECT_ENSURE_REGISTERED (MyQueueDisc);

TypeId
MyQueueDisc::GetTypeId (void)
{
  static TypeId tid = TypeId ("ns3::MyQueueDisc")
    .SetParent<QueueDisc> ()
    .SetGroupName ("TrafficControl")
    .AddConstructor<MyQueueDisc> ();
  return tid;
}

MyQueueDisc::MyQueueDisc ()
{
  NS_LOG_FUNCTION (this);
}

MyQueueDisc::~MyQueueDisc ()
{
  NS_LOG_FUNCTION (this);
}

bool
MyQueueDisc::DoEnqueue (Ptr<QueueDiscItem> item)
{
  NS_LOG_FUNCTION (this << item);
  // Enqueue the packet



  return true;
}

Ptr<QueueDiscItem>
MyQueueDisc::DoDequeue (void)
{
  NS_LOG_FUNCTION (this<<item);
  // Dequeue the packet
}

Ptr<const QueueDiscItem>
MyQueueDisc::DoPeek (void) const
{
  NS_LOG_FUNCTION (this);

  if (GetInternalQueue (0)->IsEmpty ())
    {
      NS_LOG_LOGIC ("Queue empty");
      return 0;
    }

  Ptr<const QueueDiscItem> item = GetInternalQueue (0)->Peek ();
  NS_LOG_LOGIC ("Peeked at packet from queue: " << item);
  return item;
}

bool
MyQueueDisc::CheckConfig (void)
{
  NS_LOG_FUNCTION (this);

  if (GetNInternalQueues () == 0)
    {
      AddInternalQueue (CreateObjectWithAttributes<DropTailQueue<QueueDiscItem>> ("MaxSize", QueueSizeValue (GetMaxSize ())));
    }
  if (GetNInternalQueues () != 1)
    {
      NS_LOG_ERROR ("MyQueueDisc needs 1 internal queue");
      return false;
    }
  return true;
}

void
MyQueueDisc::InitializeParams (void)
{
  NS_LOG_FUNCTION (this);
  // Initialize your parameters here if needed
}

} // namespace ns3
