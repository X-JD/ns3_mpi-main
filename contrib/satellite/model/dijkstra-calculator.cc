#include "dijkstra-calculator.h"

#include "ns3/ipv4-interface-container.h"
#include "ns3/ipv4.h"
#include "fstream"

#include <vector>

std::vector<std::vector<std::string>> DijkstraCalculator::CalculateFlowTablePackets(const Graph& graph, NodeContainer All_nodes, int nsat, int nplane, int ngnd) {
    std::unordered_map<int, std::unordered_map<int, std::pair<int, int>>> routingTable = generateRoutingTable(graph);
    std::vector<std::vector<std::string>> flowTables(All_nodes.GetN());
    int total_sat = nsat * nplane;
    // 用来统计与某颗卫星连接的地面站数量（卫星为接收端）
    gndnum.resize(total_sat); // 初始化 gndnum 大小
    userperdevice.resize(total_sat * 4);
    deviceUserMap.resize(total_sat * 4);
    std::vector<int> gate(All_nodes.GetN() - total_sat - ngnd); // 标记该信关站连接的是卫星哪一条馈电链路
    std::vector<int> user(ngnd); // 标记该用户连接的是卫星哪一波束
    for (int nodeindex = 0;nodeindex < static_cast<int>(All_nodes.GetN()) ;nodeindex++) {
        auto targets = routingTable[nodeindex];
//        std::cout << "node " << nodeindex << ": " << std::endl;
        Ipv4Address dst = Ipv4Address::GetZero();
        Ipv4Address gw = Ipv4Address::GetZero();
        int priority = 100;
        std::string action;
        int outputport = -100;
        int outnodeindex = -100;
        // 用来统计当前卫星连接的地面站数量（卫星为发送端）
        int usernum = 0;
        int gatewaynum = 0;
        int flag_1 = 0;
        for (const auto& target : targets) {
            dst = All_nodes.Get(target.first)->GetObject<Ipv4>()->GetAddress(1, 0).GetLocal();
            if (target.second.first == -1) {
                action = "change";
                outnodeindex = -1;
                outputport = -3;
            } else if (target.second.first == -2) {
                action = "drop";
                outnodeindex = -1;
                outputport = -1;
            } else {
                action = "forward";
                outnodeindex = target.second.first;
                if(nodeindex >= total_sat && nodeindex < total_sat + ngnd) { // 如果当前节点为地面站
                    if(target.second.first < total_sat) { // 如果下一跳节点为卫星
                        if(flag_1 == 0)
                        {
                            gndnum[target.second.first]++;
                            flag_1 = 1;
                            int device_id = target.second.first * 4 + gndnum[target.second.first] % 4;
                            userperdevice[device_id]++;
                            deviceUserMap[device_id].push_back(nodeindex - total_sat);
                        }
                        int nextdevicenum = user[nodeindex - total_sat]; // 用来指定发送到卫星的哪一个netdevice，一共四个波束（netdevice)
                        gw = All_nodes.Get(target.second.first)->GetObject<Ipv4>()->GetAddress(nextdevicenum + 1, 0).GetLocal();
                        outputport = 0;
                    }
                    // 下一跳节点不可能为其它
                } else if(nodeindex < total_sat) { // 如果当前节点为卫星
                    if(target.second.first < total_sat) { // 如果下一跳节点为卫星
                        if (target.second.second == Left_D) { // 相邻轨道面上 左侧卫星
                            outputport = m_portMaps[nodeindex][LEFT] + 6; // 从第1个p2pnetdevice发送
                            gw = All_nodes.Get(target.second.first)->GetObject<Ipv4>()->GetAddress(m_portMaps[target.second.first][RIGHT] + 6 + 1, 0).GetLocal();
                        } else if (target.second.second == Right_D) { // 相邻轨道面上 右侧卫星
                            outputport = m_portMaps[nodeindex][RIGHT] + 6; // 从第2个p2pnetdevice发送
                            gw = All_nodes.Get(target.second.first)->GetObject<Ipv4>()->GetAddress(m_portMaps[target.second.first][LEFT] + 6 + 1, 0).GetLocal();
                        } else if (target.second.second == Up_D) { // 同一个轨道面上 前一颗卫星
                            outputport = m_portMaps[nodeindex][UP] + 6; // 从第3个p2pnetdevice发送
                            gw = All_nodes.Get(target.second.first)->GetObject<Ipv4>()->GetAddress(m_portMaps[target.second.first][DOWN] + 6 + 1, 0).GetLocal();
                        } else if (target.second.second == Down_D) { // 同一个轨道面上 后一颗卫星
                            outputport = m_portMaps[nodeindex][DOWN] + 6; // 从第4个p2pnetdevice发送
                            gw = All_nodes.Get(target.second.first)->GetObject<Ipv4>()->GetAddress(m_portMaps[target.second.first][UP] + 6 + 1, 0).GetLocal();
                        }                    
                    } else if(target.second.first >= total_sat && target.second.first < total_sat + ngnd) { // 如果下一跳节点为地面站
                        gw = All_nodes.Get(target.second.first)->GetObject<Ipv4>()->GetAddress(1, 0).GetLocal();
                        user[target.second.first - total_sat] = usernum % 4;
                        usernum ++;
                        outputport = user[target.second.first - total_sat];
                    } else { // 如果下一跳节点为信关站
                        gw = All_nodes.Get(target.second.first)->GetObject<Ipv4>()->GetAddress(1, 0).GetLocal();
                        if(gate[target.second.first - total_sat - ngnd] > 0)
                        {
                            outputport = gate[target.second.first - total_sat - ngnd] + 3;
                        }
                        else
                        {
                            gatewaynum++;
                        }
                        if(gatewaynum == 1) {
                            outputport = 4; // 从第一个馈电链路发送
                            gate[target.second.first - total_sat - ngnd] = 1; // 标记该信关站连接的是卫星第一条馈电链路                            
                        } else if(gatewaynum == 2){
                            outputport = 5; // 从第二个馈电链路发送     
                            gate[target.second.first - total_sat - ngnd] = 2; // 标记该信关站连接的是卫星第二条馈电链路                        
                        }
                    }
                } else if(nodeindex >= total_sat + ngnd && nodeindex < static_cast<int>(All_nodes.GetN()) - 1) { // 如果当前节点为信关站
                    if(target.second.first < total_sat) { // 如果下一跳节点为卫星
                        if(gate[nodeindex - total_sat - ngnd] == 1) {
                            gw = All_nodes.Get(target.second.first)->GetObject<Ipv4>()->GetAddress(4 + 1, 0).GetLocal();
                        } else if(gate[nodeindex - total_sat - ngnd] == 2) {
                            gw = All_nodes.Get(target.second.first)->GetObject<Ipv4>()->GetAddress(4 + 2, 0).GetLocal();    
                        }
                        outputport = 0; // 从第一个馈电链路发送
                    } else if(target.second.first >= static_cast<int>(All_nodes.GetN()) - 1) { // 如果下一跳节点为NOCC
                        gw = All_nodes.Get(target.second.first)->GetObject<Ipv4>()->GetAddress( nodeindex - total_sat - ngnd + 1, 0).GetLocal();
                        outputport = 1;
                    }
                } else { // 当前节点为NOCC
                    gw = All_nodes.Get(target.second.first)->GetObject<Ipv4>()->GetAddress(2, 0).GetLocal();
                    outputport = target.second.first - total_sat - ngnd;
                }
            }
            std::stringstream ss;
            ss << dst << "," << gw << "," << priority << "," << action << "," << outputport << "," << outnodeindex;
            
            // if (nodeindex < total_sat) {
            //     std::cout << nodeindex << ": " << ss.str() << std::endl;
            // }
            flowTables[nodeindex].push_back(ss.str());
        }
    }
    return flowTables;
}


std::unordered_map<int, std::pair<double, int>> DijkstraCalculator::dijkstra(const Graph& graph, int start)
{
    std::unordered_map<int, std::pair<double, int>> distances;
    for (int i = 0; i < graph.size(); ++i)
    {
        distances[i] = {std::numeric_limits<double>::infinity(), -1};
    }
    distances[start] = {0.0, start};

    using P = std::pair<double, int>;
    std::priority_queue<P, std::vector<P>, std::greater<P>> pq;
    pq.emplace(0.0, start);

    while (!pq.empty())
    {
        double dist = pq.top().first;
        int u = pq.top().second;
        pq.pop();

        if (dist > distances[u].first)
            continue;

        for (const auto& neighbor : graph.getNeighbors(u))
        {
            int v = neighbor.first;
            double weight = neighbor.second;

            if (distances[u].first + weight < distances[v].first)
            {
                distances[v] = {distances[u].first + weight, u};
                pq.emplace(distances[v].first, v);
            }
        }
    }
    return distances;
}

std::unordered_map<int, std::unordered_map<int, std::pair<int, int>>> DijkstraCalculator::generateRoutingTable(const Graph& graph)
{
    std::unordered_map<int, std::unordered_map<int, std::pair<int, int>>> routingTable;

    for (int start = 0; start < graph.size(); ++start)
    {
        std::unordered_map<int, std::pair<double, int>> distances = dijkstra(graph, start);

        for (int dest = 0; dest < graph.size(); ++dest)
        {
            if (start != dest)
            {
                int nextHop = dest;
                if (distances[nextHop].second == -1)
                {
                    routingTable[start][dest] = std::make_pair(-2, None_D);
                    continue;
                }
                while (distances[nextHop].second != start)
                {
                    nextHop = distances[nextHop].second;
                }
                int direction = calculateDirection(start, nextHop, graph);
                routingTable[start][dest] = std::make_pair(nextHop, direction);
            }
        }
        routingTable[start][start] = std::make_pair(-1, None_D);
    }

    return routingTable;
}

int DijkstraCalculator::calculateDirection(int currentNode, int nextHop, const Graph& graph) {
    // 根据 currentNode 和 nextHop 计算方向
    auto neighbors = graph.getNeighbors(currentNode);
//    std::cout << neighbors.size()  << std::endl;
    int direction = -1;
    for(auto neighbor : neighbors)
    {
        direction ++;
        if(nextHop == neighbor.first)
        {
            return direction;
        }
    }
    return None_D;
}

const std::vector<int>& DijkstraCalculator::GetGndNum() const {
    return gndnum;
}

// 计算时隙表的函数
std::vector<std::vector<int>> DijkstraCalculator::CalculateTimeslotTable(int start_time, int slot_duration, int timeslot_duration ,int total_users) {
    std::vector<std::vector<int>> timeslotTable;
    timeslotTable.resize(total_users + 1);
    int total_slots = slot_duration / timeslot_duration;

    // 打开文件用于输出
    std::ofstream outFile("timeslot_table.txt");
    if (!outFile.is_open()) {
        std::cerr << "Failed to open file for writing timeslot table." << std::endl;
        return timeslotTable;
    }

    for (size_t i = 0; i < userperdevice.size(); ++i) {
        int num_users = userperdevice[i];
        if (num_users > 0) {
            int slots_per_user = total_slots / num_users;
            for (int j = 0; j < num_users; ++j) {
                std::vector<int> user_timeslots;
                user_timeslots.push_back(start_time); // 开始时间
                for (int k = 0; k < slots_per_user; ++k) {
                    user_timeslots.push_back(j + k * num_users); // 时隙位置
                }
                int user_id = deviceUserMap[i][j];
                timeslotTable[user_id] = user_timeslots;
                timeslotTable.push_back(user_timeslots);
                // 将用户的时隙信息写入文件
                outFile << "User " << user_id << ": ";
                for (int slot : user_timeslots) {
                    outFile << slot << " ";
                }
                outFile << std::endl;
            }
        }
    }
    // 关闭文件
    outFile.close();
    return timeslotTable;
}
std::vector<std::map<Direction, uint32_t>>
DijkstraCalculator::GetportMaps()
{
    return m_portMaps;
}

void
DijkstraCalculator::SetportMaps(std::vector<std::map<Direction, uint32_t>> portMaps)
{
    m_portMaps = portMaps;
}