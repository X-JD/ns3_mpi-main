#ifndef NRM_TCP_CLIENT_H
#define NRM_TCP_CLIENT_H

#include <cstdint>
#include <string>

namespace ns3
{

/**
 * @brief A simple TCP client to send NRM data to an external server.
 *
 * This class handles connecting to a TCP server and sending data,
 * specifically designed to send the serialized NRM input JSON data.
 */
class NrmTcpClient
{
  public:
    NrmTcpClient();
    ~NrmTcpClient();

    /**
     * @brief Connects to the specified TCP server.
     *
     * @param serverIp The IP address of the NRM server.
     * @param serverPort The port number of the NRM server.
     * @return true if connection is successful, false otherwise.
     */
    bool Connect(const std::string& serverIp, uint16_t serverPort);

    /**
     * @brief Sends the JSON data string over the established connection.
     *
     * Prepends the data with a 4-byte length header (network byte order).
     *
     * @param jsonData The JSON string to send.
     * @return true if sending is successful, false otherwise.
     */
    bool SendJson(const std::string& jsonData);

    /**
     * @brief Closes the connection.
     */
    void Close();

  private:
    int m_sockFd;     // Socket file descriptor
    bool m_connected; // Connection status
};

} // namespace ns3

#endif // NRM_TCP_CLIENT_H