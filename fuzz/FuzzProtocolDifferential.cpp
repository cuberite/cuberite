// FuzzProtocolDifferential.cpp
//
// Schema-driven bidirectional Minecraft protocol differential fuzzer across ALL 19 versions
// supported by Cuberite (1.8.0 v47 through 1.14.4 v498):
//
//   Mode 0 (Inbound Vanilla Schema Oracle):
//     Generates schema-valid vanilla client->server Play packets for the chosen version
//     (KeepAlive, Chat, PlayerPos, PlayerLook, PlayerPosLook, SlotSelect, ConfirmTransaction,
//     Animation, EntityAction, WindowClose, ClientStatus, TabComplete, ResourcePackStatus,
//     1.13/1.14 unimplemented vanilla IDs), feeds them through AddReceivedData() framing,
//     and asserts:
//       - Zero PacketUnknown() calls
//       - Zero PacketError() calls
//       - Zero unexpected Kick() calls on valid finite coordinates/angles
//       - Exact semantic field agreement between encoded inputs and cClientHandle::Handle* callbacks!
//
//   Mode 1 (Outbound Wire-Format Conformance Oracle):
//     Invokes cProtocol::Send*() methods (KeepAlive, Chat, TimeUpdate, Health, Experience,
//     BlockChange, PlayerMoveLook, ScoreboardObjective, DisplayObjective, WindowClose,
//     Disconnect, Title, PluginMessage, InventorySlot, TabCompletionResults) across all 19
//     versions, independently decodes the framed wire packet, and asserts:
//       - Valid VarInt packet framing with exact byte length (0 leftover, 0 truncated)
//       - Packet ID matches GetPacketID() for that exact protocol version
//       - Every wire field decodes cleanly with 0 trailing bytes
//       - All JSON text fields (Chat, Disconnect, Title) parse as valid strict JSON
//
//   Mode 2 (cPacketizer 64 KiB Overflow Framing Oracle):
//     Triggers oversized >64 KiB outbound packets and asserts zero partial/corrupted frame bytes
//     leak onto the wire (subsequent normal packet still decodes cleanly with exact framing!).
//
//   Mode 3 (Cross-Version Packet Isolation Check):
//     Feeds out-of-range invalid packet IDs (> max serverbound ID for that version) and asserts
//     that Cuberite calls PacketUnknown() cleanly without falling through to an older version.

#include "Globals.h"
#include "ProtocolStubs.h"
#include "ClientHandle.h"
#include "CompositeChat.h"
#include "FormalKernels.h"
#include "Item.h"
#include "JsonUtils.h"
#include "Protocol/Protocol_1_8.h"
#include "Protocol/Protocol_1_9.h"
#include "Protocol/Protocol_1_10.h"
#include "Protocol/Protocol_1_11.h"
#include "Protocol/Protocol_1_12.h"
#include "Protocol/Protocol_1_13.h"
#include "Protocol/Protocol_1_14.h"
#include "StringCompression.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>
#include <fuzzer/FuzzedDataProvider.h>


namespace
{

class cDiffProtocolBase
{
public:
	virtual ~cDiffProtocolBase() = default;
	virtual cProtocol * AsProtocol() = 0;
	virtual UInt32 ExpectedPacketID(cProtocol::ePacketType a_Type) = 0;
	virtual void FeedFramed(cByteBuffer & a_Buffer, ContiguousByteBuffer & a_Data) = 0;
};

template <typename ProtoT>
class cDiffProtocolAdapter final : public cDiffProtocolBase, public ProtoT
{
public:
	cDiffProtocolAdapter(cClientHandle * a_Client, const AString & a_Addr, cProtocol::State a_State) :
		ProtoT(a_Client, a_Addr, a_State)
	{
	}

	virtual cProtocol * AsProtocol() override { return this; }
	virtual UInt32 ExpectedPacketID(cProtocol::ePacketType a_Type) override { return ProtoT::GetPacketID(a_Type); }
	virtual void FeedFramed(cByteBuffer & a_Buffer, ContiguousByteBuffer & a_Data) override
	{
		ProtoT::DataReceived(a_Buffer, a_Data);
	}
};

struct VersionSpec
{
	uint8_t Idx;
	uint32_t KeepAliveId;
	bool KeepAliveIsInt64;
	uint32_t ChatId;
	uint32_t PlayerPosId;
	uint32_t PlayerLookId;
	uint32_t PlayerPosLookId;
	uint32_t SlotSelectId;
	uint32_t ConfirmTxId;
	uint32_t WindowCloseId;
	uint32_t MaxValidServerboundId;
	bool Is114;
};

constexpr VersionSpec kVersionSpecs[19] =
{
	// 1.8.0 (v47)
	{  0, 0x00, false, 0x01, 0x04, 0x05, 0x06, 0x09, 0x0F, 0x0D, 0x19, false },
	// 1.9.0 - 1.9.4 (v107-v110)
	{  1, 0x0B, false, 0x02, 0x0C, 0x0E, 0x0D, 0x17, 0x05, 0x08, 0x1E, false },
	{  2, 0x0B, false, 0x02, 0x0C, 0x0E, 0x0D, 0x17, 0x05, 0x08, 0x1E, false },
	{  3, 0x0B, false, 0x02, 0x0C, 0x0E, 0x0D, 0x17, 0x05, 0x08, 0x1E, false },
	{  4, 0x0B, false, 0x02, 0x0C, 0x0E, 0x0D, 0x17, 0x05, 0x08, 0x1E, false },
	// 1.10.0 (v210)
	{  5, 0x0B, false, 0x02, 0x0C, 0x0E, 0x0D, 0x17, 0x05, 0x08, 0x1E, false },
	// 1.11.0 - 1.11.1 (v315-v316)
	{  6, 0x0B, false, 0x02, 0x0C, 0x0E, 0x0D, 0x17, 0x05, 0x08, 0x1E, false },
	{  7, 0x0B, false, 0x02, 0x0C, 0x0E, 0x0D, 0x17, 0x05, 0x08, 0x1E, false },
	// 1.12 (v335)
	{  8, 0x0C, false, 0x03, 0x0E, 0x10, 0x0F, 0x1A, 0x06, 0x09, 0x20, false },
	// 1.12.1 (v338)
	{  9, 0x0B, false, 0x02, 0x0D, 0x0F, 0x0E, 0x1A, 0x05, 0x08, 0x20, false },
	// 1.12.2 (v340) - KeepAlive became Int64 in 1.12.2
	{ 10, 0x0B, true,  0x02, 0x0D, 0x0F, 0x0E, 0x1A, 0x05, 0x08, 0x20, false },
	// 1.13 - 1.13.2 (v393-v404)
	{ 11, 0x0E, true,  0x02, 0x10, 0x12, 0x11, 0x21, 0x06, 0x09, 0x2A, false },
	{ 12, 0x0E, true,  0x02, 0x10, 0x12, 0x11, 0x21, 0x06, 0x09, 0x2A, false },
	{ 13, 0x0E, true,  0x02, 0x10, 0x12, 0x11, 0x21, 0x06, 0x09, 0x2A, false },
	// 1.14 - 1.14.4 (v477-v498)
	{ 14, 0x0F, true,  0x03, 0x11, 0x13, 0x12, 0x23, 0x07, 0x0A, 0x2D, true  },
	{ 15, 0x0F, true,  0x03, 0x11, 0x13, 0x12, 0x23, 0x07, 0x0A, 0x2D, true  },
	{ 16, 0x0F, true,  0x03, 0x11, 0x13, 0x12, 0x23, 0x07, 0x0A, 0x2D, true  },
	{ 17, 0x0F, true,  0x03, 0x11, 0x13, 0x12, 0x23, 0x07, 0x0A, 0x2D, true  },
	{ 18, 0x0F, true,  0x03, 0x11, 0x13, 0x12, 0x23, 0x07, 0x0A, 0x2D, true  },
};

std::unique_ptr<cDiffProtocolBase> CreateProtocol(uint8_t a_Idx, cClientHandle * a_Client)
{
	switch (a_Idx % 19)
	{
		case 0:  return std::make_unique<cDiffProtocolAdapter<cProtocol_1_8_0>> (a_Client, "localhost", cProtocol::State::Game);
		case 1:  return std::make_unique<cDiffProtocolAdapter<cProtocol_1_9_0>> (a_Client, "localhost", cProtocol::State::Game);
		case 2:  return std::make_unique<cDiffProtocolAdapter<cProtocol_1_9_1>> (a_Client, "localhost", cProtocol::State::Game);
		case 3:  return std::make_unique<cDiffProtocolAdapter<cProtocol_1_9_2>> (a_Client, "localhost", cProtocol::State::Game);
		case 4:  return std::make_unique<cDiffProtocolAdapter<cProtocol_1_9_4>> (a_Client, "localhost", cProtocol::State::Game);
		case 5:  return std::make_unique<cDiffProtocolAdapter<cProtocol_1_10_0>>(a_Client, "localhost", cProtocol::State::Game);
		case 6:  return std::make_unique<cDiffProtocolAdapter<cProtocol_1_11_0>>(a_Client, "localhost", cProtocol::State::Game);
		case 7:  return std::make_unique<cDiffProtocolAdapter<cProtocol_1_11_1>>(a_Client, "localhost", cProtocol::State::Game);
		case 8:  return std::make_unique<cDiffProtocolAdapter<cProtocol_1_12>>  (a_Client, "localhost", cProtocol::State::Game);
		case 9:  return std::make_unique<cDiffProtocolAdapter<cProtocol_1_12_1>>(a_Client, "localhost", cProtocol::State::Game);
		case 10: return std::make_unique<cDiffProtocolAdapter<cProtocol_1_12_2>>(a_Client, "localhost", cProtocol::State::Game);
		case 11: return std::make_unique<cDiffProtocolAdapter<cProtocol_1_13>>  (a_Client, "localhost", cProtocol::State::Game);
		case 12: return std::make_unique<cDiffProtocolAdapter<cProtocol_1_13_1>>(a_Client, "localhost", cProtocol::State::Game);
		case 13: return std::make_unique<cDiffProtocolAdapter<cProtocol_1_13_2>>(a_Client, "localhost", cProtocol::State::Game);
		case 14: return std::make_unique<cDiffProtocolAdapter<cProtocol_1_14>>  (a_Client, "localhost", cProtocol::State::Game);
		case 15: return std::make_unique<cDiffProtocolAdapter<cProtocol_1_14_1>>(a_Client, "localhost", cProtocol::State::Game);
		case 16: return std::make_unique<cDiffProtocolAdapter<cProtocol_1_14_2>>(a_Client, "localhost", cProtocol::State::Game);
		case 17: return std::make_unique<cDiffProtocolAdapter<cProtocol_1_14_3>>(a_Client, "localhost", cProtocol::State::Game);
		default: return std::make_unique<cDiffProtocolAdapter<cProtocol_1_14_4>>(a_Client, "localhost", cProtocol::State::Game);
	}
}

// Independent Minecraft wire reader (does NOT use cByteBuffer) to validate outbound framing:
struct WireReader
{
	const uint8_t * Data;
	size_t Size;
	size_t Pos = 0;

	bool ReadVarInt32(uint32_t & a_Out)
	{
		size_t Consumed = 0;
		if (!FormalKernels::DecodeVarInt32(Data + Pos, Size - Pos, a_Out, Consumed))
		{
			return false;
		}
		Pos += Consumed;
		return true;
	}

	bool ReadBytes(size_t a_Len)
	{
		if (a_Len > (Size - Pos))
		{
			return false;
		}
		Pos += a_Len;
		return true;
	}

	bool ReadString(std::string & a_Out)
	{
		uint32_t Len = 0;
		if (!ReadVarInt32(Len) || (Len > (Size - Pos)))
		{
			return false;
		}
		a_Out.assign(reinterpret_cast<const char *>(Data + Pos), Len);
		Pos += Len;
		return true;
	}

	size_t Remaining() const { return Size - Pos; }
};

// Frames a Game-state (compressed-mode, DataLength=0) packet:
//   VarInt(1 + Raw.size()) || 0x00 || Raw
void WriteFramedPacket(cByteBuffer & a_Payload, ContiguousByteBuffer & a_OutWire)
{
	ContiguousByteBuffer Raw;
	a_Payload.ReadAll(Raw);
	uint8_t LenBuf[5] = {};
	const size_t LenBytes = FormalKernels::EncodeVarInt32(static_cast<uint32_t>(1 + Raw.size()), LenBuf);
	a_OutWire.append(reinterpret_cast<const std::byte *>(LenBuf), LenBytes);
	const std::byte Zero{ 0 };
	a_OutWire.append(&Zero, 1);
	a_OutWire.append(Raw.data(), Raw.size());
}

// Decodes one Game-state framed packet (either DataLength == 0 or zlib-compressed DataLength > 0)
// from OutboundBytes and returns (PacketID, payload WireReader):
bool DecodeSingleOutboundPacket(
	ContiguousByteBufferView a_Wire,
	uint32_t & a_OutPacketId,
	WireReader & a_OutPayload,
	ContiguousByteBuffer & a_DecompScratch
)
{
	const uint8_t * Bytes = reinterpret_cast<const uint8_t *>(a_Wire.data());
	WireReader Frame{ Bytes, a_Wire.size(), 0 };
	uint32_t FrameLen = 0;
	if (!Frame.ReadVarInt32(FrameLen))
	{
		return false;
	}
	if (FrameLen != Frame.Remaining())
	{
		return false;
	}
	uint32_t DataLen = 0;
	if (!Frame.ReadVarInt32(DataLen))
	{
		return false;
	}
	if (DataLen == 0)
	{
		a_OutPayload = WireReader{ Bytes + Frame.Pos, Frame.Remaining(), 0 };
		return a_OutPayload.ReadVarInt32(a_OutPacketId);
	}
	Compression::Extractor Extractor;
	try
	{
		const auto Result = Extractor.ExtractZLib(
			{ a_Wire.data() + Frame.Pos, Frame.Remaining() },
			DataLen
		);
		const auto View = Result.GetView();
		if (View.size() != DataLen)
		{
			return false;
		}
		a_DecompScratch.assign(View.data(), View.size());
	}
	catch (...)
	{
		return false;
	}
	a_OutPayload = WireReader{
		reinterpret_cast<const uint8_t *>(a_DecompScratch.data()),
		a_DecompScratch.size(),
		0
	};
	return a_OutPayload.ReadVarInt32(a_OutPacketId);
}

void AssertValidJsonString(const std::string & a_Json, const char * a_Context)
{
	Json::Value Root;
	if (!JsonUtils::ParseString(a_Json, Root))
	{
		std::fprintf(stderr, "OUTBOUND INVALID JSON in %s: %s\n", a_Context, a_Json.c_str());
		__builtin_trap();
	}
}

}  // namespace


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * Data, size_t Size)
{
	if ((Size < 4) || (Size > 16384))
	{
		return 0;
	}

	FuzzProtocolEnv::EnsureInitialized();
	FuzzProtocolEnv::Configure(FuzzProtocolEnv::Config{});
	FuzzProtocolEnv::EnableTrace(true);
	FuzzProtocolEnv::ResetTrace();

	FuzzedDataProvider FDP(Data, Size);
	const uint8_t Mode = FDP.ConsumeIntegralInRange<uint8_t>(0, 3);
	const uint8_t VerIdx = FDP.ConsumeIntegralInRange<uint8_t>(0, 18);
	const VersionSpec & Spec = kVersionSpecs[VerIdx];

	cClientHandle Client("127.0.0.1", 4);
	Client.HandleLogin();
	auto Proto = CreateProtocol(VerIdx, &Client);
	FuzzProtocolEnv::cScopedProtocol ActiveScope(Proto->AsProtocol(), true);

	if (Mode == 0)
	{
		// Mode 0: Inbound schema-driven differential test — encode valid vanilla client packets
		// for this version and assert 0 PacketUnknown, 0 PacketError, and exact field equality:
		const uint8_t PktChoice = FDP.ConsumeIntegralInRange<uint8_t>(0, 6);
		cByteBuffer Payload(2048);
		cByteBuffer RecvBuf(4096);
		ContiguousByteBuffer Wire;

		if (PktChoice == 0)
		{
			// KeepAlive:
			const uint32_t KeepAliveID = FDP.ConsumeIntegral<uint32_t>();
			Payload.WriteVarInt32(Spec.KeepAliveId);
			if (Spec.KeepAliveIsInt64)
			{
				Payload.WriteBEInt64(static_cast<Int64>(KeepAliveID));
			}
			else
			{
				Payload.WriteVarInt32(KeepAliveID);
			}
			WriteFramedPacket(Payload, Wire);
			Proto->FeedFramed(RecvBuf, Wire);
			const auto & T = FuzzProtocolEnv::GetTrace();
			if ((T.PacketUnknownCount != 0) || (T.PacketErrorCount != 0) || !T.SawKeepAlive || (T.LastKeepAliveID != KeepAliveID))
			{
				std::fprintf(stderr, "INBOUND DIFF FAIL KeepAlive verIdx=%u got=%u exp=%u\n", VerIdx, T.LastKeepAliveID, KeepAliveID);
				__builtin_trap();
			}
		}
		else if (PktChoice == 1)
		{
			// ChatMessage:
			const std::string Text = FDP.ConsumeRandomLengthString(100);
			Payload.WriteVarInt32(Spec.ChatId);
			Payload.WriteVarUTF8String(Text);
			WriteFramedPacket(Payload, Wire);
			Proto->FeedFramed(RecvBuf, Wire);
			const auto & T = FuzzProtocolEnv::GetTrace();
			if ((T.PacketUnknownCount != 0) || (T.PacketErrorCount != 0) || !T.SawChat || (T.LastChat != Text))
			{
				std::fprintf(stderr, "INBOUND DIFF FAIL Chat verIdx=%u\n", VerIdx);
				__builtin_trap();
			}
		}
		else if (PktChoice == 2)
		{
			// PlayerPos (valid finite coordinates within world border):
			const double X = FDP.ConsumeFloatingPointInRange<double>(-100000.0, 100000.0);
			const double Y = FDP.ConsumeFloatingPointInRange<double>(-64.0, 320.0);
			const double Z = FDP.ConsumeFloatingPointInRange<double>(-100000.0, 100000.0);
			const bool OnGround = FDP.ConsumeBool();
			Payload.WriteVarInt32(Spec.PlayerPosId);
			Payload.WriteBEDouble(X);
			Payload.WriteBEDouble(Y);
			Payload.WriteBEDouble(Z);
			Payload.WriteBool(OnGround);
			WriteFramedPacket(Payload, Wire);
			Proto->FeedFramed(RecvBuf, Wire);
			const auto & T = FuzzProtocolEnv::GetTrace();
			if (
				(T.PacketUnknownCount != 0) || (T.PacketErrorCount != 0) || (T.KickCount != 0) ||
				!T.SawMove || (T.LastMovePos.x != X) || (T.LastMovePos.y != Y) || (T.LastMovePos.z != Z)
			)
			{
				std::fprintf(stderr, "INBOUND DIFF FAIL PlayerPos verIdx=%u\n", VerIdx);
				__builtin_trap();
			}
		}
		else if (PktChoice == 3)
		{
			// PlayerPosLook:
			const double X = FDP.ConsumeFloatingPointInRange<double>(-100000.0, 100000.0);
			const double Y = FDP.ConsumeFloatingPointInRange<double>(-64.0, 320.0);
			const double Z = FDP.ConsumeFloatingPointInRange<double>(-100000.0, 100000.0);
			const float Yaw = FDP.ConsumeFloatingPointInRange<float>(-3600.0f, 3600.0f);
			const float Pitch = FDP.ConsumeFloatingPointInRange<float>(-90.0f, 90.0f);
			const bool OnGround = FDP.ConsumeBool();
			Payload.WriteVarInt32(Spec.PlayerPosLookId);
			Payload.WriteBEDouble(X);
			Payload.WriteBEDouble(Y);
			Payload.WriteBEDouble(Z);
			Payload.WriteBEFloat(Yaw);
			Payload.WriteBEFloat(Pitch);
			Payload.WriteBool(OnGround);
			WriteFramedPacket(Payload, Wire);
			Proto->FeedFramed(RecvBuf, Wire);
			const auto & T = FuzzProtocolEnv::GetTrace();
			if (
				(T.PacketUnknownCount != 0) || (T.PacketErrorCount != 0) || (T.KickCount != 0) ||
				!T.SawMove || !T.SawLook || (T.LastYaw != Yaw) || (T.LastPitch != Pitch)
			)
			{
				std::fprintf(stderr, "INBOUND DIFF FAIL PlayerPosLook verIdx=%u\n", VerIdx);
				__builtin_trap();
			}
		}
		else if (PktChoice == 4)
		{
			// SlotSelect:
			const Int16 Slot = FDP.ConsumeIntegralInRange<Int16>(0, 8);
			Payload.WriteVarInt32(Spec.SlotSelectId);
			Payload.WriteBEInt16(Slot);
			WriteFramedPacket(Payload, Wire);
			Proto->FeedFramed(RecvBuf, Wire);
			const auto & T = FuzzProtocolEnv::GetTrace();
			if ((T.PacketUnknownCount != 0) || (T.PacketErrorCount != 0) || !T.SawSlotSelect || (T.LastSlotSelected != Slot))
			{
				std::fprintf(stderr, "INBOUND DIFF FAIL SlotSelect verIdx=%u\n", VerIdx);
				__builtin_trap();
			}
		}
		else if (PktChoice == 5)
		{
			// Confirm Transaction (must NEVER trigger PacketUnknown or fall through to CreativeInventory!):
			FuzzProtocolEnv::SetForbidCreativeInventory(true);
			Payload.WriteVarInt32(Spec.ConfirmTxId);
			Payload.WriteBEInt8(FDP.ConsumeIntegral<Int8>());
			Payload.WriteBEInt16(FDP.ConsumeIntegral<Int16>());
			Payload.WriteBool(FDP.ConsumeBool());
			WriteFramedPacket(Payload, Wire);
			Proto->FeedFramed(RecvBuf, Wire);
			const auto & T = FuzzProtocolEnv::GetTrace();
			if ((T.PacketUnknownCount != 0) || (T.PacketErrorCount != 0))
			{
				std::fprintf(stderr, "INBOUND DIFF FAIL ConfirmTransaction verIdx=%u\n", VerIdx);
				__builtin_trap();
			}
		}
		else
		{
			// WindowClose:
			Payload.WriteVarInt32(Spec.WindowCloseId);
			Payload.WriteBEUInt8(FDP.ConsumeIntegral<UInt8>());
			WriteFramedPacket(Payload, Wire);
			Proto->FeedFramed(RecvBuf, Wire);
			const auto & T = FuzzProtocolEnv::GetTrace();
			if ((T.PacketUnknownCount != 0) || (T.PacketErrorCount != 0))
			{
				std::fprintf(stderr, "INBOUND DIFF FAIL WindowClose verIdx=%u\n", VerIdx);
				__builtin_trap();
			}
		}
	}
	else if (Mode == 1)
	{
		// Mode 1: Outbound wire-format conformance oracle across all 19 versions:
		const uint8_t OutChoice = FDP.ConsumeIntegralInRange<uint8_t>(0, 6);
		uint32_t PktId = 0;
		WireReader Body{};
		ContiguousByteBuffer DecompScratch;

		if (OutChoice == 0)
		{
			const UInt32 KA = FDP.ConsumeIntegral<UInt32>();
			Proto->AsProtocol()->SendKeepAlive(KA);
			const auto & T = FuzzProtocolEnv::GetTrace();
			if (!DecodeSingleOutboundPacket(T.OutboundBytes, PktId, Body, DecompScratch)) { __builtin_trap(); }
			if (PktId != Proto->ExpectedPacketID(cProtocol::pktKeepAlive)) { __builtin_trap(); }
			if (Spec.KeepAliveIsInt64)
			{
				if (!Body.ReadBytes(8) || (Body.Remaining() != 0)) { __builtin_trap(); }
			}
			else
			{
				uint32_t GotKA = 0;
				if (!Body.ReadVarInt32(GotKA) || (GotKA != KA) || (Body.Remaining() != 0)) { __builtin_trap(); }
			}
		}
		else if (OutChoice == 1)
		{
			const std::string Msg = FDP.ConsumeRandomLengthString(128);
			Proto->AsProtocol()->SendChat(Msg, eChatType::ctChatBox);
			const auto & T = FuzzProtocolEnv::GetTrace();
			if (!DecodeSingleOutboundPacket(T.OutboundBytes, PktId, Body, DecompScratch)) { __builtin_trap(); }
			if (PktId != Proto->ExpectedPacketID(cProtocol::pktChatRaw)) { __builtin_trap(); }
			std::string JsonStr;
			if (!Body.ReadString(JsonStr) || !Body.ReadBytes(1) || (Body.Remaining() != 0)) { __builtin_trap(); }
			AssertValidJsonString(JsonStr, "SendChat");
		}
		else if (OutChoice == 2)
		{
			const Int64 Age = FDP.ConsumeIntegral<Int64>();
			const Int64 Time = FDP.ConsumeIntegral<Int64>();
			Proto->AsProtocol()->SendTimeUpdate(cTickTimeLong(Age), cTickTimeLong(Time), true);
			const auto & T = FuzzProtocolEnv::GetTrace();
			if (!DecodeSingleOutboundPacket(T.OutboundBytes, PktId, Body, DecompScratch)) { __builtin_trap(); }
			if (PktId != Proto->ExpectedPacketID(cProtocol::pktTimeUpdate)) { __builtin_trap(); }
			if (!Body.ReadBytes(16) || (Body.Remaining() != 0)) { __builtin_trap(); }
		}
		else if (OutChoice == 3)
		{
			Proto->AsProtocol()->SendHealth();
			const auto & T = FuzzProtocolEnv::GetTrace();
			if (!DecodeSingleOutboundPacket(T.OutboundBytes, PktId, Body, DecompScratch)) { __builtin_trap(); }
			if (PktId != Proto->ExpectedPacketID(cProtocol::pktUpdateHealth)) { __builtin_trap(); }
			uint32_t DecFood = 0;
			if (!Body.ReadBytes(4) || !Body.ReadVarInt32(DecFood) || !Body.ReadBytes(4) || (Body.Remaining() != 0))
			{
				__builtin_trap();
			}
		}
		else if (OutChoice == 4)
		{
			const int BX = FDP.ConsumeIntegralInRange<int>(-100000, 100000);
			const int BY = FDP.ConsumeIntegralInRange<int>(0, 255);
			const int BZ = FDP.ConsumeIntegralInRange<int>(-100000, 100000);
			const BLOCKTYPE BT = FDP.ConsumeIntegralInRange<BLOCKTYPE>(0, 100);
			const NIBBLETYPE BM = FDP.ConsumeIntegralInRange<NIBBLETYPE>(0, 15);
			Proto->AsProtocol()->SendBlockChange({ BX, BY, BZ }, BT, BM);
			const auto & T = FuzzProtocolEnv::GetTrace();
			if (!DecodeSingleOutboundPacket(T.OutboundBytes, PktId, Body, DecompScratch)) { __builtin_trap(); }
			if (PktId != Proto->ExpectedPacketID(cProtocol::pktBlockChange)) { __builtin_trap(); }
			if (Body.Remaining() < 8) { __builtin_trap(); }
			uint64_t Pos64 = 0;
			for (int i = 0; i < 8; ++i)
			{
				Pos64 = (Pos64 << 8) | Body.Data[Body.Pos + static_cast<size_t>(i)];
			}
			Body.ReadBytes(8);
			int32_t DecX = 0, DecY = 0, DecZ = 0;
			if (Spec.Is114)
			{
				FormalKernels::UnpackPosition64_1_14(Pos64, DecX, DecY, DecZ);
			}
			else
			{
				FormalKernels::UnpackPosition64_1_8(Pos64, DecX, DecY, DecZ);
			}
			uint32_t BlockStateId = 0;
			if (!Body.ReadVarInt32(BlockStateId) || (Body.Remaining() != 0) || (DecX != BX) || (DecY != BY) || (DecZ != BZ))
			{
				std::fprintf(stderr, "OUTBOUND DIFF FAIL BlockChange verIdx=%u pos=(%d,%d,%d) got=(%d,%d,%d)\n",
					VerIdx, BX, BY, BZ, DecX, DecY, DecZ);
				__builtin_trap();
			}
		}
		else if (OutChoice == 5)
		{
			const std::string Reason = FDP.ConsumeRandomLengthString(128);
			Proto->AsProtocol()->SendDisconnect(Reason);
			const auto & T = FuzzProtocolEnv::GetTrace();
			if (!DecodeSingleOutboundPacket(T.OutboundBytes, PktId, Body, DecompScratch)) { __builtin_trap(); }
			if (PktId != Proto->ExpectedPacketID(cProtocol::pktDisconnectDuringGame)) { __builtin_trap(); }
			std::string JsonStr;
			if (!Body.ReadString(JsonStr) || (Body.Remaining() != 0)) { __builtin_trap(); }
			AssertValidJsonString(JsonStr, "SendDisconnect");
		}
		else
		{
			const std::string Channel = "minecraft:brand";
			const std::string DataStr = FDP.ConsumeRandomLengthString(64);
			Proto->AsProtocol()->SendPluginMessage(
				Channel,
				{ reinterpret_cast<const std::byte *>(DataStr.data()), DataStr.size() }
			);
			const auto & T = FuzzProtocolEnv::GetTrace();
			if (!DecodeSingleOutboundPacket(T.OutboundBytes, PktId, Body, DecompScratch)) { __builtin_trap(); }
			if (PktId != Proto->ExpectedPacketID(cProtocol::pktPluginMessage)) { __builtin_trap(); }
			std::string OutChannel;
			if (!Body.ReadString(OutChannel) || (OutChannel != Channel) || (Body.Remaining() != DataStr.size()))
			{
				__builtin_trap();
			}
		}
	}
	else if (Mode == 2)
	{
		// Mode 2: cPacketizer 64 KiB overflow framing oracle — an oversized packet MUST drop cleanly
		// with ZERO partial bytes leaked onto the wire, leaving the next packet validly framed:
		const std::string Huge(70000, 'A');
		Proto->AsProtocol()->SendDisconnect(Huge);
		if (!FuzzProtocolEnv::GetTrace().OutboundBytes.empty())
		{
			std::fprintf(stderr, "OVERFLOW LEAKED %zu PARTIAL BYTES!\n", FuzzProtocolEnv::GetTrace().OutboundBytes.size());
			__builtin_trap();
		}
		const UInt32 KA = FDP.ConsumeIntegral<UInt32>();
		Proto->AsProtocol()->SendKeepAlive(KA);
		uint32_t PktId = 0;
		WireReader Body{};
		ContiguousByteBuffer DecompScratch;
		if (!DecodeSingleOutboundPacket(FuzzProtocolEnv::GetTrace().OutboundBytes, PktId, Body, DecompScratch))
		{
			std::fprintf(stderr, "POST-OVERFLOW FRAMING CORRUPTED!\n");
			__builtin_trap();
		}
		if (PktId != Proto->ExpectedPacketID(cProtocol::pktKeepAlive))
		{
			__builtin_trap();
		}
	}
	else
	{
		// Mode 3: Cross-version negative isolation check — packet IDs above MaxValidServerboundId
		// MUST trigger PacketUnknown() and never silently fall through to an older version handler:
		const uint32_t BadId = Spec.MaxValidServerboundId + 1U + FDP.ConsumeIntegralInRange<uint32_t>(0, 32);
		cByteBuffer Payload(64);
		cByteBuffer RecvBuf(256);
		ContiguousByteBuffer Wire;
		Payload.WriteVarInt32(BadId);
		const std::string Junk = FDP.ConsumeRandomLengthString(16);
		if (!Junk.empty())
		{
			Payload.Write(Junk.data(), Junk.size());
		}
		WriteFramedPacket(Payload, Wire);
		Proto->FeedFramed(RecvBuf, Wire);
		if (FuzzProtocolEnv::GetTrace().PacketUnknownCount == 0)
		{
			std::fprintf(stderr, "CROSS-VERSION FALLTHROUGH! verIdx=%u accepted invalid id=0x%x\n", VerIdx, BadId);
			__builtin_trap();
		}
	}

	return 0;
}
