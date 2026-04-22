#ifndef ALGORITHM_DATA_STRUCTS_H
#define ALGORITHM_DATA_STRUCTS_H

#include <map>
#include <vector>
#include <utility>  // for std::pair
#include "nlohmann/json.hpp"// JSON 库
#include "ns3/graph.h"  
#include "ns3/business-manager-helper.h"

namespace ns3
{
    // ========== Graph转换函数 ==========

    std::map<int, std::vector<std::pair<int, double>>> ConvertGraphToMap(const Graph& g);

    // 如果你还想支持 m_satgraph 的转换
    std::map<int, std::vector<std::pair<int, double>>> ConvertSatGraphToMap(const Graph& g);

    // ========== 基础业务结构体 ==========
    struct BusinessSimple {
        int BusinessID;
        int SourceUserID;
        uint32_t DestinationUserID;
    };

    // ========== LBBD算法专用结构体 ==========
    struct BusinessSimpleLBBD {
        int BusinessID;
        int SourceUserID;
        int DestinationUserID;
        int BusinessWeight;
        int BusinessBandwidth;
    };

    struct AlgorithmInputDataLBBD {
        std::map<int, std::vector<std::pair<int, double>>> Graph;
        std::vector<BusinessSimpleLBBD> Businesses;
        int CurrentTime;
        std::string Algo_Type;  // 添加算法类型
        int orbitNum;           // 轨道编号
        int orbitSat;           // 卫星编号
    };

    // ========== 转换函数 ==========
    std::vector<BusinessSimple> ConvertBusinessExtToSimple(const std::vector<BusinessExt>& extList);
    std::vector<BusinessSimpleLBBD> ConvertBusinessExtToSimpleLBBD(const std::vector<BusinessExt>& extList);
    AlgorithmInputDataLBBD ConvertToLBBDInputData(const std::map<int, std::vector<std::pair<int, double>>>& graph, 
                                                  const std::vector<BusinessExt>& businesses,
                                                  int currentTime,
                                                  const std::string& algo_type,
                                                  int orbitNum,
                                                  int orbitSat);

    struct AlgorithmInputData {
        std::map<int, std::vector<std::pair<int, double>>> Graph;
        std::vector<BusinessSimple> Businesses;
        int CurrentTime;
    };

    // ========== JSON 序列化 ==========

    // 序列化 std::pair<int, double>
    inline void to_json(nlohmann::json& j, const std::pair<int, double>& p)
    {
        j = nlohmann::json{{"first", p.first}, {"second", p.second}};
    }

    inline void from_json(const nlohmann::json& j, std::pair<int, double>& p)
    {
        j.at("first").get_to(p.first);
        j.at("second").get_to(p.second);
    }

    // Business 和 NrmInputData 序列化定义
    NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(BusinessSimple, BusinessID, SourceUserID, DestinationUserID)
    NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(BusinessSimpleLBBD, BusinessID, SourceUserID, DestinationUserID, BusinessWeight, BusinessBandwidth)
    NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(AlgorithmInputData, Graph, Businesses, CurrentTime)
    NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(AlgorithmInputDataLBBD, Graph, Businesses, CurrentTime, Algo_Type, orbitNum, orbitSat)
    

} // namespace ns3

#endif // ALGORITHM_DATA_STRUCTS_H
