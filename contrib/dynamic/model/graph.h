#ifndef GRAPH_H
#define GRAPH_H

#include "ns3/julian-date.h"
#include "ns3/node-container.h"
#include "ns3/vector.h"
#include "ns3/simulator-parameter-module.h"

#include <iostream>
#include <limits>
#include <queue>
#include <unordered_map>
#include <vector>

using namespace ns3;

// double sat_visible_angle = 0.262;
// double GS_visible_angle = 0.262;

// 使用邻接表表示图
class Graph
{
public:
    Graph() : adjList(0), m_satgraph(0) {}
    Graph(int n)
        : adjList(n), m_satgraph(n)
    {
    }

    void addEdge(int u, int v, double weight)
    {
        adjList[u].emplace_back(v, weight);
        // adjList[v].emplace_back(u, weight); // 如果是无向图，可以启用这行
    }

    void addSatEdge(int u, int v, double weight)
    {
        m_satgraph[u].emplace_back(v, weight);
    }

    const std::vector<std::pair<int, double>>& getNeighbors(int u) const
    {
        return adjList[u];
    }

    const std::vector<std::pair<int, double>>& getSatNeighbors(int u) const
    {
        return m_satgraph[u];
    }

    int size() const
    {
        return adjList.size();
    }

    int satGraphSize() const
    {
        return m_satgraph.size();
    }

    std::unordered_map<int, int> UserToSatelliteMap; // 地面用户到卫星的映射关系
    const std::unordered_map<int, int>& GetUserToSatelliteMap() const
    {
        return UserToSatelliteMap;
    }

    std::unordered_map<int, int> GatewayToSatelliteMap; // 信关站到卫星的映射关系
    const std::unordered_map<int, int>& GetGatewayToSatelliteMap() const
    {
        return GatewayToSatelliteMap;
    }

private:
    std::vector<std::vector<std::pair<int, double>>> adjList;   // 完整的邻接表
    std::vector<std::vector<std::pair<int, double>>> m_satgraph; // 卫星和信关站的邻接表
};

/**
 * @brief 给定卫星位置、地面用户位置、信关站位置、地面用户可视角度、信关站可视角度，生成图
 * @param satellites 卫星的位置
 * @param GroundUsers 地面用户的位置
 * @param Gateways 信关站的位置
 * @param NOCC NOCC的位置
 * @param num_orbits 轨道数
 * @param num_orbit_satellites 每个轨道的卫星数
 * @param phase_factor 相位因子
 * @param GroundUser_visible_angles 地面用户的可见角度
 * @param Gateway_visible_angles 信关站的可见角度
 * @return 返回生成的图Graph
 */
Graph GenerateGraph(const std::vector<Vector3D>& satellites,
                    const std::vector<Vector3D>& GroundUsers,
                    const std::vector<Vector3D>& Gateways,
                    const Vector3D& NOCC,
                    const int num_orbits,
                    const int num_orbit_satellites,
                    const int phase_factor,
                    const std::vector<double>& GroundUser_visible_angles,
                    const std::vector<double>& Gateway_visible_angles);

/**
 * @brief 给定卫星节点、地面用户节点、信关站节点，自行获取位置和可视角度，生成图
 * @param satellites 卫星节点
 * @param GroundUsers 地面用户节点
 * @param Gateways 信关站节点
 * @param NOCC NOCC节点
 * @param num_orbits 轨道数
 * @param num_orbit_satellites 每个轨道的卫星数
 * @param phase_factor 相位因子
 * @return 返回生成的图Graph
 */
Graph GenerateGraph(const NodeContainer& satellites,
                    const NodeContainer& GroundUsers,
                    const NodeContainer& Gateways,
                    const NodeContainer& NOCC,
                    const int num_orbits,
                    const int num_orbit_satellites,
                    const int phase_factor);

/**
 * @brief 给定卫星节点、地面用户节点、信关站节点、儒略时间，自行获取给定时间的位置，生成图
 * @param satellites 卫星节点
 * @param GroundUsers 地面用户节点
 * @param Gateways 信关站节点
 * @param NOCC NOCC节点
 * @param num_orbits 轨道数
 * @param num_orbit_satellites 每个轨道的卫星数
 * @param phase_factor 相位因子
 * @param JulianTime 儒略时间
 * @return 返回生成的图Graph
 */
Graph GenerateGraph(const NodeContainer& satellites,
                    const NodeContainer& GroundUsers,
                    const NodeContainer& Gateways,
                    const NodeContainer& NOCC,
                    const int num_orbits,
                    const int num_orbit_satellites,
                    const int phase_factor,
                    const JulianDate& JulianTime);

/**
 * @brief 给定卫星节点、地面用户节点、信关站节点、距仿真开始的时间，自行获取给定时间的位置，生成图
 * @param satellites 卫星节点
 * @param GroundUsers 地面用户节点
 * @param Gateways 信关站节点
 * @param NOCC NOCC节点
 * @param num_orbits 轨道数
 * @param num_orbit_satellites 每个轨道的卫星数
 * @param phase_factor 相位因子
 * @param time 距仿真开始的时间
 * @return 返回生成的图Graph
 */
Graph GenerateGraph(const NodeContainer& satellites,
                    const NodeContainer& GroundUsers,
                    const NodeContainer& Gateways,
                    const NodeContainer& NOCC,
                    const int num_orbits,
                    const int num_orbit_satellites,
                    const int phase_factor,
                    const Time& time);

// // Dijkstra算法用于计算单源最短路径
// /**
//  * @brief 给定图，计算单源最短路径
//  * @param graph Graph类型的图
//  * @param start 源节点
//  * @return 返回最短路径 std::unordered_map<int, std::pair<double, int>>
//  *          (int表示目的节点，double表示距离，int表示下一跳节点)
//  */
// std::unordered_map<int, std::pair<double, int>> dijkstra(const Graph& graph, int start);


// // Dijkstra算法用于计算单源最短路径
// std::unordered_map<int, std::pair<double, int>> dijkstra(const Graph& graph, int start);

// // 给定图，生成路由表
// std::unordered_map<int, std::unordered_map<int, int>> generateRoutingTable(const Graph& graph);

/**
 * @brief 根据星座配置生成仅包含卫星的图（不连接用户和信关站）
 * @param satellites 卫星节点容器
 * @param constellation 星座配置参数
 * @return 返回生成的星座图Graph
 */
Graph GenerateConstellationGraph(const NodeContainer& satellites,
                                const ConstellationConfig& constellation);
Graph GenerateConstellationGraph(const NodeContainer& satellites,
                                 const NodeContainer& Gateways,
                                 const ConstellationConfig& constellation);
Graph GenerateConstellationGraphWithUsers(const NodeContainer& satellites,
                                          const NodeContainer& GroundUsers,
                                          const NodeContainer& Gateways,
                                          const ConstellationConfig& constellation);

/**
 * @brief 合并多个星座图
 * @param graphs 要合并的图列表
 * @param nodeOffsets 每个图的节点偏移量（用于避免节点ID冲突）
 * @return 返回合并后的图
 */
Graph MergeConstellationGraphs(const std::vector<Graph>& graphs,
                              const std::vector<int>& nodeOffsets);

Graph GenerateGraphDGM(const NodeContainer& satellites,
                       const NodeContainer& GroundUsers,
                       const NodeContainer& Gateways,
                       const NodeContainer& NOCC,
                       const ConstellationConfig& constellation);

Graph GenerateGraphDGM(const NodeContainer& satellites,
                       const NodeContainer& GroundUsers,
                       const NodeContainer& Gateways,
                       const NodeContainer& NOCC,
                       const int num_orbits,
                       const int num_orbit_satellites,
                       const int phase_factor,
                       const int inter_orbit_link_count = 3);

Graph GenerateGraphDGM(const std::vector<Vector3D>& satellites,
                       const std::vector<Vector3D>& GroundUsers,
                       const std::vector<Vector3D>& Gateways,
                       const Vector3D& NOCC,
                       const ConstellationConfig& constellation);

Graph GenerateGraphDGM(const std::vector<Vector3D>& satellites,
                       const std::vector<Vector3D>& GroundUsers,
                       const std::vector<Vector3D>& Gateways,
                       const Vector3D& NOCC,
                       const int num_orbits,
                       const int num_orbit_satellites,
                       const int phase_factor,
                       const int inter_orbit_link_count = 3);

Graph SetSGW(Graph mergedGraph,
             std::vector<std::pair<uint32_t, uint32_t>>& sgwList,
             NodeContainer& AllNodes);

#endif // GRAPH_H
