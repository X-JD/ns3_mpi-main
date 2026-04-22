#ifndef NRM_TCP_SERVER_H
#define NRM_TCP_SERVER_H

#include "ns3/application.h"
#include "ns3/socket.h"
#include "ns3/event-id.h"
#include "ns3/callback.h"
#include "ns3/nrm-data-structs.h" // 引入 AcceptedBusinessesData
#include <thread>
#include <atomic>
#include <unordered_map>
#include <vector>
#include <string>


namespace ns3 {

class NrmTcpServer : public Application
{
public:
    static TypeId GetTypeId();

    NrmTcpServer();
    virtual ~NrmTcpServer();

    void SetPort(uint16_t port);
    std::unordered_map<int, std::vector<int>> ParseReceivedData(const std::string& jsonData);
    // 设置回调函数，用于处理接收到的数据
    void SetDataReceivedCallback(Callback<void, AcceptedBusinessesData*> callback);


protected:
    virtual void StartApplication() override;
    virtual void StopApplication() override;

private: 
    void ServerThread(); // 运行 socket 服务端的主循环
    void HandleClient(int clientFd);

    // 回调函数，用于通知接收到的数据
    Callback<void, AcceptedBusinessesData*> m_dataReceivedCallback;

    uint16_t m_port;
    std::thread m_thread;
    std::atomic<bool> m_running;
};

} // namespace ns3

#endif // NRM_TCP_SERVER_H
