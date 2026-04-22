#include "evaluation-helper.h"

#include "ns3/evaluation.h"

namespace ns3
{

EvaluationHelper::EvaluationHelper()
{
    m_factory.SetTypeId("ns3::Evaluation");
}

void
EvaluationHelper::SetAttribute(const std::string& name, const AttributeValue& value)
{
    m_factory.Set(name, value);
}

Ptr<Evaluation>
EvaluationHelper::Create() const
{
    return m_factory.Create<Evaluation>();
}

} // namespace ns3
