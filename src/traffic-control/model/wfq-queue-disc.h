#ifndef WFQ_QUEUE_DISC_H
#define WFQ_QUEUE_DISC_H

#include "ns3/queue-disc.h"
#include <map>
#include <queue>
#include<utility>
#include<vector>
namespace ns3 {

typedef std::pair<Ptr<QueueDiscItem>, double> packpair;
typedef std::vector<uint32_t> Weightmap;
typedef std::queue<double> Timequeue;
typedef std::vector<Timequeue> Timequeuevector;
typedef std::vector<double> BeginTimevector;


class WfqQueueDisc : public QueueDisc {
public:
  static TypeId GetTypeId(void);
  WfqQueueDisc();
  virtual ~WfqQueueDisc();
  void SetFlowWeight(uint32_t flowId, uint32_t weight);
  double testwfq();
  void SetWeight(Weightmap weights);
  void Status();

protected:
  virtual bool DoEnqueue(Ptr<QueueDiscItem> item);
  virtual Ptr<QueueDiscItem> DoDequeue(void);
  virtual Ptr<const QueueDiscItem> DoPeek() override;
  virtual bool CheckConfig(void);
  uint32_t GetFlowId(Ptr<QueueDiscItem> item) const;
  virtual void InitializeParams() override;

private:
  double rate;

  uint32_t m_Nflows;

  Weightmap m_weights2flow;

  Timequeuevector m_virtualTime;

  BeginTimevector m_beginTime;
};
std::ostream& operator<<(std::ostream& os, const Weightmap& weightmap);
std::istream& operator>>(std::istream& is, Weightmap& weightmap);
ATTRIBUTE_HELPER_HEADER(Weightmap);

} // namespace ns3

#endif // WFQ_QUEUE_DISC_H
