#ifndef NOCC_CALCULATOR_H
#define NOCC_CALCULATOR_H

#include <vector>
#include "flowtable.h"

#include "ns3/graph.h"
#include "ns3/ipv4-interface-container.h"

class NOCCCalculator {
public:
    virtual ~NOCCCalculator() {}
    
    // virtual std::vector<std::string> CalculateFlowTablePackets(const Graph& graph) = 0;
    virtual std::vector<std::vector<std::string>> CalculateFlowTablePackets(const Graph& graph, NodeContainer All_nodes, int nsat, int nplane,int ngnd) = 0;
};

#endif // FLOW_TABLE_CALCULATOR_H
