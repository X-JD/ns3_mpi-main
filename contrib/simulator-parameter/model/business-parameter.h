#ifndef BUSINESS_PARAMETER_H
#define BUSINESS_PARAMETER_H

#include "ns3/core-module.h"
#include <iostream>
#include <vector>
#include <string>

using namespace ns3;

// QoS结构体
struct QoS {
    int maxDelay;       // 最大时延 (ms)
    int maxJitter;      // 最大抖动 (ms)
    float lossRate;     // 丢包率 (0~1)
};

class BusinessConfig : public Object {
public:
    static TypeId GetTypeId(void);
    BusinessConfig() {}

    void LoadFromFile(const std::string& filename);

    // 直接作为public成员变量
    int type;                                    // 业务类型标识符
    float ratio;                                 // 该业务类的资源比例 (0 ~ 1)
    QoS qos;                                     // QoS参数

    // 为了兼容性保留的getter/setter方法
    int GetType() const { return type; }
    void SetType(int value) { type = value; }

    double GetRatio() const { return ratio; }
    void SetRatio(double value) { ratio = value; }

    int GetMaxDelay() const { return qos.maxDelay; }
    void SetMaxDelay(int value) { qos.maxDelay = value; }

    int GetMaxJitter() const { return qos.maxJitter; }
    void SetMaxJitter(int value) { qos.maxJitter = value; }

    double GetLossRate() const { return qos.lossRate; }
    void SetLossRate(double value) { qos.lossRate = value; }

private:
    // 移除原来的私有成员
    std::string EncodeQoSVector() const;
    void DecodeQoSVector(const std::string& jsonStr);
};


#endif // BUSINESS_PARAMETER_H
