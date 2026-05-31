#include "algorithm-data-structs.h"
#include "ns3/graph.h"  // 或你定义 Graph 类的头文件

namespace ns3 {

std::map<int, std::vector<std::pair<int, double>>> ConvertGraphToMap(const Graph& g)
{
    std::map<int, std::vector<std::pair<int, double>>> result;
    for (int i = 0; i < g.size(); ++i)
    {
        result[i] = g.getNeighbors(i);
    }
    return result;
}

std::map<int, std::vector<std::pair<int, double>>> ConvertSatGraphToMap(const Graph& g)
{
    std::map<int, std::vector<std::pair<int, double>>> result;
    for (int i = 0; i < g.satGraphSize(); ++i)
    {
        result[i] = g.getSatNeighbors(i);
    }
    return result;
}

std::vector<BusinessSimple> ConvertBusinessExtToSimple(const std::vector<BusinessExt>& extList)
{
    std::vector<BusinessSimple> simpleList;
    simpleList.reserve(extList.size());
    for (const auto& ext : extList)
    {
        simpleList.push_back(BusinessSimple{
            ext.FlowID,
            ext.SourceUserID,
            static_cast<uint32_t>(ext.DestinationUserID)
        });
    }
    return simpleList;
}

std::vector<BusinessSimpleLBBD> ConvertBusinessExtToSimpleLBBD(const std::vector<BusinessExt>& extList)
{
    std::vector<BusinessSimpleLBBD> simpleList;
    simpleList.reserve(extList.size());
    for (const auto& ext : extList)
    {
        simpleList.push_back(BusinessSimpleLBBD{
            ext.FlowID,
            ext.SourceUserID,
            ext.DestinationUserID,
            static_cast<int>(ext.Weight),
            static_cast<int>(ext.RequiredBandwidth)
        });
    }
    return simpleList;
}

AlgorithmInputDataLBBD ConvertToLBBDInputData(const std::map<int, std::vector<std::pair<int, double>>>& graph, 
                                              const std::vector<BusinessExt>& businesses,
                                              int currentTime,
                                              const std::string& algo_type,
                                              int orbitNum,
                                              int orbitSat)
{
    AlgorithmInputDataLBBD lbbdData;
    lbbdData.Graph = graph;
    lbbdData.Businesses = ConvertBusinessExtToSimpleLBBD(businesses);
    lbbdData.CurrentTime = currentTime;
    lbbdData.Algo_Type = algo_type;  // 添加算法类型
    lbbdData.orbitNum = orbitNum;     // 添加轨道编号
    lbbdData.orbitSat = orbitSat;     // 添加卫星编号
    return lbbdData;
}

} // namespace ns3
