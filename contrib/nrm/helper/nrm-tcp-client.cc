#include "nrm-tcp-client.h"

#include "ns3/fatal-error.h"
#include "ns3/log.h"

// Standard C/C++ headers for socket programming
#include <arpa/inet.h>
#include <cerrno>  // For errno
#include <cstring> // For memset, strerror (might still need string.h)
#include <netinet/in.h>
#include <string.h> // Explicitly include string.h for memset/strerror
#include <sys/socket.h>
#include <unistd.h> // For close()

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("NrmTcpClient");

NrmTcpClient::NrmTcpClient()
    : m_sockFd(-1),
      m_connected(false)
{
    // Initialize socket resources if needed, but typically done in Connect
}

NrmTcpClient::~NrmTcpClient()
{
    Close();
}

bool
NrmTcpClient::Connect(const std::string& serverIp, uint16_t serverPort)
{
    if (m_connected)
    {
        NS_LOG_WARN("Already connected.");
        return true;
    }

    // 1. Create socket
    m_sockFd = socket(AF_INET, SOCK_STREAM, 0);
    if (m_sockFd < 0)
    {
        NS_LOG_ERROR("Failed to create socket: " << strerror(errno));
        return false;
    }

    // 2. Set up server address structure
    struct sockaddr_in serverAddr;
    memset(&serverAddr, 0, sizeof(serverAddr));
    serverAddr.sin_family = AF_INET;
    serverAddr.sin_port = htons(serverPort); // Convert port to network byte order

    // Convert IP address string to binary form
    if (inet_pton(AF_INET, serverIp.c_str(), &serverAddr.sin_addr) <= 0)
    {
        NS_LOG_ERROR("Invalid server IP address format: " << serverIp
                                                          << ", Error: " << strerror(errno));
        close(m_sockFd);
        m_sockFd = -1;
        return false;
    }

    // 3. Connect to server
    NS_LOG_INFO("Connecting to NRM server at " << serverIp << ":" << serverPort << "...");
    if (connect(m_sockFd, (struct sockaddr*)&serverAddr, sizeof(serverAddr)) < 0)
    {
        NS_LOG_ERROR("Failed to connect to server: " << strerror(errno));
        close(m_sockFd);
        m_sockFd = -1;
        return false;
    }

    NS_LOG_INFO("Successfully connected to NRM server.");
    m_connected = true;
    return true;
}

bool
NrmTcpClient::SendJson(const std::string& jsonData)
{
    if (!m_connected || m_sockFd < 0)
    {
        NS_LOG_ERROR("Not connected to server.");
        return false;
    }

    // 1. Prepare the length header (4 bytes, network byte order)
    uint32_t dataLen = jsonData.length();
    uint32_t netDataLen = htonl(dataLen); // Convert length to network byte order

    // 2. Send the length header
    ssize_t bytesSent = send(m_sockFd, &netDataLen, sizeof(netDataLen), 0);
    if (bytesSent < 0)
    {
        NS_LOG_ERROR("Failed to send length header: " << strerror(errno));
        // Consider closing the connection on error
        // Close();
        return false;
    }
    if (bytesSent != sizeof(netDataLen))
    {
        NS_LOG_ERROR("Failed to send complete length header (sent " << bytesSent << " bytes).");
        return false;
    }

    // 3. Send the JSON data itself
    ssize_t totalJsonSent = 0;
    while (totalJsonSent < dataLen)
    {
        bytesSent = send(m_sockFd, jsonData.c_str() + totalJsonSent, dataLen - totalJsonSent, 0);
        if (bytesSent < 0)
        {
            NS_LOG_ERROR("Failed to send JSON data: " << strerror(errno));
            // Consider closing the connection on error
            // Close();
            return false;
        }
        totalJsonSent += bytesSent;
    }

    NS_LOG_INFO("Successfully sent " << sizeof(netDataLen) << " bytes (length) + " << totalJsonSent
                                     << " bytes (JSON data).");
    return true;
}

void
NrmTcpClient::Close()
{
    if (m_connected && m_sockFd >= 0)
    {
        NS_LOG_INFO("Closing connection to NRM server.");
        close(m_sockFd);
        m_sockFd = -1;
        m_connected = false;
    }
    else if (m_sockFd >= 0)
    {
        // Socket was created but maybe never connected, still need to close
        close(m_sockFd);
        m_sockFd = -1;
    }
    m_connected = false; // Ensure state is false
}

} // namespace ns3