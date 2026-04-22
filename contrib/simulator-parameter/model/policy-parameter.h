#ifndef POLICY_PARAMETER_H
#define POLICY_PARAMETER_H

#include "ns3/core-module.h"
#include <string>
#include <iostream>

using namespace ns3;

// 网络策略结构体
struct Policy {
    std::string intraDomainRouting;    // 单域路由算法
    std::string interDomainRouting;    // 多域路由算法
    std::string gatewayScheduling;     // 跨域网关调度策略
    std::string queueScheduling;       // 队列调度策略
};

class PolicyConfig : public Object {
public:
    static TypeId GetTypeId();

    PolicyConfig() {}

    // 文件加载函数
    void LoadFromFile(const std::string& filename);

    // 直接作为public成员变量
    std::string intraDomainRouting;             // 单域路由算法
    std::string interDomainRouting;             // 多域路由算法
    std::string gatewayScheduling;              // 跨域网关调度策略
    std::string queueScheduling;                // 队列调度策略

    // 为了兼容性保留的getter/setter方法
    std::string GetIntraDomainRouting() const { return intraDomainRouting; }
    void SetIntraDomainRouting(std::string val) { intraDomainRouting = val; }

    std::string GetInterDomainRouting() const { return interDomainRouting; }
    void SetInterDomainRouting(std::string val) { interDomainRouting = val; }

    std::string GetGatewayScheduling() const { return gatewayScheduling; }
    void SetGatewayScheduling(std::string val) { gatewayScheduling = val; }

    std::string GetQueueScheduling() const { return queueScheduling; }
    void SetQueueScheduling(std::string val) { queueScheduling = val; }
};


#endif // POLICY_PARAMETER_H
