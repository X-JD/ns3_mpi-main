#include "evaluation.h"

#include "ns3/log.h"

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("Evaluation");
NS_OBJECT_ENSURE_REGISTERED(Evaluation);

TypeId
Evaluation::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::Evaluation")
            .SetParent<Object>()
            .SetGroupName("evaluation")
            .AddConstructor<Evaluation>()
            .AddAttribute("Label",
                          "A placeholder label for evaluation-related components.",
                          StringValue("default"),
                          MakeStringAccessor(&Evaluation::m_label),
                          MakeStringChecker());
    return tid;
}

Evaluation::Evaluation()
    : m_label("default")
{
    NS_LOG_FUNCTION(this);
}

Evaluation::~Evaluation()
{
    NS_LOG_FUNCTION(this);
}

void
Evaluation::SetLabel(const std::string& label)
{
    m_label = label;
}

std::string
Evaluation::GetLabel() const
{
    return m_label;
}

} // namespace ns3
