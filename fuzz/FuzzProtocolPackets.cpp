// FuzzProtocolPackets.cpp
//
// Structure-aware libFuzzer target for Cuberite's concrete protocol implementations
// (cProtocol_1_8_0 through cProtocol_1_14_4), outbound cPacketizer serialization,
// and ForgeHandshake.
//
// Supports three fuzzing modes chosen by the fuzzer:
//   Mode 0 (Framing & Decompression): Feeds raw/framed/compressed byte chunks through
//           DataReceived() / AddReceivedData() in Status, Login, or Game state.
//   Mode 1 (Direct Packet Dispatch): Directly feeds (PacketID, payload) frames into
//           HandlePacket(cByteBuffer &, UInt32), including large payloads and 1.8
//           Confirm Transaction (0x0f) fall-through detection (GH #3119) and
//           inbound->outbound cPacketizer round-trips (GH #5640, #4337, #4039).
//   Mode 2 (Outbound cPacketizer & JSON): Directly exercises SendPluginMessage,
//           SendChat, SendUpdateSign, SendTabCompletionResults, SendInventorySlot,
//           SendDisconnect, and StatusRequest with large/edge-case strings, plus
//           validates 1.13+ JSON chat output.

#include "Globals.h"
#include "ProtocolStubs.h"
#include "ClientHandle.h"
#include "CompositeChat.h"
#include "Item.h"
#include "StringCompression.h"
#include "Protocol/Protocol_1_8.h"
#include "Protocol/Protocol_1_9.h"
#include "Protocol/Protocol_1_10.h"
#include "Protocol/Protocol_1_11.h"
#include "Protocol/Protocol_1_12.h"
#include "Protocol/Protocol_1_13.h"
#include "Protocol/Protocol_1_14.h"
#include "json/json.h"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <fuzzer/FuzzedDataProvider.h>


namespace
{

class cFuzzProtocolInterface
{
public:
	virtual ~cFuzzProtocolInterface() = default;
	virtual cProtocol * AsProtocol() = 0;
	virtual void FeedStream(cByteBuffer & a_Buffer, ContiguousByteBuffer & a_Data) = 0;
	virtual bool DispatchPacket(cByteBuffer & a_Buffer, UInt32 a_PacketType) = 0;
};

template <typename ProtoT>
class cFuzzProtocolAdapter final : public cFuzzProtocolInterface, public ProtoT
{
public:
	cFuzzProtocolAdapter(cClientHandle * a_Client, const AString & a_ServerAddress, cProtocol::State a_State) :
		ProtoT(a_Client, a_ServerAddress, a_State)
	{
	}

	virtual cProtocol * AsProtocol() override
	{
		return this;
	}

	virtual void FeedStream(cByteBuffer & a_Buffer, ContiguousByteBuffer & a_Data) override
	{
		ProtoT::DataReceived(a_Buffer, a_Data);
	}

	virtual bool DispatchPacket(cByteBuffer & a_Buffer, UInt32 a_PacketType) override
	{
		return ProtoT::HandlePacket(a_Buffer, a_PacketType);
	}
};

std::unique_ptr<cFuzzProtocolInterface> CreateProtocol(
	uint8_t a_VersionIdx,
	cClientHandle * a_Client,
	const AString & a_ServerAddress,
	cProtocol::State a_State
)
{
	switch (a_VersionIdx % 19)
	{
		case 0:  return std::make_unique<cFuzzProtocolAdapter<cProtocol_1_8_0>> (a_Client, a_ServerAddress, a_State);
		case 1:  return std::make_unique<cFuzzProtocolAdapter<cProtocol_1_9_0>> (a_Client, a_ServerAddress, a_State);
		case 2:  return std::make_unique<cFuzzProtocolAdapter<cProtocol_1_9_1>> (a_Client, a_ServerAddress, a_State);
		case 3:  return std::make_unique<cFuzzProtocolAdapter<cProtocol_1_9_2>> (a_Client, a_ServerAddress, a_State);
		case 4:  return std::make_unique<cFuzzProtocolAdapter<cProtocol_1_9_4>> (a_Client, a_ServerAddress, a_State);
		case 5:  return std::make_unique<cFuzzProtocolAdapter<cProtocol_1_10_0>>(a_Client, a_ServerAddress, a_State);
		case 6:  return std::make_unique<cFuzzProtocolAdapter<cProtocol_1_11_0>>(a_Client, a_ServerAddress, a_State);
		case 7:  return std::make_unique<cFuzzProtocolAdapter<cProtocol_1_11_1>>(a_Client, a_ServerAddress, a_State);
		case 8:  return std::make_unique<cFuzzProtocolAdapter<cProtocol_1_12>>  (a_Client, a_ServerAddress, a_State);
		case 9:  return std::make_unique<cFuzzProtocolAdapter<cProtocol_1_12_1>>(a_Client, a_ServerAddress, a_State);
		case 10: return std::make_unique<cFuzzProtocolAdapter<cProtocol_1_12_2>>(a_Client, a_ServerAddress, a_State);
		case 11: return std::make_unique<cFuzzProtocolAdapter<cProtocol_1_13>>  (a_Client, a_ServerAddress, a_State);
		case 12: return std::make_unique<cFuzzProtocolAdapter<cProtocol_1_13_1>>(a_Client, a_ServerAddress, a_State);
		case 13: return std::make_unique<cFuzzProtocolAdapter<cProtocol_1_13_2>>(a_Client, a_ServerAddress, a_State);
		case 14: return std::make_unique<cFuzzProtocolAdapter<cProtocol_1_14>>  (a_Client, a_ServerAddress, a_State);
		case 15: return std::make_unique<cFuzzProtocolAdapter<cProtocol_1_14_1>>(a_Client, a_ServerAddress, a_State);
		case 16: return std::make_unique<cFuzzProtocolAdapter<cProtocol_1_14_2>>(a_Client, a_ServerAddress, a_State);
		case 17: return std::make_unique<cFuzzProtocolAdapter<cProtocol_1_14_3>>(a_Client, a_ServerAddress, a_State);
		default: return std::make_unique<cFuzzProtocolAdapter<cProtocol_1_14_4>>(a_Client, a_ServerAddress, a_State);
	}
}

AString MakePossiblyLargeString(FuzzedDataProvider & a_FDP, size_t a_MaxSmall = 256)
{
	if (a_FDP.ConsumeBool())
	{
		return a_FDP.ConsumeRandomLengthString(a_MaxSmall);
	}
	const size_t TargetLen = a_FDP.ConsumeIntegralInRange<size_t>(0, 80000);
	const char Fill = a_FDP.ConsumeIntegral<char>();
	return AString(TargetLen, Fill);
}

}  // namespace


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	FuzzedDataProvider FDP(a_Data, a_Size);

	FuzzProtocolEnv::Config Cfg;
	Cfg.AllowBungeeCord = FDP.ConsumeBool();
	Cfg.Authenticate = FDP.ConsumeBool();
	Cfg.RegisterForgeMod = FDP.ConsumeBool();
	if (FDP.ConsumeBool())
	{
		Cfg.Description = MakePossiblyLargeString(FDP, 128);
	}
	if (FDP.ConsumeBool())
	{
		Cfg.FaviconData = MakePossiblyLargeString(FDP, 128);
	}
	FuzzProtocolEnv::Configure(Cfg);

	const uint8_t VersionIdx = FDP.ConsumeIntegral<uint8_t>();
	const uint8_t StateIdx = FDP.ConsumeIntegralInRange<uint8_t>(0, 2);
	const cProtocol::State State = (StateIdx == 0) ? cProtocol::State::Status
		: (StateIdx == 1) ? cProtocol::State::Login
		: cProtocol::State::Game;
	const uint8_t Mode = FDP.ConsumeIntegralInRange<uint8_t>(0, 3);

	AString ServerAddress = "localhost";
	if (FDP.ConsumeBool())
	{
		ServerAddress = FDP.ConsumeRandomLengthString(128);
	}

	cClientHandle Client("127.0.0.1", 10);
	if (State == cProtocol::State::Game)
	{
		if (FDP.ConsumeBool())
		{
			Client.SetIsForgeClient();
		}
		(void)Client.HandleLogin();
	}
	auto Proto = CreateProtocol(VersionIdx, &Client, ServerAddress, State);
	FuzzProtocolEnv::cScopedProtocol Scope(Proto->AsProtocol(), State == cProtocol::State::Game);

	try
	{
		if (Mode == 0)
		{
			// Mode 0: Stream framing + optional decompression via DataReceived / AddReceivedData
			cByteBuffer RingBuffer(128 KiB);
			while (FDP.remaining_bytes() > 0)
			{
				const size_t ChunkLen = FDP.ConsumeIntegralInRange<size_t>(1, 4096);
				const auto Bytes = FDP.ConsumeBytes<std::byte>(ChunkLen);
				if (Bytes.empty())
				{
					break;
				}
				ContiguousByteBuffer Chunk(Bytes.data(), Bytes.size());
				Proto->FeedStream(RingBuffer, Chunk);
			}
		}
		else if (Mode == 1)
		{
			// Mode 1: Direct structured packet dispatch across a sequence of packets
			for (int i = 0; (i < 16) && (FDP.remaining_bytes() > 0); ++i)
			{
				const UInt32 PacketType = FDP.ConsumeIntegralInRange<UInt32>(0, 0x35);
				const bool LargePayload = FDP.ConsumeBool();
				cByteBuffer PacketBuf(LargePayload ? (96 KiB) : (4 KiB));
				if (LargePayload)
				{
					// Synthesize a large VarUTF8String (e.g. huge channel name / sign line)
					// followed by remaining fuzzed bytes:
					const AString BigStr = MakePossiblyLargeString(FDP, 512);
					(void)PacketBuf.WriteVarUTF8String(BigStr);
					const auto Tail = FDP.ConsumeBytes<std::byte>(FDP.ConsumeIntegralInRange<size_t>(0, 512));
					if (!Tail.empty())
					{
						(void)PacketBuf.Write(Tail.data(), Tail.size());
					}
				}
				else
				{
					const size_t PayloadLen = FDP.ConsumeIntegralInRange<size_t>(0, 2048);
					const auto Payload = FDP.ConsumeBytes<std::byte>(PayloadLen);
					if (!Payload.empty())
					{
						(void)PacketBuf.Write(Payload.data(), Payload.size());
					}
				}

				// In 1.8.0 State::Game, packet 0x0f is Confirm Transaction and must NOT fall
				// through to HandlePacketCreativeInventoryAction (GH #3119):
				const bool Check0x0f = ((VersionIdx % 19) == 0) && (State == cProtocol::State::Game) && (PacketType == 0x0f);
				FuzzProtocolEnv::SetForbidCreativeInventory(Check0x0f);
				(void)Proto->DispatchPacket(PacketBuf, PacketType);
				FuzzProtocolEnv::SetForbidCreativeInventory(false);
			}
		}
		else if (Mode == 2)
		{
			// Mode 2: Outbound cPacketizer stress (GH #5640, #4337, #4039) + JSON validation
			cProtocol * P = Proto->AsProtocol();
			const uint8_t Action = FDP.ConsumeIntegralInRange<uint8_t>(0, 6);
			if (State == cProtocol::State::Game)
			{
				switch (Action)
				{
					case 0:
					{
						const AString Chan = MakePossiblyLargeString(FDP, 128);
						const AString Msg = MakePossiblyLargeString(FDP, 128);
						P->SendPluginMessage(Chan, { reinterpret_cast<const std::byte *>(Msg.data()), Msg.size() });
						break;
					}
					case 1:
					{
						const AString Msg = MakePossiblyLargeString(FDP, 256);
						P->SendChat(Msg, ctChatBox);
						break;
					}
					case 2:
					{
						const AString L1 = MakePossiblyLargeString(FDP, 128);
						const AString L2 = MakePossiblyLargeString(FDP, 128);
						const AString L3 = MakePossiblyLargeString(FDP, 128);
						const AString L4 = MakePossiblyLargeString(FDP, 128);
						P->SendUpdateSign({ 0, 64, 0 }, L1, L2, L3, L4);
						break;
					}
					case 3:
					{
						AStringVector Results;
						const size_t Count = FDP.ConsumeIntegralInRange<size_t>(0, 16);
						for (size_t k = 0; k < Count; ++k)
						{
							Results.push_back(MakePossiblyLargeString(FDP, 128));
						}
						P->SendTabCompletionResults(Results);
						break;
					}
					case 4:
					{
						cItem Item(E_ITEM_DIAMOND_SWORD, 1, 0);
						Item.m_CustomName = MakePossiblyLargeString(FDP, 128);
						const size_t LoreLines = FDP.ConsumeIntegralInRange<size_t>(0, 8);
						for (size_t k = 0; k < LoreLines; ++k)
						{
							Item.m_LoreTable.push_back(MakePossiblyLargeString(FDP, 128));
						}
						P->SendInventorySlot(0, 36, Item);
						break;
					}
					case 5:
					{
						const AString Reason = MakePossiblyLargeString(FDP, 256);
						P->SendDisconnect(Reason);
						break;
					}
					default:
					{
						const AString RawText = FDP.ConsumeRemainingBytesAsString();
						cCompositeChat Chat;
						Chat.ParseText(RawText);
						const AString JsonStr = Chat.CreateJsonString(FDP.ConsumeBool());
						Json::Value Parsed;
						Json::CharReaderBuilder Builder;
						AString Errs;
						std::unique_ptr<Json::CharReader> Reader(Builder.newCharReader());
						if (!Reader->parse(JsonStr.data(), JsonStr.data() + JsonStr.size(), &Parsed, &Errs))
						{
							__builtin_trap();
						}
						P->SendChat(Chat, ctChatBox, true);
						break;
					}
				}
			}
			else if (State == cProtocol::State::Status)
			{
				cByteBuffer EmptyBuf(16);
				(void)Proto->DispatchPacket(EmptyBuf, 0x00);  // HandlePacketStatusRequest
			}
			else
			{
				const AString Reason = MakePossiblyLargeString(FDP, 256);
				P->SendDisconnect(Reason);
			}
		}
		else if (Mode == 3)
		{
			// Mode 3: Structure-aware valid-zlib-compressed stateful multi-packet stream
			// fed through DataReceived() in arbitrary chunks (bypasses zlib Adler-32 barrier).
			static thread_local Compression::Compressor ZlibComp(1);
			cByteBuffer RingBuffer(128 KiB);

			ContiguousByteBuffer WireStream;
			const int NumPkts = FDP.ConsumeIntegralInRange<int>(1, 8);
			for (int i = 0; (i < NumPkts) && (FDP.remaining_bytes() > 0); ++i)
			{
				const UInt32 PacketType = FDP.ConsumeIntegralInRange<UInt32>(0, 0x35);
				const size_t PayloadLen = FDP.ConsumeIntegralInRange<size_t>(0, 1024);
				const auto Payload = FDP.ConsumeBytes<std::byte>(PayloadLen);

				cByteBuffer UncompBuf(Payload.size() + 16);
				(void)UncompBuf.WriteVarInt32(PacketType);
				if (!Payload.empty())
				{
					(void)UncompBuf.Write(Payload.data(), Payload.size());
				}
				ContiguousByteBuffer RawPkt;
				UncompBuf.ReadAll(RawPkt);

				cByteBuffer FrameBuf(RawPkt.size() + 128);
				if (State == cProtocol::State::Game)
				{
					const bool CompressThis = FDP.ConsumeBool();
					if (CompressThis)
					{
						auto Comp = ZlibComp.CompressZLib(RawPkt);
						auto CompView = Comp.GetView();
						ContiguousByteBuffer CompBytes(CompView.data(), CompView.size());
						if (!CompBytes.empty() && (FDP.ConsumeIntegralInRange<uint8_t>(0, 7) == 0))
						{
							// Occasionally corrupt one byte to exercise error paths:
							size_t Idx = FDP.ConsumeIntegralInRange<size_t>(0, CompBytes.size() - 1);
							CompBytes[Idx] ^= std::byte{ 0xff };
						}
						UInt32 ClaimedUncomp = static_cast<UInt32>(RawPkt.size());
						if (FDP.ConsumeIntegralInRange<uint8_t>(0, 7) == 0)
						{
							ClaimedUncomp = FDP.ConsumeIntegralInRange<UInt32>(0, 4096);
						}
						cByteBuffer Inner(CompBytes.size() + 16);
						(void)Inner.WriteVarInt32(ClaimedUncomp);
						(void)Inner.Write(CompBytes.data(), CompBytes.size());
						ContiguousByteBuffer InnerBytes;
						Inner.ReadAll(InnerBytes);
						(void)FrameBuf.WriteVarInt32(static_cast<UInt32>(InnerBytes.size()));
						(void)FrameBuf.Write(InnerBytes.data(), InnerBytes.size());
					}
					else
					{
						cByteBuffer Inner(RawPkt.size() + 16);
						(void)Inner.WriteVarInt32(0);  // UncompressedSize = 0
						(void)Inner.Write(RawPkt.data(), RawPkt.size());
						ContiguousByteBuffer InnerBytes;
						Inner.ReadAll(InnerBytes);
						(void)FrameBuf.WriteVarInt32(static_cast<UInt32>(InnerBytes.size()));
						(void)FrameBuf.Write(InnerBytes.data(), InnerBytes.size());
					}
				}
				else
				{
					(void)FrameBuf.WriteVarInt32(static_cast<UInt32>(RawPkt.size()));
					(void)FrameBuf.Write(RawPkt.data(), RawPkt.size());
				}

				ContiguousByteBuffer Framed;
				FrameBuf.ReadAll(Framed);
				WireStream.append(Framed);
			}

			size_t Pos = 0;
			while (Pos < WireStream.size())
			{
				const size_t ChunkLen = FDP.ConsumeIntegralInRange<size_t>(1, 512);
				const size_t Take = std::min<size_t>(ChunkLen, WireStream.size() - Pos);
				ContiguousByteBuffer Chunk(WireStream.data() + Pos, Take);
				Proto->FeedStream(RingBuffer, Chunk);
				Pos += Take;
			}
		}
	}
	catch (const std::exception &)
	{
		// Expected for malformed packets / bad compressed streams.
	}

	Client.Destroy();
	return 0;
}
