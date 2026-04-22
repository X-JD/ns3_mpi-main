#ifndef DIJKSTRA_CALCULATOR_H
#define DIJKSTRA_CALCULATOR_H

#include "NOCC-calculator.h"
#include "flowtable.h"
#include <unordered_map>
#include <vector>
#include <limits>
#include <queue>
#include <utility>

#include "ns3/graph.h" // 假设Graph类已定义
#include "ns3/ipv4-interface-container.h"

// 定义方向的宏
#define Left_D 0
#define Right_D 1
#define Up_D 2
#define Down_D 3
#define None_D 4

enum Direction {LEFT, RIGHT, UP, DOWN};

class DijkstraCalculator : public NOCCCalculator {
public:
    DijkstraCalculator() {} // 添加构造函数 
    ~DijkstraCalculator() override {};
    // nsat：每个轨道面上卫星数 nplane：轨道面数    
    std::vector<std::vector<std::string>> CalculateFlowTablePackets(const Graph& graph, NodeContainer All_nodes, int nsat, int nplane, int ngnd) override; 

    const std::vector<int>& GetGndNum() const;
    // 计算时隙表的函数
    std::vector<std::vector<int>> CalculateTimeslotTable(int start_time, int slot_duration, int timeslot_duration, int total_users);
    void SetportMaps(std::vector<std::map<Direction, uint32_t>> portMaps);
    std::vector<std::map<Direction, uint32_t>> GetportMaps();
private:
    std::unordered_map<int, std::pair<double, int>> dijkstra(const Graph& graph, int start);
    // 返回<源节点，<目的节点，<下一跳节点，下一跳方向>>>
    std::unordered_map<int, std::unordered_map<int, std::pair<int, int>>> generateRoutingTable(const Graph& graph);

    int calculateDirection(int currentNode, int nextHop, const Graph& graph);

    std::vector<int> gndnum;
    std::vector<int> userperdevice;
    std::vector<std::vector<int>> deviceUserMap;
    std::vector<std::map<Direction, uint32_t>> m_portMaps;
};

#endif // DIJKSTRA_FLOW_TABLE_CALCULATOR_H
