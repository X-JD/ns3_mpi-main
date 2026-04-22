#ifndef ALGORITHM_INTERFACE_H
#define ALGORITHM_INTERFACE_H

#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include "ns3/internet-module.h"
#include "ns3/applications-module.h"
#include "ns3/nrm-tcp-client.h"
#include "ns3/nrm-tcp-server.h"
#include "ns3/nrm-data-structs.h"
#include "algorithm-data-structs.h"

#include "nlohmann/json.hpp"

#include <iostream>
#include <memory>

namespace ns3 {

using json = nlohmann::json;

inline void HandleReceivedBusinesses(AcceptedBusinessesData* data)
{
    std::cout << "接收到回传业务结果：" << std::endl;
    for (const auto& [businessId, path] : data->businesses) {
        std::cout << "Business ID: " << businessId << " Path: ";
        for (int node : path) {
            std::cout << node << " ";
        }
        std::cout << std::endl;
    }
}
inline void sendtonrm(AlgorithmInputData inputData,
    const std::string& goServerIp = "127.0.0.1",
    uint16_t ns3ClientPort = 9090)
{
    std::string jsonData = json(inputData).dump(4);

    Simulator::Schedule(Seconds(0.1), [=]() {
        auto nrmClient = std::make_shared<NrmTcpClient>();
        std::cout << "正在向 NRM 服务器发送 JSON 数据..." << std::endl;
        std::cout << "尝试连接到 NRM 服务器，地址为 " << goServerIp << ":" << ns3ClientPort << std::endl;

        if (nrmClient->Connect(goServerIp, ns3ClientPort)) {
            if (nrmClient->SendJson(jsonData)) {
                std::cout << "已成功将 NrmInputData JSON 发送到 NRM 服务器。" << std::endl;
            } else {
                std::cout << "向 NRM 服务器发送 JSON 数据失败。" << std::endl;
            }

            Simulator::Schedule(Seconds(3.0), [nrmClient]() {
                std::cout << "正在关闭与 NRM 服务器的客户端连接。" << std::endl;
                nrmClient->Close();
            });
        } else {
            std::cout << "无法连接到 NRM 服务器。" << std::endl;
        }
    });

}
inline void receivefromnrm(uint16_t ns3ServerPort = 9091, double startTime = 0.0, double stopTime = 10.0)
{
    // 创建 TCP Server 节点与应用
    Ptr<Node> serverNode = CreateObject<Node>();
    InternetStackHelper internet;
    internet.Install(serverNode);

    Ptr<NrmTcpServer> nrmServer = CreateObject<NrmTcpServer>();
    nrmServer->SetPort(ns3ServerPort);
    nrmServer->SetDataReceivedCallback(MakeCallback(&HandleReceivedBusinesses));
    serverNode->AddApplication(nrmServer);
    nrmServer->SetStartTime(Seconds(startTime));
    nrmServer->SetStopTime(Seconds(stopTime));

}

} // namespace ns3 

#endif /* ALGORITHM_INTERFACE_H */