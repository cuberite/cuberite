// FuzzForgeHandshake.cpp
//
// libFuzzer target for Cuberite's Forge Modloader Handshake (FML|HS) state machine
// (src/Protocol/ForgeHandshake.cpp), including outbound cPacketizer SendPluginMessage.

#include "Globals.h"
#include "ProtocolStubs.h"
#include "ClientHandle.h"
#include "Protocol/ForgeHandshake.h"
#include "Protocol/Protocol_1_12.h"

#include <cstddef>
#include <cstdint>
#include <fuzzer/FuzzedDataProvider.h>


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	FuzzedDataProvider FDP(a_Data, a_Size);

	FuzzProtocolEnv::Config Cfg;
	Cfg.RegisterForgeMod = FDP.ConsumeBool();
	FuzzProtocolEnv::Configure(Cfg);

	cClientHandle Client("127.0.0.1", 10);
	Client.SetProtocolVersion(FDP.ConsumeBool() ? 47 : 340);

	cProtocol_1_12_2 Proto(&Client, "localhost", cProtocol::State::Game);
	FuzzProtocolEnv::cScopedProtocol Scope(&Proto, true);

	cForgeHandshake Handshake;
	Handshake.IsForgeClient = FDP.ConsumeBool();

	if (Handshake.IsForgeClient && FDP.ConsumeBool())
	{
		Handshake.BeginForgeHandshake(Client);
	}

	if (FDP.ConsumeBool())
	{
		Json::Value PingResponse;
		Handshake.AugmentServerListPing(Client, PingResponse);
	}

	// Drive a sequence of FML|HS plugin messages:
	for (int i = 0; (i < 16) && (FDP.remaining_bytes() > 0); ++i)
	{
		const size_t MsgLen = FDP.ConsumeBool()
			? 2
			: FDP.ConsumeIntegralInRange<size_t>(0, 8192);
		const auto Bytes = FDP.ConsumeBytes<std::byte>(MsgLen);
		Handshake.DataReceived(Client, { Bytes.data(), Bytes.size() });
	}

	// Property oracle: Forge handshake must never reach FinishAuthenticate() without CallHookLoginForge:
	if (FuzzProtocolEnv::WasFinishAuthCalled() && !FuzzProtocolEnv::WasForgeHookCalled())
	{
		__builtin_trap();
	}

	Client.Destroy();
	return 0;
}
