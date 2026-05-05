#ifndef MY_QUEUE_DISC_H
#define MY_QUEUE_DISC_H

#include "ns3/queue-disc.h"

namespace ns3 {

class MyQueueDisc : public QueueDisc
{
public:
  static TypeId GetTypeId (void);
  MyQueueDisc ();
  ~MyQueueDisc () override;
  static constexpr const char* LIMIT_EXCEEDED_DROP =
          "Queue disc limit exceeded"; //!< Packet dropped due to queue disc limit exceeded

private:
    bool DoEnqueue(Ptr<QueueDiscItem> item) override;
    Ptr<QueueDiscItem> DoDequeue() override;
    Ptr<const QueueDiscItem> DoPeek() override;
    bool CheckConfig() override;
    void InitializeParams() override;
};

} // namespace ns3

#endif /* MY_QUEUE_DISC_H */
