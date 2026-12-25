// FuzzPluginMessages.cpp
//
// Dedicated libFuzzer target for vanilla & custom Minecraft plugin message parsers:
//   - cProtocol_1_8_0::HandleVanillaPluginMessage & HandlePacketPluginMessage
//   - cProtocol_1_9_0::HandleVanillaPluginMessage
//   - cProtocol_1_13::HandleVanillaPluginMessage & HandlePacketPluginMessage
//   - NamespaceSerializer::SplitNamespacedID
//   - cClientHandle::BreakApartPluginChannels (replicated / tested via plugin channel framing)

#include "Globals.h"
#include "ProtocolStubs.h"
#include "ByteBuffer.h"
#include "ClientHandle.h"
#include "Protocol/Protocol_1_8.h"
#include "Protocol/Protocol_1_9.h"
#include "Protocol/Protocol_1_13.h"
#include "WorldStorage/NamespaceSerializer.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <fuzzer/FuzzedDataProvider.h>


namespace
{

class cFuzzPluginProto18 final : public cProtocol_1_8_0
{
public:
	using cProtocol_1_8_0::cProtocol_1_8_0;
	using cProtocol_1_8_0::HandlePacketPluginMessage;
	using cProtocol_1_8_0::HandleVanillaPluginMessage;
};

class cFuzzPluginProto19 final : public cProtocol_1_9_0
{
public:
	using cProtocol_1_9_0::cProtocol_1_9_0;
	using cProtocol_1_9_0::HandlePacketPluginMessage;
	using cProtocol_1_9_0::HandleVanillaPluginMessage;
};

class cFuzzPluginProto113 final : public cProtocol_1_13
{
public:
	using cProtocol_1_13::cProtocol_1_13;
	using cProtocol_1_13::HandlePacketPluginMessage;
	using cProtocol_1_13::HandleVanillaPluginMessage;
};

constexpr std::array<const char *, 12> kVanillaChannels = {
	"AdvCdm",
	"AdvCmd",
	"Beacon",
	"BEdit",
	"BSign",
	"Brand",
	"ItemName",
	"TrSel",
	"AutoCmd",
	"PickItem",
	"Struct",
	"brand",
};

}  // namespace


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	FuzzedDataProvider FDP(a_Data, a_Size);
	const uint8_t Mode = FDP.ConsumeIntegralInRange<uint8_t>(0, 3);

	cClientHandle Client("127.0.0.1", 10);
	const bool IsSpawned = FDP.ConsumeBool();
	if (IsSpawned)
	{
		Client.HandleLogin();
	}

	switch (Mode)
	{
		case 0:
		{
			// Direct HandleVanillaPluginMessage on known vanilla channel names (1.8 / 1.9 / 1.13):
			const uint8_t Ver = FDP.ConsumeIntegralInRange<uint8_t>(0, 2);
			const uint8_t ChanIdx = FDP.ConsumeIntegralInRange<uint8_t>(0, kVanillaChannels.size() - 1);
			const auto Payload = FDP.ConsumeRemainingBytes<std::byte>();
			cByteBuffer BB(Payload.size() + 16);
			if (!Payload.empty())
			{
				BB.Write(Payload.data(), Payload.size());
			}
			if (Ver == 0)
			{
				cFuzzPluginProto18 Proto(&Client, "localhost", cProtocol::State::Game);
				FuzzProtocolEnv::cScopedProtocol Scope(&Proto, true);
				Proto.HandleVanillaPluginMessage(BB, kVanillaChannels[ChanIdx]);
			}
			else if (Ver == 1)
			{
				cFuzzPluginProto19 Proto(&Client, "localhost", cProtocol::State::Game);
				FuzzProtocolEnv::cScopedProtocol Scope(&Proto, true);
				Proto.HandleVanillaPluginMessage(BB, kVanillaChannels[ChanIdx]);
			}
			else
			{
				cFuzzPluginProto113 Proto(&Client, "localhost", cProtocol::State::Game);
				FuzzProtocolEnv::cScopedProtocol Scope(&Proto, true);
				Proto.HandleVanillaPluginMessage(BB, kVanillaChannels[ChanIdx]);
			}
			break;
		}
		case 1:
		{
			// Full HandlePacketPluginMessage with VarUTF8 channel + payload (1.8 / 1.9 / 1.13):
			const uint8_t Ver = FDP.ConsumeIntegralInRange<uint8_t>(0, 2);
			const auto Payload = FDP.ConsumeRemainingBytes<std::byte>();
			cByteBuffer BB(Payload.size() + 16);
			if (!Payload.empty())
			{
				BB.Write(Payload.data(), Payload.size());
			}
			if (Ver == 0)
			{
				cFuzzPluginProto18 Proto(&Client, "localhost", cProtocol::State::Game);
				FuzzProtocolEnv::cScopedProtocol Scope(&Proto, true);
				Proto.HandlePacketPluginMessage(BB);
			}
			else if (Ver == 1)
			{
				cFuzzPluginProto19 Proto(&Client, "localhost", cProtocol::State::Game);
				FuzzProtocolEnv::cScopedProtocol Scope(&Proto, true);
				Proto.HandlePacketPluginMessage(BB);
			}
			else
			{
				cFuzzPluginProto113 Proto(&Client, "localhost", cProtocol::State::Game);
				FuzzProtocolEnv::cScopedProtocol Scope(&Proto, true);
				Proto.HandlePacketPluginMessage(BB);
			}
			break;
		}
		case 2:
		{
			// NamespaceSerializer::SplitNamespacedID on arbitrary strings:
			const auto Str = FDP.ConsumeRemainingBytesAsString();
			auto Res = NamespaceSerializer::SplitNamespacedID(Str);
			(void)Res;
			break;
		}
		case 3:
		{
			// Prefix-assisted HandlePacketPluginMessage: constructs "MC|<chan>" or "minecraft:<chan>" + raw payload:
			const uint8_t Ver = FDP.ConsumeIntegralInRange<uint8_t>(0, 2);
			const uint8_t ChanIdx = FDP.ConsumeIntegralInRange<uint8_t>(0, kVanillaChannels.size() - 1);
			AString FullChannel = (Ver == 2)
				? (AString("minecraft:") + kVanillaChannels[ChanIdx])
				: (AString("MC|") + kVanillaChannels[ChanIdx]);
			const auto Payload = FDP.ConsumeRemainingBytes<std::byte>();
			cByteBuffer BB(FullChannel.size() + Payload.size() + 32);
			BB.WriteVarUTF8String(FullChannel);
			if (!Payload.empty())
			{
				BB.Write(Payload.data(), Payload.size());
			}
			if (Ver == 0)
			{
				cFuzzPluginProto18 Proto(&Client, "localhost", cProtocol::State::Game);
				FuzzProtocolEnv::cScopedProtocol Scope(&Proto, true);
				Proto.HandlePacketPluginMessage(BB);
			}
			else if (Ver == 1)
			{
				cFuzzPluginProto19 Proto(&Client, "localhost", cProtocol::State::Game);
				FuzzProtocolEnv::cScopedProtocol Scope(&Proto, true);
				Proto.HandlePacketPluginMessage(BB);
			}
			else
			{
				cFuzzPluginProto113 Proto(&Client, "localhost", cProtocol::State::Game);
				FuzzProtocolEnv::cScopedProtocol Scope(&Proto, true);
				Proto.HandlePacketPluginMessage(BB);
			}
			break;
		}
	}

	Client.Destroy();
	return 0;
}
