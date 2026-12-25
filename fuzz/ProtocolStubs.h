// ProtocolStubs.h
//
// Helper API to initialize and configure the lightweight stubbed cRoot/cServer/cClientHandle
// environment used by the protocol fuzzers.

#pragma once

#include "Globals.h"

#include <string>

class cProtocol;


namespace FuzzProtocolEnv
{

struct Config
{
	bool AllowBungeeCord = false;
	bool Authenticate = false;
	AString CustomRedirectUrl;
	bool RegisterForgeMod = false;
	AString Description = "Cuberite Fuzz Server";
	AString FaviconData;
};

/** Ensures the global stub cRoot / cServer / cPluginManager singleton is initialized once. */
void EnsureInitialized();

/** Updates the server configuration flags for the current fuzz iteration. */
void Configure(const Config & a_Config);

/** Binds the active protocol instance for outbound Send* calls (e.g. SendPluginMessage,
SendUpdateSign, SendInventorySlot) so cPacketizer is exercised during fuzzing. */
void SetActiveProtocol(cProtocol * a_Protocol, bool a_InGame);

/** When true, HandleCreativeInventory traps (used to detect Confirm Transaction 0x0f
fall-through into CreativeInventoryAction in 1.8, GH #3119). */
void SetForbidCreativeInventory(bool a_Forbid);

/** Tracks whether CallHookLoginForge and FinishAuthenticate were invoked in this iteration
(used to assert Forge handshake phase ordering invariants). */
bool WasForgeHookCalled();
bool WasFinishAuthCalled();

/** Differential verification hooks: capture outbound wire bytes, packet errors, and decoded fields. */
struct ProtocolTrace
{
	ContiguousByteBuffer OutboundBytes;
	size_t PacketUnknownCount = 0;
	size_t PacketErrorCount = 0;
	size_t KickCount = 0;
	bool SawKeepAlive = false;
	UInt32 LastKeepAliveID = 0;
	bool SawChat = false;
	AString LastChat;
	bool SawMove = false;
	Vector3d LastMovePos;
	bool SawLook = false;
	float LastYaw = 0.0f;
	float LastPitch = 0.0f;
	bool SawSlotSelect = false;
	Int16 LastSlotSelected = 0;
};

void EnableTrace(bool a_Enable);
void ResetTrace();
const ProtocolTrace & GetTrace();

/** RAII guard that binds and clears the active protocol pointer. */
class cScopedProtocol final
{
public:
	cScopedProtocol(cProtocol * a_Protocol, bool a_InGame)
	{
		SetActiveProtocol(a_Protocol, a_InGame);
	}
	~cScopedProtocol()
	{
		SetActiveProtocol(nullptr, false);
		SetForbidCreativeInventory(false);
	}
	cScopedProtocol(const cScopedProtocol &) = delete;
	cScopedProtocol & operator=(const cScopedProtocol &) = delete;
};

}  // namespace FuzzProtocolEnv
