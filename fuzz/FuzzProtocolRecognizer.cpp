// FuzzProtocolRecognizer.cpp
//
// libFuzzer target for Cuberite's cMultiVersionProtocol (handshake, version recognition,
// old ping handling, HTTP redirect detection, BungeeCord/FML header parsing, and transition
// into concrete cProtocol_1_8_0..cProtocol_1_14_4 handlers).

#include "Globals.h"
#include "ProtocolStubs.h"
#include "ClientHandle.h"
#include "Protocol/ProtocolRecognizer.h"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <fuzzer/FuzzedDataProvider.h>


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	FuzzedDataProvider FDP(a_Data, a_Size);

	FuzzProtocolEnv::Config Cfg;
	Cfg.AllowBungeeCord = FDP.ConsumeBool();
	Cfg.Authenticate = FDP.ConsumeBool();
	Cfg.RegisterForgeMod = FDP.ConsumeBool();
	if (FDP.ConsumeBool())
	{
		Cfg.CustomRedirectUrl = "https://cuberite.org/";
	}
	FuzzProtocolEnv::Configure(Cfg);

	cClientHandle Client("127.0.0.1", 10);
	cMultiVersionProtocol Protocol;

	// Feed remaining fuzz bytes in variable-sized chunks to exercise partial TCP framing:
	while (FDP.remaining_bytes() > 0)
	{
		const size_t ChunkLen = FDP.ConsumeIntegralInRange<size_t>(1, 256);
		const auto Bytes = FDP.ConsumeBytes<std::byte>(ChunkLen);
		if (Bytes.empty())
		{
			break;
		}
		ContiguousByteBuffer Data(Bytes.data(), Bytes.size());
		try
		{
			Protocol.HandleIncomingData(Client, Data);
		}
		catch (const std::exception &)
		{
			// Expected when client sends unsupported protocol / invalid handshake / bad compressed data.
			break;
		}
	}

	Client.Destroy();
	return 0;
}
