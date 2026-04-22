// nrm-tcp-server.cc
#include "nrm-tcp-server.h"
#include "ns3/nrm-data-structs.h"
#include "ns3/log.h"
#include <arpa/inet.h>
#include <cstring>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <nlohmann/json.hpp>
#include <fcntl.h>
#include <chrono>
#include <thread>

namespace ns3 {

NS_LOG_COMPONENT_DEFINE("NrmTcpServer");

TypeId NrmTcpServer::GetTypeId() {
    static TypeId tid = TypeId("ns3::NrmTcpServer")
                            .SetParent<Application>()
                            .SetGroupName("Nrm")
                            .AddConstructor<NrmTcpServer>();
    return tid;
}

NrmTcpServer::NrmTcpServer() : m_port(9091), m_running(false) {}
NrmTcpServer::~NrmTcpServer() { StopApplication(); }

void NrmTcpServer::SetPort(uint16_t port) {
    m_port = port;
}

void NrmTcpServer::SetDataReceivedCallback(Callback<void, AcceptedBusinessesData*> callback) {
    m_dataReceivedCallback = callback;
}

void NrmTcpServer::StartApplication() {
    NS_LOG_INFO("Starting system-level TCP server on port " << m_port);
    m_running = true;
    m_thread = std::thread(&NrmTcpServer::ServerThread, this);
}

void NrmTcpServer::StopApplication() {
    NS_LOG_INFO("Stopping TCP server...");
    m_running = false;
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

void NrmTcpServer::ServerThread() {
    int serverFd = socket(AF_INET, SOCK_STREAM, 0);
    if (serverFd < 0) {
        NS_LOG_ERROR("Socket creation failed: " << strerror(errno));
        return;
    }

    int opt = 1;
    setsockopt(serverFd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    // 设置socket为非阻塞模式，以便能够及时退出
    int flags = fcntl(serverFd, F_GETFL, 0);
    fcntl(serverFd, F_SETFL, flags | O_NONBLOCK);

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(m_port);

    if (bind(serverFd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        NS_LOG_ERROR("Bind failed: " << strerror(errno));
        close(serverFd);
        return;
    }

    if (listen(serverFd, 5) < 0) {
        NS_LOG_ERROR("Listen failed: " << strerror(errno));
        close(serverFd);
        return;
    }

    NS_LOG_INFO("Listening for connections on 0.0.0.0:" << m_port);

    while (m_running) {
        struct sockaddr_in clientAddr;
        socklen_t clientLen = sizeof(clientAddr);
        int clientFd = accept(serverFd, (struct sockaddr*)&clientAddr, &clientLen);
        if (clientFd < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                // 非阻塞模式下没有连接，短暂休眠后继续
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                continue;
            }
            if (m_running)
                NS_LOG_WARN("Accept failed: " << strerror(errno));
            continue;
        }

        NS_LOG_INFO("Accepted connection from " << inet_ntoa(clientAddr.sin_addr));
        HandleClient(clientFd);
        close(clientFd);
    }

    close(serverFd);
}

std::unordered_map<int, std::vector<int>> NrmTcpServer::ParseReceivedData(const std::string& jsonData) {
    std::unordered_map<int, std::vector<int>> acceptedBusinesses;
    try {
        auto parsedJson = nlohmann::json::parse(jsonData);
        if (parsedJson.contains("allocationResult")) {
            for (const auto& allocation : parsedJson["allocationResult"]) {
                int businessId = allocation["businessId"];
                std::vector<int> path = allocation["path"].get<std::vector<int>>();
                acceptedBusinesses[businessId] = path;
            }
        } else {
            NS_LOG_WARN("JSON data does not contain 'allocationResult'");
        }
    } catch (const std::exception& e) {
        NS_LOG_ERROR("Failed to parse JSON data: " << e.what());
    }
    return acceptedBusinesses;
}

void NrmTcpServer::HandleClient(int clientFd) {
    uint32_t netLength = 0;
    ssize_t received = recv(clientFd, &netLength, sizeof(netLength), 0);
    if (received != sizeof(netLength)) {
        NS_LOG_WARN("Failed to receive length header");
        return;
    }

    uint32_t dataLen = ntohl(netLength);
    NS_LOG_INFO("Receiving " << dataLen << " bytes of JSON data");

    std::string jsonData;
    jsonData.resize(dataLen);
    size_t total = 0;
    while (total < dataLen) {
        ssize_t n = recv(clientFd, &jsonData[total], dataLen - total, 0);
        if (n <= 0) {
            NS_LOG_WARN("Connection closed or error during JSON receive");
            return;
        }
        total += n;
    }

    NS_LOG_INFO("Received JSON data: " << jsonData);
    auto acceptedBusinesses = ParseReceivedData(jsonData);

    if (!m_dataReceivedCallback.IsNull()) {
        AcceptedBusinessesData data;
        data.businesses = std::move(acceptedBusinesses);
        m_dataReceivedCallback(&data);
    }
}

} // namespace ns3
