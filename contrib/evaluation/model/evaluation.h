#ifndef EVALUATION_H
#define EVALUATION_H

#include "ns3/object.h"
#include "ns3/string.h"

namespace ns3
{

class Evaluation : public Object
{
  public:
    static TypeId GetTypeId();

    Evaluation();
    ~Evaluation() override;

    void SetLabel(const std::string& label);
    std::string GetLabel() const;

  private:
    std::string m_label;
};

} // namespace ns3

#endif // EVALUATION_H
