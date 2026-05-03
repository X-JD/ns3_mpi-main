/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
#include "rsvp-header.h"

#include "ns3/log.h"

#include <algorithm>
#include <utility>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("RsvpHeader");

NS_OBJECT_ENSURE_REGISTERED(RsvpHeader);

namespace
{

const char*
GetMessageTypeName(uint8_t messageType)
{
    switch (messageType)
    {
    case RsvpHeader::PATH:
        return "Path";
    case RsvpHeader::RESV:
        return "Resv";
    case RsvpHeader::PATH_ERR:
        return "PathErr";
    case RsvpHeader::RESV_ERR:
        return "ResvErr";
    case RsvpHeader::PATH_TEAR:
        return "PathTear";
    case RsvpHeader::RESV_TEAR:
        return "ResvTear";
    case RsvpHeader::RESV_CONF:
        return "ResvConf";
    default:
        return "Unknown";
    }
}

} // namespace

RsvpHeader::RsvpHeader()
    : m_messageType(PATH),
      m_sessionId(0),
      m_sender(Ipv4Address::GetAny()),
      m_receiver(Ipv4Address::GetAny()),
      m_requestedBandwidth(0),
      m_errorCode(NO_ERROR),
      m_errorValue(0),
      m_errorFlags(0),
      m_errorNodeAddress(Ipv4Address::GetAny()),
      m_sendTtl(255),
      m_flags(RSVP_FLAGS),
      m_checksum(0),
      m_reserved(RSVP_RESERVED),
      m_sessionProtocolId(SESSION_PROTOCOL_UDP),
      m_sessionFlags(0),
      m_sessionDestinationPort(0),
      m_timeValuesRefreshPeriodMs(1000),
      m_styleOptionVector(STYLE_OPTION_VECTOR_FF),
      m_rsvpHopAddress(Ipv4Address::GetAny()),
      m_rsvpHopLih(0),
      m_parseError(PARSE_OK),
      m_parseErrorCode(NO_ERROR),
      m_parseErrorValue(0),
      m_useNs3SessionIdObject(true),
      m_useLegacyDstPortSessionIdFallback(true),
      m_mrEnabled(false),
      m_mrGroupId(0),
      m_mrPathCount(0),
      m_mrPathId(0),
      m_mrMode(MR_MODE_DUPLICATE),
      m_valid(true)
{
}

RsvpHeader::~RsvpHeader() = default;

TypeId
RsvpHeader::GetTypeId()
{
    static TypeId tid = TypeId("ns3::RsvpHeader")
                            .SetParent<Header>()
                            .SetGroupName("Applications")
                            .AddConstructor<RsvpHeader>();
    return tid;
}

TypeId
RsvpHeader::GetInstanceTypeId() const
{
    return GetTypeId();
}

bool
RsvpHeader::IsRecognizedMessageType(uint8_t messageType)
{
    return messageType >= PATH && messageType <= RESV_CONF;
}

bool
RsvpHeader::IsKnownClass(uint8_t classNum)
{
    switch (classNum)
    {
    case OBJ_SESSION:
    case OBJ_RSVP_HOP:
    case OBJ_ERROR_SPEC:
    case OBJ_TIME_VALUES:
    case OBJ_STYLE:
    case OBJ_FLOWSPEC:
    case OBJ_FILTER_SPEC:
    case OBJ_SENDER_TEMPLATE:
    case OBJ_SENDER_TSPEC:
    case OBJ_PRIVATE_SESSION_ID:
    case OBJ_PRIVATE_MR_EXTENSION:
    case OBJ_PRIVATE_ERROR_CODE:
        return true;
    default:
        return false;
    }
}

void
RsvpHeader::SetParseError(ParseError parseError, uint8_t errorCode, uint16_t errorValue)
{
    m_parseError = parseError;
    m_parseErrorCode = errorCode;
    m_parseErrorValue = errorValue;
}

void
RsvpHeader::SetMessageType(uint8_t messageType)
{
    m_messageType = messageType;
}

uint8_t
RsvpHeader::GetMessageType() const
{
    return m_messageType;
}

void
RsvpHeader::SetSessionId(uint32_t sessionId)
{
    m_sessionId = sessionId;
}

uint32_t
RsvpHeader::GetSessionId() const
{
    return m_sessionId;
}

void
RsvpHeader::SetUseNs3SessionIdObject(bool enabled)
{
    m_useNs3SessionIdObject = enabled;
}

bool
RsvpHeader::GetUseNs3SessionIdObject() const
{
    return m_useNs3SessionIdObject;
}

void
RsvpHeader::SetUseLegacyDstPortSessionIdFallback(bool enabled)
{
    m_useLegacyDstPortSessionIdFallback = enabled;
}

bool
RsvpHeader::GetUseLegacyDstPortSessionIdFallback() const
{
    return m_useLegacyDstPortSessionIdFallback;
}

void
RsvpHeader::SetDestinationPort(uint16_t destinationPort)
{
    m_sessionDestinationPort = destinationPort;
}

uint16_t
RsvpHeader::GetDestinationPort() const
{
    return m_sessionDestinationPort;
}

void
RsvpHeader::SetProtocolId(uint8_t protocolId)
{
    m_sessionProtocolId = protocolId;
}

uint8_t
RsvpHeader::GetProtocolId() const
{
    return m_sessionProtocolId;
}

void
RsvpHeader::SetSender(Ipv4Address sender)
{
    m_sender = sender;
}

Ipv4Address
RsvpHeader::GetSender() const
{
    return m_sender;
}

void
RsvpHeader::SetReceiver(Ipv4Address receiver)
{
    m_receiver = receiver;
}

Ipv4Address
RsvpHeader::GetReceiver() const
{
    return m_receiver;
}

void
RsvpHeader::SetRequestedBandwidth(uint32_t requestedBandwidth)
{
    m_requestedBandwidth = requestedBandwidth;
}

uint32_t
RsvpHeader::GetRequestedBandwidth() const
{
    return m_requestedBandwidth;
}

void
RsvpHeader::SetErrorCode(uint8_t errorCode)
{
    m_errorCode = errorCode;
    if (m_errorCode == ADMISSION_CONTROL_FAILURE && m_errorValue == 0)
    {
        // 兼容旧 SetErrorCode 调用：默认映射为 Requested bandwidth unavailable。
        m_errorValue = ERROR_VALUE_REQUESTED_BANDWIDTH_UNAVAILABLE;
    }
}

uint8_t
RsvpHeader::GetErrorCode() const
{
    return m_errorCode;
}

void
RsvpHeader::SetErrorValue(uint16_t errorValue)
{
    m_errorValue = errorValue;
}

uint16_t
RsvpHeader::GetErrorValue() const
{
    return m_errorValue;
}

void
RsvpHeader::SetErrorFlags(uint8_t errorFlags)
{
    m_errorFlags = errorFlags;
}

uint8_t
RsvpHeader::GetErrorFlags() const
{
    return m_errorFlags;
}

void
RsvpHeader::SetErrorNodeAddress(Ipv4Address errorNodeAddress)
{
    m_errorNodeAddress = errorNodeAddress;
}

Ipv4Address
RsvpHeader::GetErrorNodeAddress() const
{
    return m_errorNodeAddress;
}

void
RsvpHeader::SetSendTtl(uint8_t sendTtl)
{
    m_sendTtl = sendTtl;
}

uint8_t
RsvpHeader::GetSendTtl() const
{
    return m_sendTtl;
}

void
RsvpHeader::SetMrEnabled(bool enabled)
{
    m_mrEnabled = enabled;
}

bool
RsvpHeader::GetMrEnabled() const
{
    return m_mrEnabled;
}

void
RsvpHeader::SetMrGroupId(uint32_t groupId)
{
    m_mrGroupId = groupId;
}

uint32_t
RsvpHeader::GetMrGroupId() const
{
    return m_mrGroupId;
}

void
RsvpHeader::SetMrPathCount(uint32_t pathCount)
{
    m_mrPathCount = pathCount;
}

uint32_t
RsvpHeader::GetMrPathCount() const
{
    return m_mrPathCount;
}

void
RsvpHeader::SetMrPathId(uint32_t pathId)
{
    m_mrPathId = pathId;
}

uint32_t
RsvpHeader::GetMrPathId() const
{
    return m_mrPathId;
}

void
RsvpHeader::SetMrMode(uint8_t mode)
{
    m_mrMode = (mode == MR_MODE_DUPLICATE) ? mode : MR_MODE_DUPLICATE;
}

uint8_t
RsvpHeader::GetMrMode() const
{
    return m_mrMode;
}

bool
RsvpHeader::IsValid() const
{
    return m_valid;
}

RsvpHeader::ParseError
RsvpHeader::GetParseError() const
{
    return m_parseError;
}

uint8_t
RsvpHeader::GetParseErrorCode() const
{
    return m_parseErrorCode;
}

uint16_t
RsvpHeader::GetParseErrorValue() const
{
    return m_parseErrorValue;
}

uint32_t
RsvpHeader::GetUnknownForwardableObjectCount() const
{
    return static_cast<uint32_t>(m_unknownForwardableObjects.size());
}

void
RsvpHeader::WriteObjectHeader(Buffer::Iterator& it,
                              uint16_t length,
                              uint8_t classNum,
                              uint8_t cType) const
{
    it.WriteHtonU16(length);
    it.WriteU8(classNum);
    it.WriteU8(cType);
}

void
RsvpHeader::SerializeSessionObject(Buffer::Iterator& it) const
{
    WriteObjectHeader(it, OBJ_LEN_SESSION, OBJ_SESSION, CTYPE_SESSION_IPV4_UDP);
    it.WriteHtonU32(m_receiver.Get());
    it.WriteU8(m_sessionProtocolId);
    it.WriteU8(m_sessionFlags);
    it.WriteHtonU16(m_sessionDestinationPort);
}

void
RsvpHeader::SerializeRsvpHopObject(Buffer::Iterator& it) const
{
    WriteObjectHeader(it, OBJ_LEN_RSVP_HOP, OBJ_RSVP_HOP, CTYPE_RSVP_HOP_IPV4);
    it.WriteHtonU32(m_rsvpHopAddress.Get());
    it.WriteHtonU32(m_rsvpHopLih);
}

void
RsvpHeader::SerializeTimeValuesObject(Buffer::Iterator& it) const
{
    WriteObjectHeader(it, OBJ_LEN_TIME_VALUES, OBJ_TIME_VALUES, CTYPE_TIME_VALUES);
    it.WriteHtonU32(m_timeValuesRefreshPeriodMs);
}

void
RsvpHeader::SerializeErrorSpecObject(Buffer::Iterator& it) const
{
    WriteObjectHeader(it, OBJ_LEN_ERROR_SPEC, OBJ_ERROR_SPEC, CTYPE_ERROR_SPEC_IPV4);
    // 若上层未显式设置错误节点地址，维持 0.0.0.0 作为简化占位值。
    it.WriteHtonU32(m_errorNodeAddress.Get());
    it.WriteU8(m_errorFlags);
    it.WriteU8(m_errorCode);
    it.WriteHtonU16(m_errorValue);
}

void
RsvpHeader::SerializeStyleObject(Buffer::Iterator& it) const
{
    WriteObjectHeader(it, OBJ_LEN_STYLE, OBJ_STYLE, CTYPE_STYLE);
    it.WriteU8(STYLE_FLAGS);
    it.WriteU8(static_cast<uint8_t>((m_styleOptionVector >> 16) & 0xFF));
    it.WriteU8(static_cast<uint8_t>((m_styleOptionVector >> 8) & 0xFF));
    it.WriteU8(static_cast<uint8_t>(m_styleOptionVector & 0xFF));
}

void
RsvpHeader::SerializeFlowspecObject(Buffer::Iterator& it) const
{
    // RFC 编号对齐：Class=9, C-Type=2（IntServ FLOWSPEC）。
    // 但 body 仅保留简化 4 字节带宽值，不是完整 RFC2210 FLOWSPEC。
    WriteObjectHeader(it, OBJ_LEN_FLOWSPEC_SIMPLIFIED, OBJ_FLOWSPEC, CTYPE_FLOWSPEC_INTSERV);
    it.WriteHtonU32(m_requestedBandwidth);
}

void
RsvpHeader::SerializeFilterSpecObject(Buffer::Iterator& it) const
{
    WriteObjectHeader(it, OBJ_LEN_FILTER_SPEC, OBJ_FILTER_SPEC, CTYPE_FILTER_SPEC_IPV4);
    it.WriteHtonU32(m_sender.Get());
    it.WriteHtonU16(0); // reserved
    it.WriteHtonU16(0); // SrcPort (simplified)
}

void
RsvpHeader::SerializeSenderTemplateObject(Buffer::Iterator& it) const
{
    WriteObjectHeader(it,
                      OBJ_LEN_SENDER_TEMPLATE,
                      OBJ_SENDER_TEMPLATE,
                      CTYPE_SENDER_TEMPLATE_IPV4);
    it.WriteHtonU32(m_sender.Get());
    it.WriteHtonU16(0); // reserved
    it.WriteHtonU16(0); // SrcPort (simplified)
}

void
RsvpHeader::SerializeSenderTspecObject(Buffer::Iterator& it) const
{
    // RFC 编号对齐：Class=12, C-Type=2（IntServ SENDER_TSPEC）。
    // 但 body 仅保留简化 4 字节带宽值，不是完整 RFC2210 TSpec。
    WriteObjectHeader(it,
                      OBJ_LEN_SENDER_TSPEC_SIMPLIFIED,
                      OBJ_SENDER_TSPEC,
                      CTYPE_SENDER_TSPEC_INTSERV);
    it.WriteHtonU32(m_requestedBandwidth);
}

void
RsvpHeader::SerializePrivateSessionIdObject(Buffer::Iterator& it) const
{
    // ns-3 RSVP 模块私有扩展：用于携带内部 32-bit sessionId。
    // 该对象不是 RFC2205 标准对象。
    WriteObjectHeader(it,
                      OBJ_LEN_PRIVATE_SESSION_ID,
                      OBJ_PRIVATE_SESSION_ID,
                      CTYPE_PRIVATE_SESSION_ID);
    it.WriteHtonU32(m_sessionId);
}

void
RsvpHeader::SerializePrivateMrExtensionObject(Buffer::Iterator& it) const
{
    WriteObjectHeader(it,
                      OBJ_LEN_PRIVATE_MR_EXTENSION,
                      OBJ_PRIVATE_MR_EXTENSION,
                      CTYPE_PRIVATE_MR_EXTENSION);
    it.WriteU8(m_mrEnabled ? 1 : 0);
    it.WriteU8(m_mrMode);
    it.WriteHtonU16(0); // reserved
    it.WriteHtonU32(m_mrGroupId);
    it.WriteHtonU32(m_mrPathCount);
    it.WriteHtonU32(m_mrPathId);
}

void
RsvpHeader::SerializePrivateErrorCodeObject(Buffer::Iterator& it) const
{
    // Deprecated fallback: 仅用于兼容旧报文解析，不用于新报文发送。
    WriteObjectHeader(it,
                      OBJ_LEN_PRIVATE_ERROR_CODE,
                      OBJ_PRIVATE_ERROR_CODE,
                      1 /* private c-type */);
    it.WriteU8(m_errorCode);
    it.WriteU8(0);
    it.WriteU8(0);
    it.WriteU8(0);
}

uint16_t
RsvpHeader::ComputeMessageLength() const
{
    uint16_t length = COMMON_HEADER_SIZE;
    const uint16_t privateSessionLength = m_useNs3SessionIdObject ? OBJ_LEN_PRIVATE_SESSION_ID : 0;
    const uint16_t privateMrLength = m_mrEnabled ? OBJ_LEN_PRIVATE_MR_EXTENSION : 0;

    switch (m_messageType)
    {
    case PATH:
        length += OBJ_LEN_SESSION + privateSessionLength + OBJ_LEN_RSVP_HOP +
                  OBJ_LEN_TIME_VALUES + OBJ_LEN_SENDER_TEMPLATE + OBJ_LEN_SENDER_TSPEC_SIMPLIFIED +
                  privateMrLength;
        break;
    case RESV:
        length += OBJ_LEN_SESSION + privateSessionLength + OBJ_LEN_RSVP_HOP +
                  OBJ_LEN_TIME_VALUES + OBJ_LEN_STYLE + OBJ_LEN_FLOWSPEC_SIMPLIFIED +
                  OBJ_LEN_FILTER_SPEC + privateMrLength;
        break;
    case PATH_TEAR:
        length += OBJ_LEN_SESSION + privateSessionLength + OBJ_LEN_RSVP_HOP + OBJ_LEN_SENDER_TEMPLATE +
                  privateMrLength;
        break;
    case RESV_TEAR:
        length += OBJ_LEN_SESSION + privateSessionLength + OBJ_LEN_RSVP_HOP + OBJ_LEN_STYLE +
                  OBJ_LEN_FILTER_SPEC + privateMrLength;
        break;
    case RESV_ERR:
        length += OBJ_LEN_SESSION + privateSessionLength + OBJ_LEN_RSVP_HOP +
                  OBJ_LEN_ERROR_SPEC + OBJ_LEN_STYLE + OBJ_LEN_FLOWSPEC_SIMPLIFIED +
                  OBJ_LEN_FILTER_SPEC + privateMrLength;
        break;
    case PATH_ERR:
        length += OBJ_LEN_SESSION + privateSessionLength + OBJ_LEN_ERROR_SPEC +
                  OBJ_LEN_SENDER_TEMPLATE + OBJ_LEN_SENDER_TSPEC_SIMPLIFIED + privateMrLength;
        break;
    case RESV_CONF:
    default:
        break;
    }

    length += static_cast<uint16_t>(ComputeUnknownForwardableObjectsLength());
    return length;
}

uint32_t
RsvpHeader::ComputeUnknownForwardableObjectsLength() const
{
    uint32_t total = 0;
    for (const auto& object : m_unknownForwardableObjects)
    {
        total += static_cast<uint32_t>(object.bytes.size());
    }
    return total;
}

void
RsvpHeader::Serialize(Buffer::Iterator start) const
{
    Buffer::Iterator it = start;

    // RFC2205 允许 checksum 全 0，表示发送端未计算 checksum。
    const uint8_t versionAndFlags = static_cast<uint8_t>((RSVP_VERSION << 4) | (RSVP_FLAGS & 0x0F));
    const uint16_t messageLength = ComputeMessageLength();

    it.WriteU8(versionAndFlags);
    it.WriteU8(m_messageType);
    it.WriteHtonU16(0); // checksum disabled in this simplified implementation
    // Send_TTL 当前为简化字段，不从底层 IP TTL 回填。
    it.WriteU8(m_sendTtl);
    it.WriteU8(RSVP_RESERVED);
    it.WriteHtonU16(messageLength);

    uint32_t emittedObjectIndex = 0;
    std::size_t preservedCursor = 0;
    auto emitPreservedUnknownObjects = [&]() {
        while (preservedCursor < m_unknownForwardableObjects.size() &&
               m_unknownForwardableObjects[preservedCursor].objectIndex == emittedObjectIndex)
        {
            for (const uint8_t byte : m_unknownForwardableObjects[preservedCursor].bytes)
            {
                it.WriteU8(byte);
            }
            ++preservedCursor;
            ++emittedObjectIndex;
        }
    };
    auto emitKnownObject = [&](auto emitFn) {
        emitPreservedUnknownObjects();
        emitFn();
        ++emittedObjectIndex;
    };

    switch (m_messageType)
    {
    case PATH:
        emitKnownObject([&]() { SerializeSessionObject(it); });
        if (m_useNs3SessionIdObject)
        {
            emitKnownObject([&]() { SerializePrivateSessionIdObject(it); });
        }
        if (m_mrEnabled)
        {
            emitKnownObject([&]() { SerializePrivateMrExtensionObject(it); });
        }
        emitKnownObject([&]() { SerializeRsvpHopObject(it); });
        emitKnownObject([&]() { SerializeTimeValuesObject(it); });
        emitKnownObject([&]() { SerializeSenderTemplateObject(it); });
        emitKnownObject([&]() { SerializeSenderTspecObject(it); });
        break;
    case RESV:
        emitKnownObject([&]() { SerializeSessionObject(it); });
        if (m_useNs3SessionIdObject)
        {
            emitKnownObject([&]() { SerializePrivateSessionIdObject(it); });
        }
        if (m_mrEnabled)
        {
            emitKnownObject([&]() { SerializePrivateMrExtensionObject(it); });
        }
        emitKnownObject([&]() { SerializeRsvpHopObject(it); });
        emitKnownObject([&]() { SerializeTimeValuesObject(it); });
        emitKnownObject([&]() { SerializeStyleObject(it); });
        emitKnownObject([&]() { SerializeFlowspecObject(it); });
        emitKnownObject([&]() { SerializeFilterSpecObject(it); });
        break;
    case PATH_TEAR:
        emitKnownObject([&]() { SerializeSessionObject(it); });
        if (m_useNs3SessionIdObject)
        {
            emitKnownObject([&]() { SerializePrivateSessionIdObject(it); });
        }
        if (m_mrEnabled)
        {
            emitKnownObject([&]() { SerializePrivateMrExtensionObject(it); });
        }
        emitKnownObject([&]() { SerializeRsvpHopObject(it); });
        emitKnownObject([&]() { SerializeSenderTemplateObject(it); });
        break;
    case RESV_TEAR:
        emitKnownObject([&]() { SerializeSessionObject(it); });
        if (m_useNs3SessionIdObject)
        {
            emitKnownObject([&]() { SerializePrivateSessionIdObject(it); });
        }
        if (m_mrEnabled)
        {
            emitKnownObject([&]() { SerializePrivateMrExtensionObject(it); });
        }
        emitKnownObject([&]() { SerializeRsvpHopObject(it); });
        emitKnownObject([&]() { SerializeStyleObject(it); });
        emitKnownObject([&]() { SerializeFilterSpecObject(it); });
        break;
    case RESV_ERR:
        emitKnownObject([&]() { SerializeSessionObject(it); });
        if (m_useNs3SessionIdObject)
        {
            emitKnownObject([&]() { SerializePrivateSessionIdObject(it); });
        }
        if (m_mrEnabled)
        {
            emitKnownObject([&]() { SerializePrivateMrExtensionObject(it); });
        }
        emitKnownObject([&]() { SerializeRsvpHopObject(it); });
        emitKnownObject([&]() { SerializeErrorSpecObject(it); });
        emitKnownObject([&]() { SerializeStyleObject(it); });
        emitKnownObject([&]() { SerializeFlowspecObject(it); });
        emitKnownObject([&]() { SerializeFilterSpecObject(it); });
        break;
    case PATH_ERR:
        emitKnownObject([&]() { SerializeSessionObject(it); });
        if (m_useNs3SessionIdObject)
        {
            emitKnownObject([&]() { SerializePrivateSessionIdObject(it); });
        }
        if (m_mrEnabled)
        {
            emitKnownObject([&]() { SerializePrivateMrExtensionObject(it); });
        }
        emitKnownObject([&]() { SerializeErrorSpecObject(it); });
        emitKnownObject([&]() { SerializeSenderTemplateObject(it); });
        emitKnownObject([&]() { SerializeSenderTspecObject(it); });
        break;
    case RESV_CONF:
    default:
        break;
    }
    // Flush unknown forwardable objects positioned after all known objects.
    while (preservedCursor < m_unknownForwardableObjects.size())
    {
        for (const uint8_t byte : m_unknownForwardableObjects[preservedCursor].bytes)
        {
            it.WriteU8(byte);
        }
        ++preservedCursor;
        ++emittedObjectIndex;
    }
}

bool
RsvpHeader::ValidateRequiredObjects(const ParsedObjectPresence& presence) const
{
    switch (m_messageType)
    {
    case PATH:
        return presence.session && presence.rsvpHop && presence.timeValues &&
               presence.senderTemplate && presence.senderTspec;
    case RESV:
        return presence.session && presence.rsvpHop && presence.timeValues && presence.style &&
               presence.flowspec && presence.filterSpec;
    case PATH_TEAR:
        return presence.session && presence.rsvpHop && presence.senderTemplate;
    case RESV_TEAR:
        return presence.session && presence.rsvpHop && presence.style && presence.filterSpec;
    case RESV_ERR:
        return presence.session && presence.rsvpHop && (presence.errorSpec || presence.privateErrorCodeFallback) &&
               presence.style && presence.flowspec && presence.filterSpec;
    case PATH_ERR:
        return presence.session && presence.errorSpec && presence.senderTemplate && presence.senderTspec;
    case RESV_CONF:
        return true;
    default:
        return false;
    }
}

uint32_t
RsvpHeader::Deserialize(Buffer::Iterator start)
{
    m_valid = false;
    m_messageType = PATH;
    m_sessionId = 0;
    m_sender = Ipv4Address::GetAny();
    m_receiver = Ipv4Address::GetAny();
    m_requestedBandwidth = 0;
    m_errorCode = NO_ERROR;
    m_errorValue = 0;
    m_errorFlags = 0;
    m_errorNodeAddress = Ipv4Address::GetAny();
    m_sendTtl = 255;
    m_flags = RSVP_FLAGS;
    m_checksum = 0;
    m_reserved = RSVP_RESERVED;
    m_sessionProtocolId = SESSION_PROTOCOL_UDP;
    m_sessionFlags = 0;
    m_sessionDestinationPort = 0;
    m_timeValuesRefreshPeriodMs = 1000;
    m_styleOptionVector = STYLE_OPTION_VECTOR_FF;
    m_rsvpHopAddress = Ipv4Address::GetAny();
    m_rsvpHopLih = 0;
    m_mrEnabled = false;
    m_mrGroupId = 0;
    m_mrPathCount = 0;
    m_mrPathId = 0;
    m_mrMode = MR_MODE_DUPLICATE;
    m_unknownForwardableObjects.clear();
    SetParseError(PARSE_OK, NO_ERROR, 0);

    const uint32_t available = start.GetRemainingSize();
    if (available < COMMON_HEADER_SIZE)
    {
        SetParseError(PARSE_COMMON_HEADER_ERROR);
        return 0;
    }

    Buffer::Iterator it = start;

    const uint8_t versionAndFlags = it.ReadU8();
    const uint8_t version = static_cast<uint8_t>((versionAndFlags >> 4) & 0x0F);
    const uint8_t flags = static_cast<uint8_t>(versionAndFlags & 0x0F);
    const uint8_t messageType = it.ReadU8();
    const uint16_t checksum = it.ReadNtohU16();
    const uint8_t sendTtl = it.ReadU8();
    const uint8_t reserved = it.ReadU8();
    const uint16_t messageLength = it.ReadNtohU16();

    if (version != RSVP_VERSION)
    {
        SetParseError(PARSE_COMMON_HEADER_ERROR);
        return 0;
    }
    if (!IsRecognizedMessageType(messageType))
    {
        SetParseError(PARSE_COMMON_HEADER_ERROR);
        return 0;
    }
    if (messageLength < COMMON_HEADER_SIZE)
    {
        SetParseError(PARSE_COMMON_HEADER_ERROR);
        return 0;
    }
    if (messageLength > available)
    {
        SetParseError(PARSE_COMMON_HEADER_ERROR);
        return 0;
    }

    m_messageType = messageType;
    m_flags = flags;
    m_checksum = checksum;
    m_sendTtl = sendTtl;
    m_reserved = reserved;

    ParsedObjectPresence presence;
    uint32_t parsedBytes = COMMON_HEADER_SIZE;
    uint32_t objectIndex = 0;
    while (parsedBytes < messageLength)
    {
        if (messageLength - parsedBytes < 4)
        {
            SetParseError(PARSE_OBJECT_FORMAT_ERROR);
            return 0;
        }

        const uint16_t objectLength = it.ReadNtohU16();
        const uint8_t classNum = it.ReadU8();
        const uint8_t cType = it.ReadU8();
        parsedBytes += 4;

        if (objectLength < 4 || (objectLength % 4) != 0)
        {
            SetParseError(PARSE_OBJECT_FORMAT_ERROR);
            return 0;
        }
        if (parsedBytes + (objectLength - 4) > messageLength)
        {
            SetParseError(PARSE_OBJECT_FORMAT_ERROR);
            return 0;
        }

        const uint16_t bodyLength = static_cast<uint16_t>(objectLength - 4);
        bool parsedKnownObject = false;

        if (classNum == OBJ_SESSION && cType == CTYPE_SESSION_IPV4_UDP)
        {
            if (objectLength != OBJ_LEN_SESSION)
            {
                SetParseError(PARSE_OBJECT_FORMAT_ERROR);
                return 0;
            }
            m_receiver = Ipv4Address(it.ReadNtohU32());
            m_sessionProtocolId = it.ReadU8();
            m_sessionFlags = it.ReadU8();
            m_sessionDestinationPort = it.ReadNtohU16();
            presence.session = true;
            parsedKnownObject = true;
        }
        else if (classNum == OBJ_PRIVATE_SESSION_ID && cType == CTYPE_PRIVATE_SESSION_ID)
        {
            if (objectLength != OBJ_LEN_PRIVATE_SESSION_ID)
            {
                SetParseError(PARSE_OBJECT_FORMAT_ERROR);
                return 0;
            }
            m_sessionId = it.ReadNtohU32();
            presence.privateSessionId = true;
            parsedKnownObject = true;
        }
        else if (classNum == OBJ_PRIVATE_MR_EXTENSION && cType == CTYPE_PRIVATE_MR_EXTENSION)
        {
            if (objectLength != OBJ_LEN_PRIVATE_MR_EXTENSION)
            {
                SetParseError(PARSE_OBJECT_FORMAT_ERROR);
                return 0;
            }
            m_mrEnabled = it.ReadU8() != 0;
            const uint8_t mrMode = it.ReadU8();
            it.ReadNtohU16(); // reserved
            m_mrGroupId = it.ReadNtohU32();
            m_mrPathCount = it.ReadNtohU32();
            m_mrPathId = it.ReadNtohU32();
            m_mrMode = (mrMode == MR_MODE_DUPLICATE) ? mrMode : MR_MODE_DUPLICATE;
            presence.privateMrExtension = true;
            parsedKnownObject = true;
        }
        else if (classNum == OBJ_RSVP_HOP && cType == CTYPE_RSVP_HOP_IPV4)
        {
            if (objectLength != OBJ_LEN_RSVP_HOP)
            {
                SetParseError(PARSE_OBJECT_FORMAT_ERROR);
                return 0;
            }
            m_rsvpHopAddress = Ipv4Address(it.ReadNtohU32());
            m_rsvpHopLih = it.ReadNtohU32();
            presence.rsvpHop = true;
            parsedKnownObject = true;
        }
        else if (classNum == OBJ_ERROR_SPEC && cType == CTYPE_ERROR_SPEC_IPV4)
        {
            if (objectLength != OBJ_LEN_ERROR_SPEC)
            {
                SetParseError(PARSE_OBJECT_FORMAT_ERROR);
                return 0;
            }
            m_errorNodeAddress = Ipv4Address(it.ReadNtohU32());
            m_errorFlags = it.ReadU8();
            m_errorCode = it.ReadU8();
            m_errorValue = it.ReadNtohU16();
            presence.errorSpec = true;
            parsedKnownObject = true;
        }
        else if (classNum == OBJ_TIME_VALUES && cType == CTYPE_TIME_VALUES)
        {
            if (objectLength != OBJ_LEN_TIME_VALUES)
            {
                SetParseError(PARSE_OBJECT_FORMAT_ERROR);
                return 0;
            }
            m_timeValuesRefreshPeriodMs = it.ReadNtohU32();
            presence.timeValues = true;
            parsedKnownObject = true;
        }
        else if (classNum == OBJ_STYLE && cType == CTYPE_STYLE)
        {
            if (objectLength != OBJ_LEN_STYLE)
            {
                SetParseError(PARSE_OBJECT_FORMAT_ERROR);
                return 0;
            }
            const uint8_t styleFlags = it.ReadU8();
            const uint8_t b1 = it.ReadU8();
            const uint8_t b2 = it.ReadU8();
            const uint8_t b3 = it.ReadU8();
            (void)styleFlags;
            m_styleOptionVector = (static_cast<uint32_t>(b1) << 16) |
                                  (static_cast<uint32_t>(b2) << 8) |
                                  static_cast<uint32_t>(b3);
            presence.style = true;
            parsedKnownObject = true;
        }
        else if (classNum == OBJ_FLOWSPEC && cType == CTYPE_FLOWSPEC_INTSERV)
        {
            if (objectLength != OBJ_LEN_FLOWSPEC_SIMPLIFIED)
            {
                SetParseError(PARSE_OBJECT_FORMAT_ERROR);
                return 0;
            }
            m_requestedBandwidth = it.ReadNtohU32();
            presence.flowspec = true;
            parsedKnownObject = true;
        }
        else if (classNum == OBJ_FILTER_SPEC && cType == CTYPE_FILTER_SPEC_IPV4)
        {
            if (objectLength != OBJ_LEN_FILTER_SPEC)
            {
                SetParseError(PARSE_OBJECT_FORMAT_ERROR);
                return 0;
            }
            m_sender = Ipv4Address(it.ReadNtohU32());
            it.ReadNtohU16(); // reserved
            it.ReadNtohU16(); // src port
            presence.filterSpec = true;
            parsedKnownObject = true;
        }
        else if (classNum == OBJ_SENDER_TEMPLATE && cType == CTYPE_SENDER_TEMPLATE_IPV4)
        {
            if (objectLength != OBJ_LEN_SENDER_TEMPLATE)
            {
                SetParseError(PARSE_OBJECT_FORMAT_ERROR);
                return 0;
            }
            m_sender = Ipv4Address(it.ReadNtohU32());
            it.ReadNtohU16(); // reserved
            it.ReadNtohU16(); // src port
            presence.senderTemplate = true;
            parsedKnownObject = true;
        }
        else if (classNum == OBJ_SENDER_TSPEC && cType == CTYPE_SENDER_TSPEC_INTSERV)
        {
            if (objectLength != OBJ_LEN_SENDER_TSPEC_SIMPLIFIED)
            {
                SetParseError(PARSE_OBJECT_FORMAT_ERROR);
                return 0;
            }
            m_requestedBandwidth = it.ReadNtohU32();
            presence.senderTspec = true;
            parsedKnownObject = true;
        }
        else if (classNum == OBJ_PRIVATE_ERROR_CODE && cType == 1)
        {
            if (objectLength != OBJ_LEN_PRIVATE_ERROR_CODE)
            {
                SetParseError(PARSE_OBJECT_FORMAT_ERROR);
                return 0;
            }
            // Deprecated fallback: 兼容读取旧私有 error object，不用于新报文发送。
            m_errorCode = it.ReadU8();
            it.ReadU8();
            it.ReadU8();
            it.ReadU8();
            if (m_errorCode == ADMISSION_CONTROL_FAILURE && m_errorValue == 0)
            {
                m_errorValue = ERROR_VALUE_REQUESTED_BANDWIDTH_UNAVAILABLE;
            }
            presence.privateErrorCodeFallback = true;
            parsedKnownObject = true;
        }

        if (!parsedKnownObject)
        {
            if (IsKnownClass(classNum))
            {
                const uint16_t errValue =
                    static_cast<uint16_t>((static_cast<uint16_t>(classNum) << 8) | cType);
                SetParseError(PARSE_UNKNOWN_CTYPE_REJECTED, UNKNOWN_OBJECT_CTYPE, errValue);
                return 0;
            }

            const uint8_t classBehavior = static_cast<uint8_t>((classNum >> 6) & 0x03);
            if (classBehavior == 0x00)
            {
                const uint16_t errValue =
                    static_cast<uint16_t>((static_cast<uint16_t>(classNum) << 8) | cType);
                SetParseError(PARSE_UNKNOWN_CLASS_REJECTED, UNKNOWN_OBJECT_CLASS, errValue);
                return 0;
            }
            if (classBehavior == 0x02)
            {
                // unknown class high bits 10: ignore/drop object.
                it.Next(bodyLength);
                parsedKnownObject = true;
            }
            else if (classBehavior == 0x03)
            {
                // unknown class high bits 11: preserve raw object for re-serialization.
                PreservedUnknownObject preserved;
                preserved.objectIndex = objectIndex;
                preserved.bytes.resize(objectLength);
                preserved.bytes[0] = static_cast<uint8_t>((objectLength >> 8) & 0xFF);
                preserved.bytes[1] = static_cast<uint8_t>(objectLength & 0xFF);
                preserved.bytes[2] = classNum;
                preserved.bytes[3] = cType;
                for (uint16_t i = 0; i < bodyLength; ++i)
                {
                    preserved.bytes[4 + i] = it.ReadU8();
                }
                m_unknownForwardableObjects.push_back(std::move(preserved));
                parsedKnownObject = true;
            }
            else
            {
                // 01 未在当前最小实现中支持，按 reject 处理。
                const uint16_t errValue =
                    static_cast<uint16_t>((static_cast<uint16_t>(classNum) << 8) | cType);
                SetParseError(PARSE_UNKNOWN_CLASS_REJECTED, UNKNOWN_OBJECT_CLASS, errValue);
                return 0;
            }
        }

        parsedBytes += bodyLength;
        ++objectIndex;
    }

    if (parsedBytes != messageLength)
    {
        SetParseError(PARSE_OBJECT_FORMAT_ERROR);
        return 0;
    }

    if (!ValidateRequiredObjects(presence))
    {
        SetParseError(PARSE_MISSING_REQUIRED_OBJECTS);
        return 0;
    }

    if (!presence.privateSessionId && m_useLegacyDstPortSessionIdFallback)
    {
        // Deprecated compatibility fallback:
        // 旧报文可能把 sessionId 放在 SESSION.DstPort。新报文不再这样做。
        m_sessionId = m_sessionDestinationPort;
    }

    if ((m_messageType == RESV || m_messageType == RESV_TEAR || m_messageType == RESV_ERR) &&
        m_styleOptionVector != STYLE_OPTION_VECTOR_FF)
    {
        // 当前仅支持 simplified FF-style。
        SetParseError(PARSE_UNSUPPORTED_STYLE);
        return 0;
    }

    m_valid = true;
    SetParseError(PARSE_OK, NO_ERROR, 0);
    return messageLength;
}

uint32_t
RsvpHeader::GetSerializedSize() const
{
    return ComputeMessageLength();
}

void
RsvpHeader::Print(std::ostream& os) const
{
    os << "type=" << GetMessageTypeName(m_messageType) << "(" << static_cast<uint32_t>(m_messageType)
       << ")"
       << ", session=" << m_sessionId << ", sender=" << m_sender << ", receiver=" << m_receiver
       << ", sessionProtocol=" << static_cast<uint32_t>(m_sessionProtocolId)
       << ", sessionDstPort=" << m_sessionDestinationPort
       << ", requestedBandwidth=" << m_requestedBandwidth
       << ", errorCode=" << static_cast<uint32_t>(m_errorCode)
       << ", errorValue=" << m_errorValue
       << ", errorFlags=" << static_cast<uint32_t>(m_errorFlags)
       << ", errorNode=" << m_errorNodeAddress
       << ", ttl=" << static_cast<uint32_t>(m_sendTtl)
       << ", mrEnabled=" << (m_mrEnabled ? "true" : "false")
       << ", mrGroupId=" << m_mrGroupId
       << ", mrPathCount=" << m_mrPathCount
       << ", mrPathId=" << m_mrPathId
       << ", mrMode=" << static_cast<uint32_t>(m_mrMode)
       << ", len=" << ComputeMessageLength()
       << ", valid=" << (m_valid ? "true" : "false");
}

} // namespace ns3
