#include "ns3/core-module.h"
#include "ns3/evaluation-helper.h"
#include "ns3/evaluation.h"

using namespace ns3;

int
main(int argc, char* argv[])
{
    EvaluationHelper helper;
    Ptr<Evaluation> evaluation = helper.Create();
    NS_ABORT_MSG_IF(evaluation == nullptr, "Failed to create Evaluation object");
    return 0;
}
