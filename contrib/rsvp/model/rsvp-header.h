/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
#ifndef RSVP_HEADER_H
#define RSVP_HEADER_H

#include "ns3/header.h"
#include "ns3/ipv4-address.h"

#include <cstdint>
#include <vector>

namespace ns3
{

/**
 * \ingroup applications
 * \brief RSVP 控制消息头（RFC2205-like 最小编码）。
 *
 * 当前实现采用 RFC 2205 Section 3.1 风格的编码框架：
 * - 8 字节 Common Header（Version/Flags/MsgType/Checksum/SendTTL/Reserved/Length）；
 * - object TLV（Length/Class-Num/C-Type + body）。
 *
 * 已支持最小对象集合：SESSION、RSVP_HOP、ERROR_SPEC、TIME_VALUES、STYLE、
 * FLOWSPEC、FILTER_SPEC、SENDER_TEMPLATE、SENDER_TSPEC。
 *
 * \note FLOWSPEC/SENDER_TSPEC 的 body 仍为模块简化编码（4 字节带宽值），
 * 并非完整 RFC2210 IntServ object。
 * \note 当前仅支持 simplified FF-style 单 flow descriptor 语义。
 *
 * SESSION object 采用 RFC2205 IPv4/UDP 语义（DestAddress/ProtocolId/DstPort）。
 * 模块内部 32-bit sessionId 与 RFC SESSION.DstPort 分离，不再把 sessionId
 * 隐式映射到 DstPort。
 *
 * 已支持 RFC2205-style IPv4 ERROR_SPEC（Class=6, C-Type=1）对象，
 * 并用于 ResvErr/PathErr。当前 RsvpApp 在 malformed Path/Resv parse-error
 * 场景下提供 simplified PathErr/ResvErr 反馈。
 * 默认启用 ns-3 私有扩展 object（Class=193, C-Type=1, 4-byte body）携带
 * internal sessionId；可通过 strict RFC-like mode 关闭该私有对象发送。
 * 该私有对象仅用于 ns-3 RSVP 模块兼容，不是 RFC2205 标准对象。
 * 兼容旧报文时可启用 deprecated fallback：若缺少 private sessionId object，
 * 则从 SESSION.DstPort 恢复 sessionId；strict RFC-like mode 可关闭该 fallback。
 *
 * \warning 该实现不是完整 RFC2205 协议栈；未实现/未完整实现 INTEGRITY、
 * POLICY_DATA、ADSPEC、SCOPE、RESV_CONFIRM、blockade state、
 * PathErr/ResvErr 完整 multicast 传播与 blockade 处理等。
 *
 * unknown object 处理（RFC2205 Section 3.10 最小实现）：
 * - unknown class 高两位 00：拒绝报文（errorCode=13, errorValue=(class<<8)|ctype）；
 * - unknown class 高两位 10：忽略并丢弃该 object，报文其余部分继续处理；
 * - unknown class 高两位 11：忽略但保留原始 object，后续序列化时原样写回；
 * - known class 但 unknown C-Type：拒绝报文（errorCode=14, errorValue=(class<<8)|ctype）。
 */
class RsvpHeader : public Header
{
  public:
    enum ParseError
    {
        PARSE_OK = 0,
        PARSE_COMMON_HEADER_ERROR,
        PARSE_OBJECT_FORMAT_ERROR,
        PARSE_UNKNOWN_CLASS_REJECTED,
        PARSE_UNKNOWN_CTYPE_REJECTED,
        PARSE_MISSING_REQUIRED_OBJECTS,
        PARSE_UNSUPPORTED_STYLE
    };

    /**
     * \brief 控制消息类型（RFC2205 编码）。
     */
    enum MessageType
    {
        PATH = 1,
        RESV = 2,
        PATH_ERR = 3,
        RESV_ERR = 4,
        PATH_TEAR = 5,
        RESV_TEAR = 6,
        RESV_CONF = 7
    };

    /**
     * \brief ERROR_SPEC Error Code（RFC2205 Appendix A.3/A.5 常用值）。
     */
    enum ErrorCode
    {
        NO_ERROR = 0,
        CONFIRMATION = 0,
        ADMISSION_REJECTED = 1,
        ADMISSION_CONTROL_FAILURE = 1,
        POLICY_CONTROL_FAILURE = 2,
        NO_PATH_INFORMATION = 3,
        NO_SENDER_INFORMATION = 4,
        CONFLICTING_RESERVATION_STYLE = 5,
        UNKNOWN_RESERVATION_STYLE = 6,
        CONFLICTING_DEST_PORTS = 7,
        CONFLICTING_SENDER_PORTS = 8,
        SERVICE_PREEMPTED = 12,
        UNKNOWN_OBJECT_CLASS = 13,
        UNKNOWN_OBJECT_CTYPE = 14,
        TRAFFIC_CONTROL_ERROR = 21,
        TRAFFIC_CONTROL_SYSTEM_ERROR = 22,
        RSVP_SYSTEM_ERROR = 23
    };

    RsvpHeader();
    ~RsvpHeader() override;

    static TypeId GetTypeId();
    TypeId GetInstanceTypeId() const override;

    static constexpr uint8_t RSVP_VERSION = 1;
    static constexpr uint8_t RSVP_FLAGS = 0;
    static constexpr uint8_t RSVP_RESERVED = 0;
    static constexpr uint16_t COMMON_HEADER_SIZE = 8;
    static constexpr uint16_t ERROR_VALUE_REQUESTED_BANDWIDTH_UNAVAILABLE = 2;
    static constexpr uint8_t MR_MODE_DUPLICATE = 1;

    void SetMessageType(uint8_t messageType);
    uint8_t GetMessageType() const;

    void SetSessionId(uint32_t sessionId);
    uint32_t GetSessionId() const;
    void SetUseNs3SessionIdObject(bool enabled);
    bool GetUseNs3SessionIdObject() const;
    void SetUseLegacyDstPortSessionIdFallback(bool enabled);
    bool GetUseLegacyDstPortSessionIdFallback() const;
    void SetDestinationPort(uint16_t destinationPort);
    uint16_t GetDestinationPort() const;
    void SetProtocolId(uint8_t protocolId);
    uint8_t GetProtocolId() const;

    void SetSender(Ipv4Address sender);
    Ipv4Address GetSender() const;

    void SetReceiver(Ipv4Address receiver);
    Ipv4Address GetReceiver() const;

    void SetRequestedBandwidth(uint32_t requestedBandwidth);
    uint32_t GetRequestedBandwidth() const;

    void SetErrorCode(uint8_t errorCode);
    uint8_t GetErrorCode() const;
    void SetErrorValue(uint16_t errorValue);
    uint16_t GetErrorValue() const;
    void SetErrorFlags(uint8_t errorFlags);
    uint8_t GetErrorFlags() const;
    void SetErrorNodeAddress(Ipv4Address errorNodeAddress);
    Ipv4Address GetErrorNodeAddress() const;

    void SetSendTtl(uint8_t sendTtl);
    uint8_t GetSendTtl() const;
    void SetMrEnabled(bool enabled);
    bool GetMrEnabled() const;
    void SetMrGroupId(uint32_t groupId);
    uint32_t GetMrGroupId() const;
    void SetMrPathCount(uint32_t pathCount);
    uint32_t GetMrPathCount() const;
    void SetMrPathId(uint32_t pathId);
    uint32_t GetMrPathId() const;
    void SetMrMode(uint8_t mode);
    uint8_t GetMrMode() const;

    bool IsValid() const;
    ParseError GetParseError() const;
    uint8_t GetParseErrorCode() const;
    uint16_t GetParseErrorValue() const;
    uint32_t GetUnknownForwardableObjectCount() const;

    void Serialize(Buffer::Iterator start) const override;
    uint32_t Deserialize(Buffer::Iterator start) override;
    uint32_t GetSerializedSize() const override;
    void Print(std::ostream& os) const override;

  private:
    struct PreservedUnknownObject
    {
        uint32_t objectIndex = 0;
        std::vector<uint8_t> bytes;
    };

    enum ObjectClass : uint8_t
    {
        OBJ_SESSION = 1,
        OBJ_RSVP_HOP = 3,
        OBJ_ERROR_SPEC = 6,
        OBJ_TIME_VALUES = 5,
        OBJ_STYLE = 8,
        OBJ_FLOWSPEC = 9,
        OBJ_FILTER_SPEC = 10,
        OBJ_SENDER_TEMPLATE = 11,
        OBJ_SENDER_TSPEC = 12,
        OBJ_PRIVATE_SESSION_ID = 193,
        OBJ_PRIVATE_MR_EXTENSION = 194,
        // Deprecated compatibility fallback for old custom wire format.
        OBJ_PRIVATE_ERROR_CODE = 192
    };

    static constexpr uint8_t CTYPE_SESSION_IPV4_UDP = 1;
    static constexpr uint8_t CTYPE_RSVP_HOP_IPV4 = 1;
    static constexpr uint8_t CTYPE_ERROR_SPEC_IPV4 = 1;
    static constexpr uint8_t CTYPE_TIME_VALUES = 1;
    static constexpr uint8_t CTYPE_STYLE = 1;
    static constexpr uint8_t CTYPE_FLOWSPEC_INTSERV = 2;
    static constexpr uint8_t CTYPE_FILTER_SPEC_IPV4 = 1;
    static constexpr uint8_t CTYPE_SENDER_TEMPLATE_IPV4 = 1;
    static constexpr uint8_t CTYPE_SENDER_TSPEC_INTSERV = 2;
    static constexpr uint8_t CTYPE_PRIVATE_SESSION_ID = 1;
    static constexpr uint8_t CTYPE_PRIVATE_MR_EXTENSION = 1;

    static constexpr uint16_t OBJ_LEN_SESSION = 12;
    static constexpr uint16_t OBJ_LEN_RSVP_HOP = 12;
    static constexpr uint16_t OBJ_LEN_ERROR_SPEC = 12;
    static constexpr uint16_t OBJ_LEN_TIME_VALUES = 8;
    static constexpr uint16_t OBJ_LEN_STYLE = 8;
    static constexpr uint16_t OBJ_LEN_FLOWSPEC_SIMPLIFIED = 8;
    static constexpr uint16_t OBJ_LEN_FILTER_SPEC = 12;
    static constexpr uint16_t OBJ_LEN_SENDER_TEMPLATE = 12;
    static constexpr uint16_t OBJ_LEN_SENDER_TSPEC_SIMPLIFIED = 8;
    static constexpr uint16_t OBJ_LEN_PRIVATE_SESSION_ID = 8;
    static constexpr uint16_t OBJ_LEN_PRIVATE_MR_EXTENSION = 20;
    static constexpr uint16_t OBJ_LEN_PRIVATE_ERROR_CODE = 8;

    static constexpr uint8_t SESSION_PROTOCOL_UDP = 17;
    static constexpr uint8_t STYLE_FLAGS = 0;
    static constexpr uint32_t STYLE_OPTION_VECTOR_FF = 0x00000A; // RFC2205 Appendix A: 01010b

    static bool IsRecognizedMessageType(uint8_t messageType);
    static bool IsKnownClass(uint8_t classNum);
    void SetParseError(ParseError parseError, uint8_t errorCode = NO_ERROR, uint16_t errorValue = 0);
    uint16_t ComputeMessageLength() const;
    uint32_t ComputeUnknownForwardableObjectsLength() const;

    void WriteObjectHeader(Buffer::Iterator& it, uint16_t length, uint8_t classNum, uint8_t cType) const;
    void SerializeSessionObject(Buffer::Iterator& it) const;
    void SerializeRsvpHopObject(Buffer::Iterator& it) const;
    void SerializeErrorSpecObject(Buffer::Iterator& it) const;
    void SerializeTimeValuesObject(Buffer::Iterator& it) const;
    void SerializeStyleObject(Buffer::Iterator& it) const;
    void SerializeFlowspecObject(Buffer::Iterator& it) const;
    void SerializeFilterSpecObject(Buffer::Iterator& it) const;
    void SerializeSenderTemplateObject(Buffer::Iterator& it) const;
    void SerializeSenderTspecObject(Buffer::Iterator& it) const;
    void SerializePrivateSessionIdObject(Buffer::Iterator& it) const;
    void SerializePrivateMrExtensionObject(Buffer::Iterator& it) const;
    void SerializePrivateErrorCodeObject(Buffer::Iterator& it) const;

    struct ParsedObjectPresence
    {
        bool session = false;
        bool rsvpHop = false;
        bool errorSpec = false;
        bool timeValues = false;
        bool style = false;
        bool flowspec = false;
        bool filterSpec = false;
        bool senderTemplate = false;
        bool senderTspec = false;
        bool privateSessionId = false;
        bool privateMrExtension = false;
        bool privateErrorCodeFallback = false;
    };

    bool ValidateRequiredObjects(const ParsedObjectPresence& presence) const;

    uint8_t m_messageType;
    uint32_t m_sessionId;
    Ipv4Address m_sender;
    Ipv4Address m_receiver;
    uint32_t m_requestedBandwidth;
    uint8_t m_errorCode;
    uint16_t m_errorValue;
    uint8_t m_errorFlags;
    Ipv4Address m_errorNodeAddress;

    uint8_t m_sendTtl;
    uint8_t m_flags;
    uint16_t m_checksum;
    uint8_t m_reserved;

    uint8_t m_sessionProtocolId;
    uint8_t m_sessionFlags;
    uint16_t m_sessionDestinationPort;
    uint32_t m_timeValuesRefreshPeriodMs;
    uint32_t m_styleOptionVector;
    Ipv4Address m_rsvpHopAddress;
    uint32_t m_rsvpHopLih;
    std::vector<PreservedUnknownObject> m_unknownForwardableObjects;
    ParseError m_parseError;
    uint8_t m_parseErrorCode;
    uint16_t m_parseErrorValue;
    bool m_useNs3SessionIdObject;
    bool m_useLegacyDstPortSessionIdFallback;
    bool m_mrEnabled;
    uint32_t m_mrGroupId;
    uint32_t m_mrPathCount;
    uint32_t m_mrPathId;
    uint8_t m_mrMode;

    bool m_valid;
};

} // namespace ns3

#endif /* RSVP_HEADER_H */
