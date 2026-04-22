#ifndef EVALUATION_HELPER_H
#define EVALUATION_HELPER_H

#include "ns3/object-factory.h"
#include "ns3/ptr.h"

namespace ns3
{

class Evaluation;

class EvaluationHelper
{
  public:
    EvaluationHelper();

    void SetAttribute(const std::string& name, const AttributeValue& value);
    Ptr<Evaluation> Create() const;

  private:
    ObjectFactory m_factory;
};

} // namespace ns3

#endif // EVALUATION_HELPER_H
