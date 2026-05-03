/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ns3/network-module.h"
#include "ns3/rsvp-header.h"
#include "ns3/test.h"

#include <array>
#include <vector>

namespace ns3
{

namespace
{

struct EncodedObject
{
    uint16_t length;
    uint8_t classNum;
    uint8_t cType;
    uint32_t offset;
};

uint16_t
ReadU16(const std::vector<uint8_t>& bytes, uint32_t offset)
{
    return static_cast<uint16_t>((static_cast<uint16_t>(bytes.at(offset)) << 8) |
                                 static_cast<uint16_t>(bytes.at(offset + 1)));
}

uint32_t
ReadU32(const std::vector<uint8_t>& bytes, uint32_t offset)
{
    return (static_cast<uint32_t>(bytes.at(offset)) << 24) |
           (static_cast<uint32_t>(bytes.at(offset + 1)) << 16) |
           (static_cast<uint32_t>(bytes.at(offset + 2)) << 8) |
           static_cast<uint32_t>(bytes.at(offset + 3));
}

std::vector<uint8_t>
SerializeHeader(const RsvpHeader& header)
{
    Ptr<Packet> packet = Create<Packet>();
    packet->AddHeader(header);

    std::vector<uint8_t> bytes(packet->GetSize());
    packet->CopyData(bytes.data(), bytes.size());
    return bytes;
}

std::vector<EncodedObject>
ParseObjects(const std::vector<uint8_t>& bytes)
{
    std::vector<EncodedObject> objects;
    if (bytes.size() < RsvpHeader::COMMON_HEADER_SIZE)
    {
        return objects;
    }

    const uint16_t totalLength = ReadU16(bytes, 6);
    uint32_t offset = RsvpHeader::COMMON_HEADER_SIZE;
    while (offset + 4 <= totalLength && totalLength <= bytes.size())
    {
        EncodedObject object;
        object.length = ReadU16(bytes, offset);
        object.classNum = bytes.at(offset + 2);
        object.cType = bytes.at(offset + 3);
        object.offset = offset;
        objects.push_back(object);

        if (object.length < 4)
        {
            break;
        }

        offset += object.length;
    }

    return objects;
}

int
FindObjectIndex(const std::vector<EncodedObject>& objects, uint8_t classNum)
{
    for (uint32_t i = 0; i < objects.size(); ++i)
    {
        if (objects.at(i).classNum == classNum)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

uint32_t
DeserializeHeader(const std::vector<uint8_t>& bytes, RsvpHeader& decoded)
{
    Ptr<Packet> packet = Create<Packet>(bytes.data(), bytes.size());
    return packet->RemoveHeader(decoded);
}

} // namespace

class RsvpHeaderWireFormatTestCase : public TestCase
{
  public:
    RsvpHeaderWireFormatTestCase()
        : TestCase("rsvp header should use RFC2205-like minimal wire format")
    {
    }

  private:
    void DoRun() override
    {
        // Message type mapping checks.
        std::array<std::pair<uint8_t, uint8_t>, 6> typeMappings = {
            std::pair<uint8_t, uint8_t>{RsvpHeader::PATH, 1},
            std::pair<uint8_t, uint8_t>{RsvpHeader::RESV, 2},
            std::pair<uint8_t, uint8_t>{RsvpHeader::PATH_ERR, 3},
            std::pair<uint8_t, uint8_t>{RsvpHeader::RESV_ERR, 4},
            std::pair<uint8_t, uint8_t>{RsvpHeader::PATH_TEAR, 5},
            std::pair<uint8_t, uint8_t>{RsvpHeader::RESV_TEAR, 6},
        };

        for (const auto& mapping : typeMappings)
        {
            RsvpHeader header;
            header.SetMessageType(mapping.first);
            header.SetSessionId(77);
            header.SetSender(Ipv4Address("10.0.0.1"));
            header.SetReceiver(Ipv4Address("10.0.0.2"));
            header.SetRequestedBandwidth(1200);
            const auto bytes = SerializeHeader(header);
            NS_TEST_ASSERT_MSG_EQ(bytes.at(1), mapping.second, "RFC message type code mismatch");
        }

        // PATH: SESSION, RSVP_HOP, TIME_VALUES, SENDER_TEMPLATE, SENDER_TSPEC
        RsvpHeader pathHeader;
        NS_TEST_ASSERT_MSG_EQ(pathHeader.GetUseNs3SessionIdObject(),
                              true,
                              "Default mode should enable ns-3 private sessionId object");
        NS_TEST_ASSERT_MSG_EQ(pathHeader.GetUseLegacyDstPortSessionIdFallback(),
                              true,
                              "Default mode should enable legacy DstPort fallback");
        pathHeader.SetMessageType(RsvpHeader::PATH);
        pathHeader.SetSessionId(0x12345678u);
        pathHeader.SetDestinationPort(4500u);
        pathHeader.SetProtocolId(17);
        pathHeader.SetSender(Ipv4Address("10.1.1.1"));
        pathHeader.SetReceiver(Ipv4Address("10.2.2.2"));
        pathHeader.SetRequestedBandwidth(3400);
        pathHeader.SetSendTtl(200);

        const auto pathBytes = SerializeHeader(pathHeader);
        const bool hasCommonHeader = pathBytes.size() >= RsvpHeader::COMMON_HEADER_SIZE;
        NS_TEST_ASSERT_MSG_EQ(hasCommonHeader, true, "Serialized RSVP message should include common header");
        NS_TEST_ASSERT_MSG_EQ(static_cast<uint8_t>(pathBytes.at(0) >> 4),
                              RsvpHeader::RSVP_VERSION,
                              "Version should be 1");
        NS_TEST_ASSERT_MSG_EQ(static_cast<uint8_t>(pathBytes.at(0) & 0x0F),
                              0u,
                              "Flags should be 0");
        NS_TEST_ASSERT_MSG_EQ(pathBytes.at(1), RsvpHeader::PATH, "PATH message type mismatch");
        NS_TEST_ASSERT_MSG_EQ(ReadU16(pathBytes, 2), 0u, "Checksum should be all-zero");
        NS_TEST_ASSERT_MSG_EQ(pathBytes.at(4), 200u, "Send_TTL should be serialized");
        NS_TEST_ASSERT_MSG_EQ(pathBytes.at(5), 0u, "Reserved should be 0");
        NS_TEST_ASSERT_MSG_EQ(ReadU16(pathBytes, 6),
                              pathBytes.size(),
                              "RSVP length should equal full message length");

        const auto pathObjects = ParseObjects(pathBytes);
        NS_TEST_ASSERT_MSG_EQ(pathObjects.size(),
                              6u,
                              "Path should include 6 objects (including private sessionId object)");

        NS_TEST_ASSERT_MSG_EQ(pathObjects.at(0).length, 12u, "SESSION length mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathObjects.at(0).classNum, 1u, "SESSION class mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathObjects.at(0).cType, 1u, "SESSION c-type mismatch");

        NS_TEST_ASSERT_MSG_EQ(pathObjects.at(1).length, 8u, "Private SessionId object length mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathObjects.at(1).classNum, 193u, "Private SessionId class mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathObjects.at(1).cType, 1u, "Private SessionId c-type mismatch");
        NS_TEST_ASSERT_MSG_EQ(ReadU32(pathBytes, pathObjects.at(1).offset + 4),
                              0x12345678u,
                              "Private SessionId body mismatch");

        NS_TEST_ASSERT_MSG_EQ(pathObjects.at(2).length, 12u, "RSVP_HOP length mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathObjects.at(2).classNum, 3u, "RSVP_HOP class mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathObjects.at(2).cType, 1u, "RSVP_HOP c-type mismatch");

        NS_TEST_ASSERT_MSG_EQ(pathObjects.at(3).length, 8u, "TIME_VALUES length mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathObjects.at(3).classNum, 5u, "TIME_VALUES class mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathObjects.at(3).cType, 1u, "TIME_VALUES c-type mismatch");

        NS_TEST_ASSERT_MSG_EQ(pathObjects.at(4).length, 12u, "SENDER_TEMPLATE length mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathObjects.at(4).classNum, 11u, "SENDER_TEMPLATE class mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathObjects.at(4).cType, 1u, "SENDER_TEMPLATE c-type mismatch");

        NS_TEST_ASSERT_MSG_EQ(pathObjects.at(5).length, 8u, "SENDER_TSPEC length mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathObjects.at(5).classNum, 12u, "SENDER_TSPEC class mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathObjects.at(5).cType, 2u, "SENDER_TSPEC c-type mismatch");

        NS_TEST_ASSERT_MSG_EQ(ReadU32(pathBytes, pathObjects.at(0).offset + 4),
                              Ipv4Address("10.2.2.2").Get(),
                              "SESSION DestAddress mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathBytes.at(pathObjects.at(0).offset + 8),
                              17u,
                              "SESSION protocol should be UDP (17)");
        NS_TEST_ASSERT_MSG_EQ(ReadU16(pathBytes, pathObjects.at(0).offset + 10),
                              4500u,
                              "SESSION DstPort should follow configured destination port");
        const bool dstPortNotSessionLow16 =
            ReadU16(pathBytes, pathObjects.at(0).offset + 10) != (0x12345678u & 0xFFFFu);
        NS_TEST_ASSERT_MSG_EQ(dstPortNotSessionLow16,
                              true,
                              "SESSION DstPort should not encode sessionId low 16 bits");
        NS_TEST_ASSERT_MSG_EQ(ReadU32(pathBytes, pathObjects.at(4).offset + 4),
                              Ipv4Address("10.1.1.1").Get(),
                              "SENDER_TEMPLATE src mismatch");

        RsvpHeader pathDecoded;
        const uint32_t pathConsumed = DeserializeHeader(pathBytes, pathDecoded);
        NS_TEST_ASSERT_MSG_EQ(pathConsumed,
                              pathBytes.size(),
                              "Deserializer should consume full PATH message");
        NS_TEST_ASSERT_MSG_EQ(pathDecoded.IsValid(), true, "Decoded PATH should be valid");
        NS_TEST_ASSERT_MSG_EQ(pathDecoded.GetMessageType(), RsvpHeader::PATH, "PATH type mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathDecoded.GetSessionId(), 0x12345678u, "PATH sessionId mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathDecoded.GetDestinationPort(), 4500u, "PATH destination port mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathDecoded.GetProtocolId(), 17u, "PATH protocol id mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathDecoded.GetSender(), Ipv4Address("10.1.1.1"), "PATH sender mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathDecoded.GetReceiver(),
                              Ipv4Address("10.2.2.2"),
                              "PATH receiver mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathDecoded.GetRequestedBandwidth(),
                              3400u,
                              "PATH SENDER_TSPEC round-trip mismatch");

        // 32-bit internal sessionId should round-trip independently from SESSION.DstPort.
        RsvpHeader highSessionHeader;
        highSessionHeader.SetMessageType(RsvpHeader::PATH);
        highSessionHeader.SetSessionId(70000u);
        highSessionHeader.SetDestinationPort(0u);
        highSessionHeader.SetSender(Ipv4Address("10.1.9.1"));
        highSessionHeader.SetReceiver(Ipv4Address("10.2.9.2"));
        highSessionHeader.SetRequestedBandwidth(1234u);
        const auto highSessionBytes = SerializeHeader(highSessionHeader);
        const auto highSessionObjects = ParseObjects(highSessionBytes);
        const int highSessionPrivateIndex = FindObjectIndex(highSessionObjects, 193u);
        const bool hasPrivateSessionObject = highSessionPrivateIndex >= 0;
        NS_TEST_ASSERT_MSG_EQ(hasPrivateSessionObject, true, "Path should carry private sessionId object");
        NS_TEST_ASSERT_MSG_EQ(ReadU32(highSessionBytes,
                                      highSessionObjects.at(static_cast<uint32_t>(highSessionPrivateIndex)).offset +
                                          4),
                              70000u,
                              "Private sessionId should carry full 32-bit value");
        NS_TEST_ASSERT_MSG_EQ(ReadU16(highSessionBytes, highSessionObjects.at(0).offset + 10),
                              0u,
                              "SESSION DstPort should not be polluted by internal sessionId");
        RsvpHeader highSessionDecoded;
        const uint32_t highSessionConsumed = DeserializeHeader(highSessionBytes, highSessionDecoded);
        NS_TEST_ASSERT_MSG_EQ(highSessionConsumed,
                              highSessionBytes.size(),
                              "High sessionId message should deserialize");
        NS_TEST_ASSERT_MSG_EQ(highSessionDecoded.GetSessionId(), 70000u, "High sessionId mismatch");
        NS_TEST_ASSERT_MSG_EQ(highSessionDecoded.GetDestinationPort(), 0u, "High session DstPort mismatch");

        // Strict RFC-like mode: disable ns-3 private sessionId object emission.
        RsvpHeader strictPath;
        strictPath.SetUseNs3SessionIdObject(false);
        strictPath.SetMessageType(RsvpHeader::PATH);
        strictPath.SetSessionId(0xABCDEF12u);
        strictPath.SetDestinationPort(5050u);
        strictPath.SetSender(Ipv4Address("10.31.1.1"));
        strictPath.SetReceiver(Ipv4Address("10.31.2.2"));
        strictPath.SetRequestedBandwidth(1200u);
        const auto strictPathBytes = SerializeHeader(strictPath);
        const auto strictPathObjects = ParseObjects(strictPathBytes);
        const int strictPathPrivateIndex = FindObjectIndex(strictPathObjects, 193u);
        const bool strictPathHasPrivate = strictPathPrivateIndex >= 0;
        NS_TEST_ASSERT_MSG_EQ(strictPathHasPrivate,
                              false,
                              "Strict PATH must not include private sessionId object");
        NS_TEST_ASSERT_MSG_EQ(ReadU16(strictPathBytes, strictPathObjects.at(0).offset + 10),
                              5050u,
                              "Strict PATH SESSION DstPort should keep RFC semantics");
        RsvpHeader strictPathDecoded;
        strictPathDecoded.SetUseLegacyDstPortSessionIdFallback(false);
        const uint32_t strictPathConsumed = DeserializeHeader(strictPathBytes, strictPathDecoded);
        NS_TEST_ASSERT_MSG_EQ(strictPathConsumed,
                              strictPathBytes.size(),
                              "Strict PATH should deserialize");
        NS_TEST_ASSERT_MSG_EQ(strictPathDecoded.IsValid(), true, "Strict PATH should be valid");
        NS_TEST_ASSERT_MSG_EQ(strictPathDecoded.GetSessionId(),
                              0u,
                              "Strict PATH without private object and fallback should not recover sessionId");
        NS_TEST_ASSERT_MSG_EQ(strictPathDecoded.GetDestinationPort(),
                              5050u,
                              "Strict PATH destination port mismatch");

        RsvpHeader strictResv;
        strictResv.SetUseNs3SessionIdObject(false);
        strictResv.SetMessageType(RsvpHeader::RESV);
        strictResv.SetSessionId(0x13572468u);
        strictResv.SetDestinationPort(0u);
        strictResv.SetSender(Ipv4Address("10.32.1.1"));
        strictResv.SetReceiver(Ipv4Address("10.32.2.2"));
        strictResv.SetRequestedBandwidth(1600u);
        const auto strictResvBytes = SerializeHeader(strictResv);
        const auto strictResvObjects = ParseObjects(strictResvBytes);
        const int strictResvPrivateIndex = FindObjectIndex(strictResvObjects, 193u);
        const bool strictResvNoPrivate = strictResvPrivateIndex < 0;
        NS_TEST_ASSERT_MSG_EQ(strictResvNoPrivate, true, "Strict RESV must not include private sessionId object");
        NS_TEST_ASSERT_MSG_EQ(ReadU16(strictResvBytes, strictResvObjects.at(0).offset + 10),
                              0u,
                              "Strict RESV SESSION DstPort should remain configured value");

        RsvpHeader strictResvErr;
        strictResvErr.SetUseNs3SessionIdObject(false);
        strictResvErr.SetMessageType(RsvpHeader::RESV_ERR);
        strictResvErr.SetSessionId(0x22334455u);
        strictResvErr.SetDestinationPort(6060u);
        strictResvErr.SetSender(Ipv4Address("10.33.1.1"));
        strictResvErr.SetReceiver(Ipv4Address("10.33.2.2"));
        strictResvErr.SetRequestedBandwidth(1700u);
        strictResvErr.SetErrorNodeAddress(Ipv4Address("10.33.9.9"));
        strictResvErr.SetErrorCode(RsvpHeader::UNKNOWN_OBJECT_CLASS);
        strictResvErr.SetErrorValue(static_cast<uint16_t>((2u << 8) | 77u));
        const auto strictResvErrBytes = SerializeHeader(strictResvErr);
        const auto strictResvErrObjects = ParseObjects(strictResvErrBytes);
        const int strictResvErrPrivateIndex = FindObjectIndex(strictResvErrObjects, 193u);
        const bool strictResvErrNoPrivate = strictResvErrPrivateIndex < 0;
        NS_TEST_ASSERT_MSG_EQ(strictResvErrNoPrivate,
                              true,
                              "Strict ResvErr must not include private sessionId object");
        NS_TEST_ASSERT_MSG_EQ(ReadU16(strictResvErrBytes, 6),
                              strictResvErrBytes.size(),
                              "Strict ResvErr RSVP Length should remain correct");
        NS_TEST_ASSERT_MSG_EQ(ReadU16(strictResvErrBytes, strictResvErrObjects.at(0).offset + 10),
                              6060u,
                              "Strict ResvErr SESSION DstPort should keep RFC semantics");

        // MR private extension object should round-trip when enabled.
        RsvpHeader mrPath;
        mrPath.SetMessageType(RsvpHeader::PATH);
        mrPath.SetSessionId(101u);
        mrPath.SetSender(Ipv4Address("10.40.1.1"));
        mrPath.SetReceiver(Ipv4Address("10.40.2.2"));
        mrPath.SetMrEnabled(true);
        mrPath.SetMrGroupId(1001u);
        mrPath.SetMrPathCount(3u);
        mrPath.SetMrPathId(2u);
        mrPath.SetMrMode(RsvpHeader::MR_MODE_DUPLICATE);
        const auto mrPathBytes = SerializeHeader(mrPath);
        const auto mrPathObjects = ParseObjects(mrPathBytes);
        const int mrObjectIndex = FindObjectIndex(mrPathObjects, 194u);
        const bool hasMrObject = mrObjectIndex >= 0;
        NS_TEST_ASSERT_MSG_EQ(hasMrObject,
                              true,
                              "MR-enabled PATH should carry private MR extension object");
        const auto& mrObject = mrPathObjects.at(static_cast<uint32_t>(mrObjectIndex));
        NS_TEST_ASSERT_MSG_EQ(mrObject.length, 20u, "MR extension object length mismatch");
        NS_TEST_ASSERT_MSG_EQ(ReadU32(mrPathBytes, mrObject.offset + 8),
                              1001u,
                              "MR extension groupId mismatch");
        NS_TEST_ASSERT_MSG_EQ(ReadU32(mrPathBytes, mrObject.offset + 12),
                              3u,
                              "MR extension pathCount mismatch");
        NS_TEST_ASSERT_MSG_EQ(ReadU32(mrPathBytes, mrObject.offset + 16),
                              2u,
                              "MR extension pathId mismatch");
        RsvpHeader mrPathDecoded;
        const uint32_t mrPathConsumed = DeserializeHeader(mrPathBytes, mrPathDecoded);
        NS_TEST_ASSERT_MSG_EQ(mrPathConsumed, mrPathBytes.size(), "MR PATH should deserialize");
        NS_TEST_ASSERT_MSG_EQ(mrPathDecoded.GetMrEnabled(), true, "MR enabled flag mismatch");
        NS_TEST_ASSERT_MSG_EQ(mrPathDecoded.GetMrGroupId(), 1001u, "MR groupId mismatch");
        NS_TEST_ASSERT_MSG_EQ(mrPathDecoded.GetMrPathCount(), 3u, "MR pathCount mismatch");
        NS_TEST_ASSERT_MSG_EQ(mrPathDecoded.GetMrPathId(), 2u, "MR pathId mismatch");
        NS_TEST_ASSERT_MSG_EQ(mrPathDecoded.GetMrMode(),
                              RsvpHeader::MR_MODE_DUPLICATE,
                              "MR mode mismatch");

        // unknown class high bits 10: ignore/drop object, message still valid.
        auto appendRawObject = [](std::vector<uint8_t>& bytes,
                                  uint8_t classNum,
                                  uint8_t cType,
                                  const std::array<uint8_t, 4>& body) {
            bytes.push_back(0);
            bytes.push_back(8);
            bytes.push_back(classNum);
            bytes.push_back(cType);
            for (const uint8_t value : body)
            {
                bytes.push_back(value);
            }
            const uint16_t newLen = static_cast<uint16_t>(bytes.size());
            bytes.at(6) = static_cast<uint8_t>((newLen >> 8) & 0xFF);
            bytes.at(7) = static_cast<uint8_t>(newLen & 0xFF);
        };

        auto unknownDropBytes = pathBytes;
        appendRawObject(unknownDropBytes, 130u /* high bits 10 */, 9u, {0xAA, 0xBB, 0xCC, 0xDD});
        RsvpHeader unknownDropDecoded;
        const uint32_t unknownDropConsumed = DeserializeHeader(unknownDropBytes, unknownDropDecoded);
        NS_TEST_ASSERT_MSG_EQ(unknownDropConsumed,
                              unknownDropBytes.size(),
                              "unknown class(10) message should deserialize");
        NS_TEST_ASSERT_MSG_EQ(unknownDropDecoded.IsValid(), true, "unknown class(10) should remain valid");
        NS_TEST_ASSERT_MSG_EQ(unknownDropDecoded.GetParseError(),
                              RsvpHeader::PARSE_OK,
                              "unknown class(10) should not set parse error");
        NS_TEST_ASSERT_MSG_EQ(unknownDropDecoded.GetUnknownForwardableObjectCount(),
                              0u,
                              "unknown class(10) should not be preserved");
        const auto reserializedDrop = SerializeHeader(unknownDropDecoded);
        NS_TEST_ASSERT_MSG_EQ(reserializedDrop.size() + 8u,
                              unknownDropBytes.size(),
                              "unknown class(10) object should be dropped on re-serialize");
        const auto reserializedDropObjects = ParseObjects(reserializedDrop);
        const int droppedClassIndex = FindObjectIndex(reserializedDropObjects, 130u);
        const bool droppedObjectAbsent = droppedClassIndex < 0;
        NS_TEST_ASSERT_MSG_EQ(droppedObjectAbsent,
                              true,
                              "unknown class(10) object should not appear after re-serialize");

        // unknown class high bits 11: preserve raw object, message still valid.
        auto unknownPreserveBytes = pathBytes;
        appendRawObject(unknownPreserveBytes, 200u /* high bits 11 */, 7u, {0x11, 0x22, 0x33, 0x44});
        RsvpHeader unknownPreserveDecoded;
        const uint32_t unknownPreserveConsumed =
            DeserializeHeader(unknownPreserveBytes, unknownPreserveDecoded);
        NS_TEST_ASSERT_MSG_EQ(unknownPreserveConsumed,
                              unknownPreserveBytes.size(),
                              "unknown class(11) message should deserialize");
        NS_TEST_ASSERT_MSG_EQ(unknownPreserveDecoded.IsValid(),
                              true,
                              "unknown class(11) should remain valid");
        NS_TEST_ASSERT_MSG_EQ(unknownPreserveDecoded.GetUnknownForwardableObjectCount(),
                              1u,
                              "unknown class(11) object should be preserved");
        const auto reserializedPreserve = SerializeHeader(unknownPreserveDecoded);
        NS_TEST_ASSERT_MSG_EQ(reserializedPreserve.size(),
                              unknownPreserveBytes.size(),
                              "unknown class(11) object should be serialized back");
        const auto reserializedPreserveObjects = ParseObjects(reserializedPreserve);
        const int preservedClassIndex = FindObjectIndex(reserializedPreserveObjects, 200u);
        const bool hasPreservedClass = preservedClassIndex >= 0;
        NS_TEST_ASSERT_MSG_EQ(hasPreservedClass, true, "unknown class(11) should remain on wire");
        const uint32_t preservedOffset =
            reserializedPreserveObjects.at(static_cast<uint32_t>(preservedClassIndex)).offset;
        NS_TEST_ASSERT_MSG_EQ(ReadU16(reserializedPreserve, preservedOffset), 8u, "preserved length mismatch");
        NS_TEST_ASSERT_MSG_EQ(reserializedPreserve.at(preservedOffset + 2),
                              200u,
                              "preserved class mismatch");
        NS_TEST_ASSERT_MSG_EQ(reserializedPreserve.at(preservedOffset + 3),
                              7u,
                              "preserved c-type mismatch");
        NS_TEST_ASSERT_MSG_EQ(ReadU32(reserializedPreserve, preservedOffset + 4),
                              0x11223344u,
                              "preserved body mismatch");

        // RESV: SESSION, RSVP_HOP, TIME_VALUES, STYLE, FLOWSPEC, FILTER_SPEC
        RsvpHeader resvHeader;
        resvHeader.SetMessageType(RsvpHeader::RESV);
        resvHeader.SetSessionId(222);
        resvHeader.SetSender(Ipv4Address("10.3.3.3"));
        resvHeader.SetReceiver(Ipv4Address("10.4.4.4"));
        resvHeader.SetRequestedBandwidth(2500);

        const auto resvBytes = SerializeHeader(resvHeader);
        NS_TEST_ASSERT_MSG_EQ(resvBytes.at(1), RsvpHeader::RESV, "Resv message type mismatch");

        const auto resvObjects = ParseObjects(resvBytes);
        NS_TEST_ASSERT_MSG_EQ(resvObjects.size(), 7u, "Resv should include 7 objects");

        NS_TEST_ASSERT_MSG_EQ(resvObjects.at(0).classNum, 1u, "Resv SESSION class mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvObjects.at(1).classNum, 193u, "Resv private sessionId class mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvObjects.at(2).classNum, 3u, "Resv RSVP_HOP class mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvObjects.at(3).classNum, 5u, "Resv TIME_VALUES class mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvObjects.at(4).classNum, 8u, "Resv STYLE class mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvObjects.at(5).classNum, 9u, "Resv FLOWSPEC class mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvObjects.at(6).classNum, 10u, "Resv FILTER_SPEC class mismatch");

        NS_TEST_ASSERT_MSG_EQ(resvObjects.at(0).length, 12u, "Resv SESSION length mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvObjects.at(1).length, 8u, "Resv private sessionId length mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvObjects.at(2).length, 12u, "Resv RSVP_HOP length mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvObjects.at(3).length, 8u, "Resv TIME_VALUES length mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvObjects.at(4).length, 8u, "Resv STYLE length mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvObjects.at(5).length, 8u, "Resv FLOWSPEC length mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvObjects.at(6).length, 12u, "Resv FILTER_SPEC length mismatch");

        NS_TEST_ASSERT_MSG_EQ(static_cast<uint8_t>(resvBytes.at(resvObjects.at(4).offset + 4)),
                              0u,
                              "STYLE flags should be 0");
        const uint32_t styleOptionVector =
            (static_cast<uint32_t>(resvBytes.at(resvObjects.at(4).offset + 5)) << 16) |
            (static_cast<uint32_t>(resvBytes.at(resvObjects.at(4).offset + 6)) << 8) |
            static_cast<uint32_t>(resvBytes.at(resvObjects.at(4).offset + 7));
        NS_TEST_ASSERT_MSG_EQ(styleOptionVector,
                              10u,
                              "STYLE option vector should be FF (01010b)");
        NS_TEST_ASSERT_MSG_EQ(ReadU32(resvBytes, resvObjects.at(5).offset + 4),
                              2500u,
                              "FLOWSPEC simplified bandwidth mismatch");

        RsvpHeader resvDecoded;
        const uint32_t resvConsumed = DeserializeHeader(resvBytes, resvDecoded);
        NS_TEST_ASSERT_MSG_EQ(resvConsumed,
                              resvBytes.size(),
                              "Deserializer should consume full Resv message");
        NS_TEST_ASSERT_MSG_EQ(resvDecoded.IsValid(), true, "Decoded Resv should be valid");
        NS_TEST_ASSERT_MSG_EQ(resvDecoded.GetRequestedBandwidth(),
                              2500u,
                              "Resv requested bandwidth round-trip mismatch");

        // ResvErr: SESSION, RSVP_HOP, ERROR_SPEC, STYLE, FLOWSPEC, FILTER_SPEC
        RsvpHeader resvErrHeader;
        resvErrHeader.SetMessageType(RsvpHeader::RESV_ERR);
        resvErrHeader.SetSessionId(555);
        resvErrHeader.SetSender(Ipv4Address("10.10.10.1"));
        resvErrHeader.SetReceiver(Ipv4Address("10.10.10.2"));
        resvErrHeader.SetRequestedBandwidth(3100);
        resvErrHeader.SetErrorNodeAddress(Ipv4Address("10.10.10.254"));
        resvErrHeader.SetErrorFlags(0);
        resvErrHeader.SetErrorCode(RsvpHeader::ADMISSION_CONTROL_FAILURE);
        resvErrHeader.SetErrorValue(RsvpHeader::ERROR_VALUE_REQUESTED_BANDWIDTH_UNAVAILABLE);

        const auto resvErrBytes = SerializeHeader(resvErrHeader);
        NS_TEST_ASSERT_MSG_EQ(resvErrBytes.at(1), RsvpHeader::RESV_ERR, "ResvErr type mismatch");
        const auto resvErrObjects = ParseObjects(resvErrBytes);
        NS_TEST_ASSERT_MSG_EQ(resvErrObjects.size(), 7u, "ResvErr should include 7 objects");
        NS_TEST_ASSERT_MSG_EQ(resvErrObjects.at(0).classNum, 1u, "ResvErr SESSION class mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvErrObjects.at(1).classNum,
                              193u,
                              "ResvErr private sessionId class mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvErrObjects.at(2).classNum, 3u, "ResvErr RSVP_HOP class mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvErrObjects.at(3).classNum, 6u, "ResvErr ERROR_SPEC class mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvErrObjects.at(3).cType, 1u, "ResvErr ERROR_SPEC ctype mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvErrObjects.at(3).length, 12u, "ResvErr ERROR_SPEC length mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvErrObjects.at(4).classNum, 8u, "ResvErr STYLE class mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvErrObjects.at(5).classNum, 9u, "ResvErr FLOWSPEC class mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvErrObjects.at(6).classNum,
                              10u,
                              "ResvErr FILTER_SPEC class mismatch");

        bool containsPrivateErrorObject = false;
        for (const auto& object : resvErrObjects)
        {
            if (object.classNum == 192u)
            {
                containsPrivateErrorObject = true;
                break;
            }
        }
        NS_TEST_ASSERT_MSG_EQ(containsPrivateErrorObject,
                              false,
                              "New ResvErr should not emit private class 192 object");

        const uint32_t errorSpecOffset = resvErrObjects.at(3).offset;
        NS_TEST_ASSERT_MSG_EQ(ReadU32(resvErrBytes, errorSpecOffset + 4),
                              Ipv4Address("10.10.10.254").Get(),
                              "ERROR_SPEC node address mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvErrBytes.at(errorSpecOffset + 8), 0u, "ERROR_SPEC flags mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvErrBytes.at(errorSpecOffset + 9),
                              static_cast<uint8_t>(RsvpHeader::ADMISSION_CONTROL_FAILURE),
                              "ERROR_SPEC code mismatch");
        NS_TEST_ASSERT_MSG_EQ(ReadU16(resvErrBytes, errorSpecOffset + 10),
                              RsvpHeader::ERROR_VALUE_REQUESTED_BANDWIDTH_UNAVAILABLE,
                              "ERROR_SPEC value mismatch");

        RsvpHeader resvErrDecoded;
        const uint32_t resvErrConsumed = DeserializeHeader(resvErrBytes, resvErrDecoded);
        NS_TEST_ASSERT_MSG_EQ(resvErrConsumed,
                              resvErrBytes.size(),
                              "Deserializer should consume full ResvErr");
        NS_TEST_ASSERT_MSG_EQ(resvErrDecoded.IsValid(), true, "Decoded ResvErr should be valid");
        NS_TEST_ASSERT_MSG_EQ(resvErrDecoded.GetErrorCode(),
                              static_cast<uint8_t>(RsvpHeader::ADMISSION_CONTROL_FAILURE),
                              "ResvErr error code round-trip mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvErrDecoded.GetErrorValue(),
                              RsvpHeader::ERROR_VALUE_REQUESTED_BANDWIDTH_UNAVAILABLE,
                              "ResvErr error value round-trip mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvErrDecoded.GetErrorNodeAddress(),
                              Ipv4Address("10.10.10.254"),
                              "ResvErr error node round-trip mismatch");

        // PathErr: SESSION, ERROR_SPEC, SENDER_TEMPLATE, SENDER_TSPEC
        RsvpHeader pathErrHeader;
        pathErrHeader.SetMessageType(RsvpHeader::PATH_ERR);
        pathErrHeader.SetSessionId(556);
        pathErrHeader.SetSender(Ipv4Address("10.11.11.1"));
        pathErrHeader.SetReceiver(Ipv4Address("10.11.11.2"));
        pathErrHeader.SetRequestedBandwidth(800);
        pathErrHeader.SetErrorNodeAddress(Ipv4Address("10.11.11.254"));
        pathErrHeader.SetErrorFlags(0x01);
        pathErrHeader.SetErrorCode(RsvpHeader::NO_PATH_INFORMATION);
        pathErrHeader.SetErrorValue(0);

        const auto pathErrBytes = SerializeHeader(pathErrHeader);
        NS_TEST_ASSERT_MSG_EQ(pathErrBytes.at(1), RsvpHeader::PATH_ERR, "PathErr type mismatch");
        const auto pathErrObjects = ParseObjects(pathErrBytes);
        NS_TEST_ASSERT_MSG_EQ(pathErrObjects.size(), 5u, "PathErr should include 5 objects");
        NS_TEST_ASSERT_MSG_EQ(pathErrObjects.at(0).classNum, 1u, "PathErr SESSION class mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathErrObjects.at(1).classNum,
                              193u,
                              "PathErr private sessionId class mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathErrObjects.at(2).classNum, 6u, "PathErr ERROR_SPEC class mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathErrObjects.at(3).classNum,
                              11u,
                              "PathErr SENDER_TEMPLATE class mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathErrObjects.at(4).classNum, 12u, "PathErr SENDER_TSPEC class mismatch");

        RsvpHeader pathErrDecoded;
        const uint32_t pathErrConsumed = DeserializeHeader(pathErrBytes, pathErrDecoded);
        NS_TEST_ASSERT_MSG_EQ(pathErrConsumed,
                              pathErrBytes.size(),
                              "Deserializer should consume full PathErr");
        NS_TEST_ASSERT_MSG_EQ(pathErrDecoded.IsValid(), true, "Decoded PathErr should be valid");
        NS_TEST_ASSERT_MSG_EQ(pathErrDecoded.GetErrorCode(),
                              static_cast<uint8_t>(RsvpHeader::NO_PATH_INFORMATION),
                              "PathErr error code mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathErrDecoded.GetErrorFlags(), 0x01u, "PathErr error flags mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathErrDecoded.GetErrorNodeAddress(),
                              Ipv4Address("10.11.11.254"),
                              "PathErr error node mismatch");

        // Parse-error feedback mapping: unknown class -> PathErr(code=13)
        RsvpHeader parsePathErrHeader;
        parsePathErrHeader.SetMessageType(RsvpHeader::PATH_ERR);
        parsePathErrHeader.SetSessionId(601);
        parsePathErrHeader.SetSender(Ipv4Address("10.21.21.1"));
        parsePathErrHeader.SetReceiver(Ipv4Address("10.21.21.2"));
        parsePathErrHeader.SetRequestedBandwidth(700);
        parsePathErrHeader.SetErrorNodeAddress(Ipv4Address("10.21.21.254"));
        parsePathErrHeader.SetErrorCode(RsvpHeader::UNKNOWN_OBJECT_CLASS);
        parsePathErrHeader.SetErrorValue(static_cast<uint16_t>((2u << 8) | 1u));

        RsvpHeader parsePathErrDecoded;
        const auto parsePathErrBytes = SerializeHeader(parsePathErrHeader);
        const uint32_t parsePathErrConsumed = DeserializeHeader(parsePathErrBytes, parsePathErrDecoded);
        NS_TEST_ASSERT_MSG_EQ(parsePathErrConsumed,
                              parsePathErrBytes.size(),
                              "Deserializer should consume parse PathErr");
        NS_TEST_ASSERT_MSG_EQ(parsePathErrDecoded.IsValid(), true, "Parse PathErr should be valid");
        NS_TEST_ASSERT_MSG_EQ(parsePathErrDecoded.GetMessageType(),
                              static_cast<uint8_t>(RsvpHeader::PATH_ERR),
                              "Parse PathErr type mismatch");
        NS_TEST_ASSERT_MSG_EQ(parsePathErrDecoded.GetErrorCode(),
                              static_cast<uint8_t>(RsvpHeader::UNKNOWN_OBJECT_CLASS),
                              "Parse PathErr error code mismatch");
        NS_TEST_ASSERT_MSG_EQ(parsePathErrDecoded.GetErrorValue(),
                              static_cast<uint16_t>((2u << 8) | 1u),
                              "Parse PathErr error value mismatch");

        // Parse-error feedback mapping: known class unknown ctype -> ResvErr(code=14)
        RsvpHeader parseResvErrHeader;
        parseResvErrHeader.SetMessageType(RsvpHeader::RESV_ERR);
        parseResvErrHeader.SetSessionId(602);
        parseResvErrHeader.SetSender(Ipv4Address("10.22.22.1"));
        parseResvErrHeader.SetReceiver(Ipv4Address("10.22.22.2"));
        parseResvErrHeader.SetRequestedBandwidth(900);
        parseResvErrHeader.SetErrorNodeAddress(Ipv4Address("10.22.22.254"));
        parseResvErrHeader.SetErrorCode(RsvpHeader::UNKNOWN_OBJECT_CTYPE);
        parseResvErrHeader.SetErrorValue(static_cast<uint16_t>((1u << 8) | 99u));

        RsvpHeader parseResvErrDecoded;
        const auto parseResvErrBytes = SerializeHeader(parseResvErrHeader);
        const uint32_t parseResvErrConsumed = DeserializeHeader(parseResvErrBytes, parseResvErrDecoded);
        NS_TEST_ASSERT_MSG_EQ(parseResvErrConsumed,
                              parseResvErrBytes.size(),
                              "Deserializer should consume parse ResvErr");
        NS_TEST_ASSERT_MSG_EQ(parseResvErrDecoded.IsValid(), true, "Parse ResvErr should be valid");
        NS_TEST_ASSERT_MSG_EQ(parseResvErrDecoded.GetMessageType(),
                              static_cast<uint8_t>(RsvpHeader::RESV_ERR),
                              "Parse ResvErr type mismatch");
        NS_TEST_ASSERT_MSG_EQ(parseResvErrDecoded.GetErrorCode(),
                              static_cast<uint8_t>(RsvpHeader::UNKNOWN_OBJECT_CTYPE),
                              "Parse ResvErr error code mismatch");
        NS_TEST_ASSERT_MSG_EQ(parseResvErrDecoded.GetErrorValue(),
                              static_cast<uint16_t>((1u << 8) | 99u),
                              "Parse ResvErr error value mismatch");

        // PathTear
        RsvpHeader pathTear;
        pathTear.SetMessageType(RsvpHeader::PATH_TEAR);
        pathTear.SetSessionId(333);
        pathTear.SetSender(Ipv4Address("10.5.5.5"));
        pathTear.SetReceiver(Ipv4Address("10.6.6.6"));
        const auto pathTearBytes = SerializeHeader(pathTear);
        const auto pathTearObjects = ParseObjects(pathTearBytes);
        NS_TEST_ASSERT_MSG_EQ(pathTearObjects.size(), 4u, "PathTear should include 4 objects");
        NS_TEST_ASSERT_MSG_EQ(pathTearObjects.at(0).classNum, 1u, "PathTear SESSION class mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathTearObjects.at(1).classNum,
                              193u,
                              "PathTear private sessionId class mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathTearObjects.at(2).classNum, 3u, "PathTear RSVP_HOP class mismatch");
        NS_TEST_ASSERT_MSG_EQ(pathTearObjects.at(3).classNum,
                              11u,
                              "PathTear SENDER_TEMPLATE class mismatch");

        // ResvTear
        RsvpHeader resvTear;
        resvTear.SetMessageType(RsvpHeader::RESV_TEAR);
        resvTear.SetSessionId(444);
        resvTear.SetSender(Ipv4Address("10.7.7.7"));
        resvTear.SetReceiver(Ipv4Address("10.8.8.8"));
        const auto resvTearBytes = SerializeHeader(resvTear);
        const auto resvTearObjects = ParseObjects(resvTearBytes);
        NS_TEST_ASSERT_MSG_EQ(resvTearObjects.size(), 5u, "ResvTear should include 5 objects");
        NS_TEST_ASSERT_MSG_EQ(resvTearObjects.at(0).classNum, 1u, "ResvTear SESSION class mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvTearObjects.at(1).classNum,
                              193u,
                              "ResvTear private sessionId class mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvTearObjects.at(2).classNum, 3u, "ResvTear RSVP_HOP class mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvTearObjects.at(3).classNum, 8u, "ResvTear STYLE class mismatch");
        NS_TEST_ASSERT_MSG_EQ(resvTearObjects.at(4).classNum,
                              10u,
                              "ResvTear FILTER_SPEC class mismatch");
    }
};

TestCase*
CreateRsvpHeaderWireFormatTestCase()
{
    return new RsvpHeaderWireFormatTestCase();
}

class RsvpHeaderWireFormatMalformedTestCase : public TestCase
{
  public:
    RsvpHeaderWireFormatMalformedTestCase()
        : TestCase("rsvp header should reject malformed RFC2205-like messages")
    {
    }

  private:
    void DoRun() override
    {
        RsvpHeader path;
        path.SetMessageType(RsvpHeader::PATH);
        path.SetSessionId(123);
        path.SetSender(Ipv4Address("10.9.1.1"));
        path.SetReceiver(Ipv4Address("10.9.2.2"));
        path.SetRequestedBandwidth(1800);

        const auto valid = SerializeHeader(path);

        // 1) Unsupported version
        auto unsupportedVersion = valid;
        unsupportedVersion.at(0) = static_cast<uint8_t>((2u << 4) | 0u);
        {
            RsvpHeader decoded;
            const uint32_t consumed = DeserializeHeader(unsupportedVersion, decoded);
            NS_TEST_ASSERT_MSG_EQ(consumed, 0u, "unsupported version should be rejected");
            NS_TEST_ASSERT_MSG_EQ(decoded.IsValid(), false, "unsupported version should be invalid");
        }

        // 2) object length < 4
        auto invalidObjectLenSmall = valid;
        invalidObjectLenSmall.at(8) = 0;
        invalidObjectLenSmall.at(9) = 3;
        {
            RsvpHeader decoded;
            const uint32_t consumed = DeserializeHeader(invalidObjectLenSmall, decoded);
            NS_TEST_ASSERT_MSG_EQ(consumed, 0u, "object length <4 should be rejected");
            NS_TEST_ASSERT_MSG_EQ(decoded.IsValid(), false, "object length <4 should be invalid");
        }

        // 3) object length not multiple of 4
        auto invalidObjectLenAlign = valid;
        invalidObjectLenAlign.at(8) = 0;
        invalidObjectLenAlign.at(9) = 6;
        {
            RsvpHeader decoded;
            const uint32_t consumed = DeserializeHeader(invalidObjectLenAlign, decoded);
            NS_TEST_ASSERT_MSG_EQ(consumed, 0u, "unaligned object length should be rejected");
            NS_TEST_ASSERT_MSG_EQ(decoded.IsValid(), false, "unaligned object length should be invalid");
        }

        // 4) RSVP length too short
        auto invalidRsvpLength = valid;
        invalidRsvpLength.at(6) = 0;
        invalidRsvpLength.at(7) = 7;
        {
            RsvpHeader decoded;
            const uint32_t consumed = DeserializeHeader(invalidRsvpLength, decoded);
            NS_TEST_ASSERT_MSG_EQ(consumed, 0u, "too-short RSVP length should be rejected");
            NS_TEST_ASSERT_MSG_EQ(decoded.IsValid(), false, "too-short RSVP length should be invalid");
        }

        // 5) Missing required object: remove SENDER_TSPEC from PATH and fix total length.
        auto missingRequired = valid;
        const bool pathLongEnough = missingRequired.size() >= 8u;
        NS_TEST_ASSERT_MSG_EQ(pathLongEnough, true, "Valid PATH message should be longer than common header");
        missingRequired.resize(missingRequired.size() - 8u);
        const uint16_t shortenedLength = static_cast<uint16_t>(missingRequired.size());
        missingRequired.at(6) = static_cast<uint8_t>((shortenedLength >> 8) & 0xFF);
        missingRequired.at(7) = static_cast<uint8_t>(shortenedLength & 0xFF);
        {
            RsvpHeader decoded;
            const uint32_t consumed = DeserializeHeader(missingRequired, decoded);
            NS_TEST_ASSERT_MSG_EQ(consumed, 0u, "missing required object should be rejected");
            NS_TEST_ASSERT_MSG_EQ(decoded.IsValid(), false, "missing required object should be invalid");
        }

        // 5b) unknown class high bits 00: reject with Unknown object class.
        auto unknownClass00 = valid;
        {
            const uint16_t oldLen = ReadU16(unknownClass00, 6);
            unknownClass00.push_back(0);
            unknownClass00.push_back(8);
            unknownClass00.push_back(2u); // unknown class, high bits 00
            unknownClass00.push_back(99u);
            unknownClass00.push_back(0xDE);
            unknownClass00.push_back(0xAD);
            unknownClass00.push_back(0xBE);
            unknownClass00.push_back(0xEF);
            const uint16_t newLen = static_cast<uint16_t>(unknownClass00.size());
            NS_TEST_ASSERT_MSG_EQ(oldLen + 8u,
                                  newLen,
                                  "unknown class 00 object append should increase length");
            unknownClass00.at(6) = static_cast<uint8_t>((newLen >> 8) & 0xFF);
            unknownClass00.at(7) = static_cast<uint8_t>(newLen & 0xFF);
        }
        {
            RsvpHeader decoded;
            const uint32_t consumed = DeserializeHeader(unknownClass00, decoded);
            NS_TEST_ASSERT_MSG_EQ(consumed, 0u, "unknown class(00) should be rejected");
            NS_TEST_ASSERT_MSG_EQ(decoded.IsValid(), false, "unknown class(00) should be invalid");
            NS_TEST_ASSERT_MSG_EQ(decoded.GetParseError(),
                                  RsvpHeader::PARSE_UNKNOWN_CLASS_REJECTED,
                                  "unknown class(00) parse error mismatch");
            NS_TEST_ASSERT_MSG_EQ(decoded.GetParseErrorCode(),
                                  static_cast<uint8_t>(RsvpHeader::UNKNOWN_OBJECT_CLASS),
                                  "unknown class(00) parse error code mismatch");
            NS_TEST_ASSERT_MSG_EQ(decoded.GetParseErrorValue(),
                                  static_cast<uint16_t>((2u << 8) | 99u),
                                  "unknown class(00) parse error value mismatch");
        }

        // 5c) known class unknown C-Type: reject with Unknown object C-Type.
        auto knownClassUnknownCtype = valid;
        // SESSION object sits at offset 8 in PATH test packet.
        knownClassUnknownCtype.at(8 + 3) = 99u;
        {
            RsvpHeader decoded;
            const uint32_t consumed = DeserializeHeader(knownClassUnknownCtype, decoded);
            NS_TEST_ASSERT_MSG_EQ(consumed, 0u, "known class unknown C-Type should be rejected");
            NS_TEST_ASSERT_MSG_EQ(decoded.IsValid(), false, "known class unknown C-Type should be invalid");
            NS_TEST_ASSERT_MSG_EQ(decoded.GetParseError(),
                                  RsvpHeader::PARSE_UNKNOWN_CTYPE_REJECTED,
                                  "known class unknown C-Type parse error mismatch");
            NS_TEST_ASSERT_MSG_EQ(decoded.GetParseErrorCode(),
                                  static_cast<uint8_t>(RsvpHeader::UNKNOWN_OBJECT_CTYPE),
                                  "known class unknown C-Type error code mismatch");
            NS_TEST_ASSERT_MSG_EQ(decoded.GetParseErrorValue(),
                                  static_cast<uint16_t>((1u << 8) | 99u),
                                  "known class unknown C-Type error value mismatch");
        }

        // 6) malformed ERROR_SPEC length in ResvErr
        RsvpHeader resvErr;
        resvErr.SetMessageType(RsvpHeader::RESV_ERR);
        resvErr.SetSessionId(123);
        resvErr.SetSender(Ipv4Address("10.20.1.1"));
        resvErr.SetReceiver(Ipv4Address("10.20.2.2"));
        resvErr.SetRequestedBandwidth(1900);
        resvErr.SetErrorNodeAddress(Ipv4Address("10.20.9.9"));
        resvErr.SetErrorCode(RsvpHeader::ADMISSION_CONTROL_FAILURE);
        resvErr.SetErrorValue(RsvpHeader::ERROR_VALUE_REQUESTED_BANDWIDTH_UNAVAILABLE);

        auto resvErrBytes = SerializeHeader(resvErr);
        auto resvErrObjects = ParseObjects(resvErrBytes);
        const bool resvErrHasAtLeastThreeObjects = resvErrObjects.size() >= 3u;
        NS_TEST_ASSERT_MSG_EQ(resvErrHasAtLeastThreeObjects,
                              true,
                              "ResvErr should include ERROR_SPEC");
        const int resvErrErrorSpecIndex = FindObjectIndex(resvErrObjects, 6u);
        const bool hasErrorSpecObject = resvErrErrorSpecIndex >= 0;
        NS_TEST_ASSERT_MSG_EQ(hasErrorSpecObject, true, "ResvErr should contain ERROR_SPEC");
        const uint32_t errorSpecOffset =
            resvErrObjects.at(static_cast<uint32_t>(resvErrErrorSpecIndex)).offset;
        auto malformedErrorLen = resvErrBytes;
        malformedErrorLen.at(errorSpecOffset) = 0;
        malformedErrorLen.at(errorSpecOffset + 1) = 8;
        {
            RsvpHeader decoded;
            const uint32_t consumed = DeserializeHeader(malformedErrorLen, decoded);
            NS_TEST_ASSERT_MSG_EQ(consumed, 0u, "wrong ERROR_SPEC length should be rejected");
            NS_TEST_ASSERT_MSG_EQ(decoded.IsValid(), false, "wrong ERROR_SPEC length should be invalid");
        }

        // 7) missing ERROR_SPEC in ResvErr
        auto missingErrorSpec = resvErrBytes;
        const uint32_t errorOffset = errorSpecOffset;
        const uint16_t errorLength = resvErrObjects.at(static_cast<uint32_t>(resvErrErrorSpecIndex)).length;
        missingErrorSpec.erase(missingErrorSpec.begin() + errorOffset,
                               missingErrorSpec.begin() + errorOffset + errorLength);
        const uint16_t missingErrorLength = static_cast<uint16_t>(missingErrorSpec.size());
        missingErrorSpec.at(6) = static_cast<uint8_t>((missingErrorLength >> 8) & 0xFF);
        missingErrorSpec.at(7) = static_cast<uint8_t>(missingErrorLength & 0xFF);
        {
            RsvpHeader decoded;
            const uint32_t consumed = DeserializeHeader(missingErrorSpec, decoded);
            NS_TEST_ASSERT_MSG_EQ(consumed, 0u, "ResvErr missing ERROR_SPEC should be rejected");
            NS_TEST_ASSERT_MSG_EQ(decoded.IsValid(), false, "ResvErr missing ERROR_SPEC should be invalid");
        }

        // 8) unknown ERROR_SPEC C-Type in ResvErr
        auto unknownErrorSpecCType = resvErrBytes;
        unknownErrorSpecCType.at(errorOffset + 3) = 99;
        {
            RsvpHeader decoded;
            const uint32_t consumed = DeserializeHeader(unknownErrorSpecCType, decoded);
            NS_TEST_ASSERT_MSG_EQ(consumed, 0u, "unknown ERROR_SPEC C-Type should be rejected");
            NS_TEST_ASSERT_MSG_EQ(decoded.IsValid(), false, "unknown ERROR_SPEC C-Type should be invalid");
        }

        // 9) unknown ERROR_SPEC error code should round-trip without crashing.
        auto unknownErrorCode = resvErrBytes;
        unknownErrorCode.at(errorOffset + 9) = 200;
        {
            RsvpHeader decoded;
            const uint32_t consumed = DeserializeHeader(unknownErrorCode, decoded);
            NS_TEST_ASSERT_MSG_EQ(consumed,
                                  unknownErrorCode.size(),
                                  "unknown error code should still deserialize");
            NS_TEST_ASSERT_MSG_EQ(decoded.IsValid(), true, "unknown error code should remain valid");
            NS_TEST_ASSERT_MSG_EQ(decoded.GetErrorCode(), 200u, "unknown error code should round-trip");
        }

        // 9b) Class=193 with unknown C-Type should be rejected as known-class unknown-C-Type.
        auto privateSessionUnknownCtype = valid;
        auto privateSessionObjects = ParseObjects(privateSessionUnknownCtype);
        const int privateSessionIndex = FindObjectIndex(privateSessionObjects, 193u);
        const bool hasPrivateSession = privateSessionIndex >= 0;
        NS_TEST_ASSERT_MSG_EQ(hasPrivateSession, true, "PATH should contain private session object");
        const uint32_t privateSessionOffset =
            privateSessionObjects.at(static_cast<uint32_t>(privateSessionIndex)).offset;
        privateSessionUnknownCtype.at(privateSessionOffset + 3) = 99u;
        {
            RsvpHeader decoded;
            const uint32_t consumed = DeserializeHeader(privateSessionUnknownCtype, decoded);
            NS_TEST_ASSERT_MSG_EQ(consumed, 0u, "Class=193 unknown C-Type should be rejected");
            NS_TEST_ASSERT_MSG_EQ(decoded.IsValid(), false, "Class=193 unknown C-Type should be invalid");
            NS_TEST_ASSERT_MSG_EQ(decoded.GetParseError(),
                                  RsvpHeader::PARSE_UNKNOWN_CTYPE_REJECTED,
                                  "Class=193 unknown C-Type parse error mismatch");
            NS_TEST_ASSERT_MSG_EQ(decoded.GetParseErrorCode(),
                                  static_cast<uint8_t>(RsvpHeader::UNKNOWN_OBJECT_CTYPE),
                                  "Class=193 unknown C-Type error code mismatch");
            NS_TEST_ASSERT_MSG_EQ(decoded.GetParseErrorValue(),
                                  static_cast<uint16_t>((193u << 8) | 99u),
                                  "Class=193 unknown C-Type error value mismatch");
        }

        // 10) legacy fallback enabled: no private sessionId object, recover sessionId from SESSION.DstPort.
        RsvpHeader legacyPath;
        legacyPath.SetMessageType(RsvpHeader::PATH);
        legacyPath.SetSessionId(0x12345678u);
        legacyPath.SetDestinationPort(4567u);
        legacyPath.SetSender(Ipv4Address("10.30.1.1"));
        legacyPath.SetReceiver(Ipv4Address("10.30.2.2"));
        legacyPath.SetRequestedBandwidth(1500u);
        auto legacyBytes = SerializeHeader(legacyPath);
        auto legacyObjects = ParseObjects(legacyBytes);
        const int legacyPrivateSessionIndex = FindObjectIndex(legacyObjects, 193u);
        const bool hasLegacyPrivateSession = legacyPrivateSessionIndex >= 0;
        NS_TEST_ASSERT_MSG_EQ(hasLegacyPrivateSession,
                              true,
                              "Generated message should include private session object");
        const uint32_t privateOffset =
            legacyObjects.at(static_cast<uint32_t>(legacyPrivateSessionIndex)).offset;
        const uint16_t privateLength =
            legacyObjects.at(static_cast<uint32_t>(legacyPrivateSessionIndex)).length;
        legacyBytes.erase(legacyBytes.begin() + privateOffset,
                          legacyBytes.begin() + privateOffset + privateLength);
        const uint16_t legacyLength = static_cast<uint16_t>(legacyBytes.size());
        legacyBytes.at(6) = static_cast<uint8_t>((legacyLength >> 8) & 0xFF);
        legacyBytes.at(7) = static_cast<uint8_t>(legacyLength & 0xFF);

        {
            RsvpHeader decoded;
            decoded.SetUseLegacyDstPortSessionIdFallback(true);
            const uint32_t consumed = DeserializeHeader(legacyBytes, decoded);
            NS_TEST_ASSERT_MSG_EQ(consumed, legacyBytes.size(), "Legacy fallback message should deserialize");
            NS_TEST_ASSERT_MSG_EQ(decoded.IsValid(), true, "Legacy fallback message should remain valid");
            NS_TEST_ASSERT_MSG_EQ(decoded.GetDestinationPort(),
                                  4567u,
                                  "Legacy SESSION DstPort should be parsed");
            NS_TEST_ASSERT_MSG_EQ(decoded.GetSessionId(),
                                  4567u,
                                  "Legacy fallback should recover sessionId from DstPort");
        }

        // 11) legacy fallback disabled: do not recover sessionId from DstPort.
        {
            RsvpHeader decoded;
            decoded.SetUseLegacyDstPortSessionIdFallback(false);
            const uint32_t consumed = DeserializeHeader(legacyBytes, decoded);
            NS_TEST_ASSERT_MSG_EQ(consumed,
                                  legacyBytes.size(),
                                  "Legacy packet should deserialize even when fallback disabled");
            NS_TEST_ASSERT_MSG_EQ(decoded.IsValid(), true, "Legacy packet should remain valid");
            NS_TEST_ASSERT_MSG_EQ(decoded.GetDestinationPort(),
                                  4567u,
                                  "DstPort should still decode with fallback disabled");
            NS_TEST_ASSERT_MSG_EQ(decoded.GetSessionId(),
                                  0u,
                                  "SessionId should not be recovered from DstPort when fallback disabled");
        }
    }
};

TestCase*
CreateRsvpHeaderWireFormatMalformedTestCase()
{
    return new RsvpHeaderWireFormatMalformedTestCase();
}

} // namespace ns3
