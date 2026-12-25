// ProtocolStubs.cpp
//
// Lightweight in-process stubs for cRoot, cServer, cClientHandle, cPluginManager, and
// non-protocol types referenced by src/Protocol/*.cpp so protocol parsing can be fuzzed
// deterministically at high speed without booting worlds, Lua, or sockets.

#include "Globals.h"
#include "ProtocolStubs.h"

#include "ClientHandle.h"
#include "Root.h"
#include "Server.h"
#include "World.h"
#include "Chunk.h"
#include "SetChunkData.h"
#include "Simulator/SandSimulator.h"
#include "Simulator/FireSimulator.h"
#include "Simulator/SimulatorManager.h"
#include "LightingThread.h"
#include "ChunkSender.h"
#include "ChunkGeneratorThread.h"
#include "Generating/ChunkGenerator.h"
#include "WorldStorage/WorldStorage.h"
#include "Bindings/PluginManager.h"
#include "Protocol/ProtocolRecognizer.h"
#include "Protocol/RecipeMapper.h"
#include "CraftingRecipes.h"
#include "BrewingRecipes.h"
#include "FurnaceRecipe.h"
#include "RankManager.h"
#include "RCONServer.h"
#include "MemorySettingsRepository.h"
#include "CommandOutput.h"
#include "DeadlockDetect.h"
#include "BlockEntities/CommandBlockEntity.h"
#include "Entities/Boat.h"
#include "Entities/Entity.h"
#include "Entities/EntityEffect.h"
#include "Entities/Pawn.h"
#include "Entities/Player.h"
#include "Items/ItemHandler.h"
#include "Mobs/Horse.h"
#include "Mobs/Monster.h"
#include "UI/HorseWindow.h"
#include "UI/Window.h"
#include "OSSupport/CriticalSection.h"
#include "OSSupport/Event.h"
#include "OSSupport/File.h"
#include "OSSupport/IsThread.h"
#include "OSSupport/Network.h"


// Globals normally defined in src/main.cpp:
bool g_ShouldLogCommIn = false;
bool g_ShouldLogCommOut = false;
bool g_RunAsService = false;
bool g_DetachedStdin = false;


////////////////////////////////////////////////////////////////////////////////
// Stubbed global config accessible inside cServer::InitServer:

namespace
{
FuzzProtocolEnv::Config g_FuzzConfig;
cProtocol * g_ActiveProtocol = nullptr;
bool g_ActiveProtocolInGame = false;
bool g_ForbidCreativeInventory = false;
bool g_ForgeHookCalled = false;
bool g_FinishAuthCalled = false;
bool g_TraceEnabled = false;
FuzzProtocolEnv::ProtocolTrace g_Trace;
std::unique_ptr<cPlayer> g_FuzzPlayer;
}


////////////////////////////////////////////////////////////////////////////////
// cRoot stubs:

cRoot * cRoot::s_Root = nullptr;
std::atomic<cRoot::NextState> cRoot::s_NextState{ cRoot::NextState::Run };
cEvent cRoot::s_StopEvent;

cRoot::cRoot(void) :
	m_pDefaultWorld(nullptr),
	m_Server(nullptr),
	m_MonsterConfig(nullptr),
	m_CraftingRecipes(nullptr),
	m_FurnaceRecipe(nullptr),
	m_WebAdmin(nullptr),
	m_PluginManager(nullptr),
	m_MojangAPI(nullptr)
{
	s_Root = this;
	static cDeadlockDetect DummyDeadlockDetect;
	m_Server = new cServer();
	m_PluginManager = new cPluginManager(DummyDeadlockDetect);
	m_RecipeMapper = std::make_unique<cRecipeMapper>();
}

cRoot::~cRoot()
{
	m_RecipeMapper.reset();
	delete m_PluginManager;
	delete m_Server;
	s_Root = nullptr;
}

AString cRoot::GetProtocolVersionTextFromInt(int a_ProtocolVersionNum)
{
	return cMultiVersionProtocol::GetVersionTextFromInt(static_cast<cProtocol::Version>(a_ProtocolVersionNum));
}

void cRoot::KickUser(int, const AString &) {}

void cRoot::QueueExecuteConsoleCommand(const AString &, cCommandOutputCallback & a_Output)
{
	a_Output.Out("ok");
	a_Output.Finished();
}


////////////////////////////////////////////////////////////////////////////////
// cServer stubs:

cServer::cTickThread::cTickThread(cServer & a_Server) :
	Super("FuzzTickThread"),
	m_Server(a_Server)
{
}

void cServer::cTickThread::Execute(void) {}

cServer::cServer(void) :
	m_PlayerCount(0),
	m_ClientViewDistance(10),
	m_bIsConnected(false),
	m_RCONServer(*this),
	m_Description("Cuberite Fuzz Server"),
	m_ShutdownMessage("Server shutting down"),
	m_MaxPlayers(100),
	m_bIsHardcore(false),
	m_RequireResourcePack(false),
	m_bAllowMultiLogin(true),
	m_TickThread(*this),
	m_ServerID("fuzz-server-id"),
	m_ShouldAuthenticate(false),
	m_ShouldLimitPlayerBlockChanges(false),
	m_ShouldAllowBungeeCord(false),
	m_OnlyAllowBungeeCord(false),
	m_ShouldAllowMultiWorldTabCompletion(false),
	m_UpTime(0)
{
	// Generate a small 1024-bit RSA key once at process startup so encryption response decryption works:
	if (m_PrivateKey.Generate(1024))
	{
		m_PublicKeyDER = m_PrivateKey.GetPubKeyDER();
	}
}

bool cServer::InitServer(cSettingsRepositoryInterface &, bool)
{
	m_ShouldAllowBungeeCord = g_FuzzConfig.AllowBungeeCord;
	m_ShouldAuthenticate = g_FuzzConfig.Authenticate;
	m_CustomRedirectUrl = g_FuzzConfig.CustomRedirectUrl;
	m_Description = g_FuzzConfig.Description;
	m_FaviconData = g_FuzzConfig.FaviconData;
	m_ForgeModsByVersion.clear();
	if (g_FuzzConfig.RegisterForgeMod)
	{
		m_ForgeModsByVersion[47]["fuzzmod"] = "1.0.0";
		m_ForgeModsByVersion[340]["fuzzmod"] = "1.0.0";
	}
	return true;
}

AStringMap cServer::GetRegisteredForgeMods(const UInt32 a_Protocol)
{
	static const AStringMap Empty;
	auto It = m_ForgeModsByVersion.find(a_Protocol);
	return (It != m_ForgeModsByVersion.end()) ? It->second : Empty;
}


////////////////////////////////////////////////////////////////////////////////
// FuzzProtocolEnv:

namespace FuzzProtocolEnv
{

void EnsureInitialized()
{
	static cRoot RootInstance;
	(void)RootInstance;
}

void Configure(const Config & a_Config)
{
	EnsureInitialized();
	g_FuzzConfig = a_Config;
	g_ForgeHookCalled = false;
	g_FinishAuthCalled = false;
	g_FuzzPlayer.reset();
	cMemorySettingsRepository DummySettings;
	cRoot::Get()->GetServer()->InitServer(DummySettings, a_Config.Authenticate);
}

void SetActiveProtocol(cProtocol * a_Protocol, bool a_InGame)
{
	g_ActiveProtocol = a_Protocol;
	g_ActiveProtocolInGame = a_InGame;
}

void SetForbidCreativeInventory(bool a_Forbid)
{
	g_ForbidCreativeInventory = a_Forbid;
}

bool WasForgeHookCalled()
{
	return g_ForgeHookCalled;
}

bool WasFinishAuthCalled()
{
	return g_FinishAuthCalled;
}

void EnableTrace(bool a_Enable)
{
	g_TraceEnabled = a_Enable;
	if (!a_Enable)
	{
		g_Trace = ProtocolTrace{};
	}
}

void ResetTrace()
{
	g_Trace = ProtocolTrace{};
}

const ProtocolTrace & GetTrace()
{
	return g_Trace;
}

}  // namespace FuzzProtocolEnv


////////////////////////////////////////////////////////////////////////////////
// Minimal cAuthenticator, cRCONServer, cHTTPServer, cPluginManager stubs:

cAuthenticator::cAuthenticator(void) :
	Super("FuzzAuth"),
	m_Server("sessionserver.mojang.com"),
	m_Address("/session/minecraft/hasJoined"),
	m_ShouldAuthenticate(false)
{
}

cAuthenticator::~cAuthenticator() {}
void cAuthenticator::Execute(void) {}

cServerHandlePtr cNetwork::Listen(UInt16, cListenCallbacksPtr) { return nullptr; }

cHTTPServer::cHTTPServer(void) :
	m_Callbacks(nullptr)
{
}

cHTTPServer::~cHTTPServer() {}

cDeadlockDetect::cDeadlockDetect() :
	Super("FuzzDeadlockDetect")
{
}

cDeadlockDetect::~cDeadlockDetect() {}
void cDeadlockDetect::Execute(void) {}

cPluginManager::cPluginManager(cDeadlockDetect & a_DeadlockDetect) :
	m_DeadlockDetect(a_DeadlockDetect)
{
}
cPluginManager::~cPluginManager() {}

bool cPluginManager::CallHookServerPing(cClientHandle &, AString &, int &, int &, AString &) { return false; }
bool cPluginManager::CallHookHandshake(cClientHandle &, const AString &) { return false; }
bool cPluginManager::CallHookLoginForge(cClientHandle &, AStringMap &)
{
	g_ForgeHookCalled = true;
	return false;
}
bool cPluginManager::CallHookPreCrafting(cPlayer &, cCraftingGrid &, cCraftingRecipe &) { return false; }
bool cPluginManager::CallHookPostCrafting(cPlayer &, cCraftingGrid &, cCraftingRecipe &) { return false; }
bool cPluginManager::CallHookCraftingNoRecipe(cPlayer &, cCraftingGrid &, cCraftingRecipe &) { return false; }


////////////////////////////////////////////////////////////////////////////////
// cClientHandle stubs:

int cClientHandle::s_ClientCount = 0;
float cClientHandle::FASTBREAK_PERCENTAGE = 0.7f;
Vector3i cClientHandle::s_IllegalPosition = { 0, cChunkDef::Height + 1, 0 };

cClientHandle::cClientHandle(const AString & a_IPString, int a_ViewDistance) :
	m_CurrentViewDistance(a_ViewDistance),
	m_RequestedViewDistance(a_ViewDistance),
	m_IPString(a_IPString),
	m_Player(nullptr),
	m_CachedSentChunk(0, 0),
	m_ProxyConnection(false),
	m_HasSentDC(false),
	m_LastStreamedChunkX(0),
	m_LastStreamedChunkZ(0),
	m_TicksSinceLastPacket(0),
	m_TimeSinceLastUnloadCheck(0),
	m_Ping(0),
	m_PingID(1),
	m_BlockDigAnimStage(-1),
	m_BlockDigAnimSpeed(0),
	m_BlockDigAnimPos(s_IllegalPosition),
	m_HasStartedDigging(false),
	m_LastDigBlockPos(s_IllegalPosition),
	m_State(csConnected),
	m_NumExplosionsThisTick(0),
	m_NumBlockChangeInteractionsThisTick(0),
	m_UniqueID(++s_ClientCount),
	m_HasSentPlayerChunk(false),
	m_Locale("en_GB"),
	m_LastPlacedSign(s_IllegalPosition),
	m_ProtocolVersion(0),
	m_BreakProgress(0.0f)
{
}

cClientHandle::~cClientHandle()
{
	if (m_Player == g_FuzzPlayer.get())
	{
		m_Player = nullptr;
		g_FuzzPlayer.reset();
	}
}

void cClientHandle::Destroy(void) { m_State = csDestroyed; }
void cClientHandle::Kick(const AString &)
{
	m_HasSentDC = true;
	m_State = csDestroyed;
	if (g_TraceEnabled)
	{
		g_Trace.KickCount++;
	}
}
void cClientHandle::ProxyInit(const AString & a_IPString, const cUUID & a_UUID)
{
	m_IPString = a_IPString;
	m_UUID = a_UUID;
	m_ProxyConnection = true;
}
void cClientHandle::ProxyInit(const AString & a_IPString, const cUUID & a_UUID, const Json::Value & a_Properties)
{
	m_Properties = a_Properties;
	ProxyInit(a_IPString, a_UUID);
}
AString cClientHandle::GetUsername(void) const { return m_Username; }
void cClientHandle::SetUsername(AString && a_Username) { m_Username = std::move(a_Username); }
void cClientHandle::SetViewDistance(int a_ViewDistance) { m_RequestedViewDistance = a_ViewDistance; }
void cClientHandle::SendData(ContiguousByteBufferView a_Data)
{
	if (g_TraceEnabled && (g_Trace.OutboundBytes.size() < (512 * 1024)))
	{
		g_Trace.OutboundBytes.append(a_Data.data(), a_Data.size());
	}
}
void cClientHandle::SendPluginMessage(const AString & a_Channel, std::string_view a_Message)
{
	if ((g_ActiveProtocol != nullptr) && g_ActiveProtocolInGame)
	{
		g_ActiveProtocol->SendPluginMessage(
			a_Channel,
			{ reinterpret_cast<const std::byte *>(a_Message.data()), a_Message.size() }
		);
	}
}
void cClientHandle::SendPluginMessage(const AString & a_Channel, ContiguousByteBufferView a_Message)
{
	if ((g_ActiveProtocol != nullptr) && g_ActiveProtocolInGame)
	{
		g_ActiveProtocol->SendPluginMessage(a_Channel, a_Message);
	}
}
void cClientHandle::PacketBufferFull(void) {}
void cClientHandle::PacketUnknown(UInt32)
{
	if (g_TraceEnabled)
	{
		g_Trace.PacketUnknownCount++;
	}
}
void cClientHandle::PacketError(UInt32)
{
	if (g_TraceEnabled)
	{
		g_Trace.PacketErrorCount++;
	}
}
void cClientHandle::HandleAnimation(bool) {}
void cClientHandle::HandleAnvilItemName(const AString &) { if (m_Player == nullptr) { __builtin_trap(); } }
void cClientHandle::HandleBeaconSelection(unsigned, unsigned) { if (m_Player == nullptr) { __builtin_trap(); } }
void cClientHandle::HandleChat(const AString & a_Message)
{
	if (m_Player == nullptr) { __builtin_trap(); }
	if (g_TraceEnabled)
	{
		g_Trace.SawChat = true;
		g_Trace.LastChat = a_Message;
	}
}
void cClientHandle::HandleCommandBlockBlockChange(Vector3i, const AString &) {}
void cClientHandle::HandleCommandBlockEntityChange(UInt32, const AString &) {}
void cClientHandle::HandleCreativeInventory(Int16 a_SlotNum, const cItem & a_HeldItem, eClickAction)
{
	if (m_Player == nullptr) { __builtin_trap(); }
	if (g_ForbidCreativeInventory) { __builtin_trap(); }
	if ((g_ActiveProtocol != nullptr) && g_ActiveProtocolInGame)
	{
		g_ActiveProtocol->SendInventorySlot(0, a_SlotNum, a_HeldItem);
	}
}
void cClientHandle::HandleCrouch(bool) { if (m_Player == nullptr) { __builtin_trap(); } }
void cClientHandle::HandleEnchantItem(UInt8, UInt8) { if (m_Player == nullptr) { __builtin_trap(); } }
bool cClientHandle::HandleHandshake(const AString &) { return true; }
void cClientHandle::HandleLeaveBed() { if (m_Player == nullptr) { __builtin_trap(); } }
void cClientHandle::HandleKeepAlive(UInt32 a_KeepAliveID)
{
	if (g_TraceEnabled)
	{
		g_Trace.SawKeepAlive = true;
		g_Trace.LastKeepAliveID = a_KeepAliveID;
	}
}
void cClientHandle::HandleLeftClick(Vector3i, eBlockFace, UInt8) { if (m_Player == nullptr) { __builtin_trap(); } }
void cClientHandle::HandleNPCTrade(int) { if (m_Player == nullptr) { __builtin_trap(); } }
void cClientHandle::HandleOpenHorseInventory() { if (m_Player == nullptr) { __builtin_trap(); } }
void cClientHandle::HandlePlayerAbilities(bool, float a_FlyingSpeed, float a_WalkingSpeed)
{
	if (m_Player == nullptr) { __builtin_trap(); }
	if (!std::isfinite(a_FlyingSpeed) || !std::isfinite(a_WalkingSpeed)) { __builtin_trap(); }
}
void cClientHandle::HandlePlayerLook(float a_Yaw, float a_Pitch, bool)
{
	if (m_Player == nullptr) { __builtin_trap(); }
	if (!std::isfinite(a_Yaw) || !std::isfinite(a_Pitch)) { __builtin_trap(); }
	volatile int Y = FloorC(a_Yaw);
	volatile int P = FloorC(a_Pitch);
	(void)Y;
	(void)P;
	if (g_TraceEnabled)
	{
		g_Trace.SawLook = true;
		g_Trace.LastYaw = a_Yaw;
		g_Trace.LastPitch = a_Pitch;
	}
}
void cClientHandle::HandlePlayerMove(Vector3d a_Pos, bool)
{
	if (m_Player == nullptr) { __builtin_trap(); }
	if (!std::isfinite(a_Pos.x) || !std::isfinite(a_Pos.y) || !std::isfinite(a_Pos.z)) { __builtin_trap(); }
	volatile int X = FloorC(a_Pos.x);
	volatile int Y = FloorC(a_Pos.y);
	volatile int Z = FloorC(a_Pos.z);
	(void)X;
	(void)Y;
	(void)Z;
	if (g_TraceEnabled)
	{
		g_Trace.SawMove = true;
		g_Trace.LastMovePos = a_Pos;
	}
}
void cClientHandle::HandlePlayerMoveLook(Vector3d a_Pos, float a_Yaw, float a_Pitch, bool)
{
	if (m_Player == nullptr) { __builtin_trap(); }
	if (
		!std::isfinite(a_Pos.x) || !std::isfinite(a_Pos.y) || !std::isfinite(a_Pos.z) ||
		!std::isfinite(a_Yaw) || !std::isfinite(a_Pitch)
	)
	{
		__builtin_trap();
	}
	volatile int X = FloorC(a_Pos.x);
	volatile int Y = FloorC(a_Pos.y);
	volatile int Z = FloorC(a_Pos.z);
	volatile int Yaw = FloorC(a_Yaw);
	volatile int Pitch = FloorC(a_Pitch);
	(void)X;
	(void)Y;
	(void)Z;
	(void)Yaw;
	(void)Pitch;
	if (g_TraceEnabled)
	{
		g_Trace.SawMove = true;
		g_Trace.LastMovePos = a_Pos;
		g_Trace.SawLook = true;
		g_Trace.LastYaw = a_Yaw;
		g_Trace.LastPitch = a_Pitch;
	}
}
void cClientHandle::HandlePluginMessage(const AString & a_Channel, ContiguousByteBufferView a_Message)
{
	if (a_Channel == "REGISTER")
	{
		if (m_PluginChannels.find(a_Channel) != m_PluginChannels.end())
		{
			SendPluginMessage("UNREGISTER", a_Channel);
			return;
		}
		m_PluginChannels.insert(a_Channel);
		return;
	}
	if (a_Channel == "UNREGISTER")
	{
		m_PluginChannels.erase(a_Channel);
		return;
	}
	if (a_Channel == "FML|HS")
	{
		if (m_ForgeHandshake.IsForgeClient)
		{
			m_ForgeHandshake.DataReceived(*this, a_Message);
		}
		return;
	}
	if (m_PluginChannels.find(a_Channel) == m_PluginChannels.end())
	{
		// Mirrors real cClientHandle::HandlePluginMessage(): echoes unregistered channel back via UNREGISTER (GH #5640)
		SendPluginMessage("UNREGISTER", a_Channel);
		return;
	}
}
void cClientHandle::HandleResourcePack(UInt8) {}
void cClientHandle::HandleRespawn(void) { if (m_Player == nullptr) { __builtin_trap(); } }
void cClientHandle::HandleRightClick(Vector3i, eBlockFace, Vector3i, bool) { if (m_Player == nullptr) { __builtin_trap(); } }
void cClientHandle::HandleSlotSelected(Int16 a_SlotNum)
{
	if (m_Player == nullptr) { __builtin_trap(); }
	if (g_TraceEnabled)
	{
		g_Trace.SawSlotSelect = true;
		g_Trace.LastSlotSelected = a_SlotNum;
	}
}
void cClientHandle::HandleSpectate(const cUUID &) { if (m_Player == nullptr) { __builtin_trap(); } }
void cClientHandle::HandleSprint(bool) { if (m_Player == nullptr) { __builtin_trap(); } }
void cClientHandle::HandleStartElytraFlight() { if (m_Player == nullptr) { __builtin_trap(); } }
void cClientHandle::HandleSteerVehicle(float a_Forward, float a_Sideways)
{
	if (m_Player == nullptr) { __builtin_trap(); }
	if (!std::isfinite(a_Forward) || !std::isfinite(a_Sideways)) { __builtin_trap(); }
}
void cClientHandle::HandleTabCompletion(const AString & a_Text)
{
	if (m_Player == nullptr) { __builtin_trap(); }
	if ((g_ActiveProtocol != nullptr) && g_ActiveProtocolInGame)
	{
		g_ActiveProtocol->SendTabCompletionResults({ a_Text });
	}
}
void cClientHandle::HandleUpdateSign(
	Vector3i a_Pos,
	const AString & a_Line1,
	const AString & a_Line2,
	const AString & a_Line3,
	const AString & a_Line4
)
{
	if (m_Player == nullptr) { __builtin_trap(); }
	if ((g_ActiveProtocol != nullptr) && g_ActiveProtocolInGame)
	{
		g_ActiveProtocol->SendUpdateSign(a_Pos, a_Line1, a_Line2, a_Line3, a_Line4);
	}
}
void cClientHandle::HandleUnmount(void) { if (m_Player == nullptr) { __builtin_trap(); } }
void cClientHandle::HandleUseEntity(UInt32, bool) { if (m_Player == nullptr) { __builtin_trap(); } }
void cClientHandle::HandleUseItem(bool) { if (m_Player == nullptr) { __builtin_trap(); } }
void cClientHandle::HandleWindowClick(UInt8, Int16, eClickAction, const cItem &) { if (m_Player == nullptr) { __builtin_trap(); } }
void cClientHandle::HandleWindowClose(UInt8) { if (m_Player == nullptr) { __builtin_trap(); } }
void cClientHandle::HandleCraftRecipe(UInt32) { if (m_Player == nullptr) { __builtin_trap(); } }
bool cClientHandle::HandleLogin()
{
	// Semantic oracle: login must NEVER execute after Kick() / Destroy() (e.g. BungeeCord ctor-kick + pipelined LoginStart)!
	if (m_HasSentDC || (m_State == csDestroyed))
	{
		__builtin_trap();
	}
	if (m_State != csConnected)
	{
		return false;
	}
	m_State = csAuthenticating;
	if (m_ForgeHandshake.IsForgeClient)
	{
		// Mirror real cClientHandle::Authenticate(): Forge clients stay with
		// m_Player == nullptr until ForgeHandshake completes and calls FinishAuthenticate().
		m_ForgeHandshake.BeginForgeHandshake(*this);
		return true;
	}
	FinishAuthenticate();
	return true;
}
AString cClientHandle::FormatMessageType(bool, eMessageType, const AString & a_AdditionalData) { return a_AdditionalData; }
void cClientHandle::FinishAuthenticate()
{
	// Mirror real cClientHandle::FinishAuthenticate(): calling this twice on the
	// same client creates duplicate cPlayer objects and corrupts server state (GH #5640)!
	if (m_Player != nullptr)
	{
		__builtin_trap();
	}
	// Property oracle: a Forge client must never complete auth without passing CallHookLoginForge:
	if (m_ForgeHandshake.IsForgeClient && !g_ForgeHookCalled)
	{
		__builtin_trap();
	}
	g_FinishAuthCalled = true;
	g_FuzzPlayer = std::make_unique<cPlayer>(nullptr);
	m_Player = g_FuzzPlayer.get();
}
void cClientHandle::OnLinkCreated(cTCPLinkPtr) {}
void cClientHandle::OnReceivedData(const char *, size_t) {}
void cClientHandle::OnRemoteClosed(void) {}
void cClientHandle::OnError(int, const AString &) {}


////////////////////////////////////////////////////////////////////////////////
// cIsThread / cEvent stubs (to avoid spinning up real threads during fuzzing):

cIsThread::cIsThread(AString && a_ThreadName) :
	m_ShouldTerminate(false),
	m_ThreadName(std::move(a_ThreadName))
{
}

cIsThread::~cIsThread() {}
void cIsThread::Start(void) {}
void cIsThread::Stop(void) { m_ShouldTerminate = true; }

cEvent::cEvent(void) : m_ShouldContinue(false) {}
void cEvent::Wait(void) {}
bool cEvent::Wait(unsigned) { return true; }
void cEvent::Set(void) {}
void cEvent::SetAll(void) {}


////////////////////////////////////////////////////////////////////////////////
// Stubs for outgoing Send* / entity / UI / world symbols referenced by Protocol_*.cpp:

cRecipeMapper::cRecipeMapper(void) {}
cRecipeMapper::~cRecipeMapper() {}
std::optional<UInt32> cRecipeMapper::GetProtocolRecipeId(UInt32, UInt32) { return std::nullopt; }
std::optional<UInt32> cRecipeMapper::GetCuberiteRecipeId(UInt32, UInt32) { return std::nullopt; }

cRankManager::~cRankManager() {}
void SQLite::Database::Deleter::operator()(sqlite3 *) {}

cChunk::~cChunk() {}
cChunkGeneratorThread::~cChunkGeneratorThread() {}
void cChunkGeneratorThread::Execute(void) {}
cChunkSender::~cChunkSender() {}
void cChunkSender::Execute(void) {}
void cChunkSender::BiomeMap(const cChunkDef::BiomeMap &) {}
void cChunkSender::Entity(cEntity *) {}
void cChunkSender::BlockEntity(cBlockEntity *) {}
cLightingThread::~cLightingThread() {}
void cLightingThread::Execute(void) {}
cSimulatorManager::~cSimulatorManager() {}
cWorldStorage::~cWorldStorage() {}
void cWorldStorage::Execute(void) {}

cWorld::~cWorld() {}
bool cWorld::ForEachPlayer(cPlayerListCallback) { return true; }
size_t cWorld::GetPlayerCount(void) const { return 0; }
void cWorld::BroadcastAttachEntity(const cEntity &, const cEntity &) {}
void cWorld::BroadcastBlockAction(Vector3i, Byte, Byte, BLOCKTYPE, const cClientHandle *) {}
void cWorld::BroadcastBlockBreakAnimation(UInt32, Vector3i, Int8, const cClientHandle *) {}
void cWorld::BroadcastBlockEntity(Vector3i, const cClientHandle *) {}
void cWorld::BroadcastBossBarUpdateHealth(const cEntity &, UInt32, float) {}
void cWorld::BroadcastChat(const cCompositeChat &, const cClientHandle *) {}
void cWorld::BroadcastChat(const AString &, const cClientHandle *, eMessageType) {}
void cWorld::BroadcastCollectEntity(const cEntity &, const cEntity &, unsigned, const cClientHandle *) {}
void cWorld::BroadcastDestroyEntity(const cEntity &, const cClientHandle *) {}
void cWorld::BroadcastDetachEntity(const cEntity &, const cEntity &) {}
void cWorld::BroadcastDisplayObjective(const AString &, cScoreboard::eDisplaySlot) {}
void cWorld::BroadcastEntityAnimation(const cEntity &, EntityAnimation, const cClientHandle *) {}
void cWorld::BroadcastEntityEffect(const cEntity &, int, int, int, const cClientHandle *) {}
void cWorld::BroadcastEntityEquipment(const cEntity &, short, const cItem &, const cClientHandle *) {}
void cWorld::BroadcastEntityHeadLook(const cEntity &, const cClientHandle *) {}
void cWorld::BroadcastEntityLook(const cEntity &, const cClientHandle *) {}
void cWorld::BroadcastEntityMetadata(const cEntity &, const cClientHandle *) {}
void cWorld::BroadcastEntityPosition(const cEntity &, const cClientHandle *) {}
void cWorld::BroadcastEntityVelocity(const cEntity &, const cClientHandle *) {}
void cWorld::BroadcastLeashEntity(const cEntity &, const cEntity &) {}
void cWorld::BroadcastParticleEffect(const AString &, Vector3f, Vector3f, float, int, const cClientHandle *) {}
void cWorld::BroadcastParticleEffect(const AString &, Vector3f, Vector3f, float, int, std::array<int, 2>, const cClientHandle *) {}
void cWorld::BroadcastPlayerListAddPlayer(const cPlayer &, const cClientHandle *) {}
void cWorld::BroadcastPlayerListHeaderFooter(const cCompositeChat &, const cCompositeChat &) {}
void cWorld::BroadcastPlayerListRemovePlayer(const cPlayer &, const cClientHandle *) {}
void cWorld::BroadcastPlayerListUpdateDisplayName(const cPlayer &, const AString &, const cClientHandle *) {}
void cWorld::BroadcastPlayerListUpdateGameMode(const cPlayer &, const cClientHandle *) {}
void cWorld::BroadcastPlayerListUpdatePing() {}
void cWorld::BroadcastRemoveEntityEffect(const cEntity &, int, const cClientHandle *) {}
void cWorld::BroadcastScoreboardObjective(const AString &, const AString &, Byte) {}
void cWorld::BroadcastScoreUpdate(const AString &, const AString &, cObjective::Score, Byte) {}
void cWorld::BroadcastSoundEffect(const AString &, Vector3d, float, float, const cClientHandle *) {}
void cWorld::BroadcastSoundParticleEffect(const EffectID, Vector3i, int, const cClientHandle *) {}
void cWorld::BroadcastSpawnEntity(cEntity &, const cClientHandle *) {}
void cWorld::BroadcastThunderbolt(Vector3i, const cClientHandle *) {}
void cWorld::BroadcastTimeUpdate(const cClientHandle *) {}
void cWorld::BroadcastUnleashEntity(const cEntity &) {}
void cWorld::BroadcastWeather(eWeather, const cClientHandle *) {}
void cWorld::DoExplosionAt(double, double, double, double, bool, eExplosionSource, void *) {}
bool cWorld::DoWithBlockEntityAt(Vector3i, cBlockEntityCallback) { return false; }
bool cWorld::ForEachChunkInRect(int, int, int, int, cChunkDataCallback &) { return true; }
bool cWorld::ForEachEntityInBox(const cBoundingBox &, cEntityCallback) { return true; }
std::optional<int> cWorld::GetHeight(int, int) { return std::nullopt; }
cTickTime cWorld::GetTimeOfDay(void) const { return cTickTime(0); }
cTickTimeLong cWorld::GetWorldAge(void) const { return cTickTimeLong(0); }
bool cWorld::IsWeatherWetAt(int, int) { return false; }
bool cWorld::IsWeatherWetAtXYZ(Vector3i) { return false; }
void cWorld::SendBlockTo(int, int, int, const cPlayer &) {}
void cWorld::SetTimeOfDay(cTickTime) {}
UInt32 cWorld::SpawnExperienceOrb(Vector3d, int) { return 0; }
void cWorld::SpawnItemPickups(const cItems &, Vector3d, double, bool) {}
void cWorld::SpawnItemPickups(const cItems &, Vector3d, Vector3d, bool) {}
UInt32 cWorld::SpawnItemPickup(Vector3d, const cItem &, Vector3f, int, bool) { return 0; }
UInt32 cWorld::SpawnMob(double, double, double, eMonsterType, bool) { return 0; }
std::vector<UInt32> cWorld::SpawnSplitExperienceOrbs(Vector3d, int) { return {}; }
void cWorld::WakeUpSimulators(Vector3i) {}
bool cWorld::WriteBlockArea(cBlockArea &, int, int, int, int) { return false; }

cEntity::cEntity(eEntityType a_EntityType, Vector3d a_Pos, float a_Width, float a_Height) :
	m_UniqueID(1),
	m_Health(20),
	m_MaxHealth(20),
	m_AttachedTo(nullptr),
	m_Attachee(nullptr),
	m_bDirtyHead(false),
	m_bDirtyOrientation(false),
	m_bHasSentNoSpeed(true),
	m_bOnGround(true),
	m_Gravity(-9.81f),
	m_AirDrag(0.02f),
	m_LastSentPosition(a_Pos),
	m_LastPosition(a_Pos),
	m_EntityType(a_EntityType),
	m_World(nullptr),
	m_IsFireproof(false),
	m_TicksSinceLastBurnDamage(0),
	m_TicksSinceLastLavaDamage(0),
	m_TicksSinceLastFireDamage(0),
	m_TicksLeftBurning(0),
	m_TicksSinceLastVoidDamage(0),
	m_IsInFire(false),
	m_IsInLava(false),
	m_IsInWater(false),
	m_IsHeadInWater(false),
	m_AirLevel(MAX_AIR_LEVEL),
	m_AirTickTimer(DROWNING_TICKS),
	m_TicksAlive(0),
	m_IsTicking(false),
	m_IsDestroyed(false),
	m_ParentChunk(nullptr),
	m_HeadYaw(0),
	m_RotX(0),
	m_RotY(0),
	m_RotZ(0),
	m_Position(a_Pos),
	m_WaterSpeed(0, 0, 0),
	m_Speed(0, 0, 0),
	m_Mass(1.0),
	m_Width(a_Width),
	m_Height(a_Height),
	m_InvulnerableTicks(0)
{
}

cEntity * cEntity::GetAttached() { return m_AttachedTo; }
bool cEntity::IsOrientationDirty() const { return false; }
void cEntity::SetPitch(double a_Pitch) { m_RotY.store(a_Pitch, std::memory_order_relaxed); }
void cEntity::SetPosition(const Vector3d & a_Pos) { m_Position = a_Pos; }
void cEntity::SetYaw(double a_Yaw) { m_RotX.store(a_Yaw, std::memory_order_relaxed); }
void cEntity::OnAddToWorld(cWorld &) {}
void cEntity::OnRemoveFromWorld(cWorld &) {}
bool cEntity::IsA(const char *) const { return false; }
const char * cEntity::GetClass(void) const { return "cEntity"; }
const char * cEntity::GetParentClass(void) const { return ""; }
void cEntity::HandleSpeedFromAttachee(float, float) {}
bool cEntity::DoTakeDamage(TakeDamageInfo &) { return false; }
int cEntity::GetRawDamageAgainst(const cEntity &) { return 0; }
bool cEntity::ArmorCoversAgainst(eDamageType) { return false; }
float cEntity::GetArmorCoverAgainst(const cEntity *, eDamageType, int) { return 0.0f; }
float cEntity::GetEnchantmentCoverAgainst(const cEntity *, eDamageType, int) { return 0.0f; }
float cEntity::GetEnchantmentBlastKnockbackReduction() { return 0.0f; }
double cEntity::GetKnockbackAmountAgainst(const cEntity &) { return 0.0; }
void cEntity::ApplyArmorDamage(int) {}
void cEntity::KilledBy(TakeDamageInfo &) {}
void cEntity::Heal(int) {}
void cEntity::Tick(std::chrono::milliseconds, cChunk &) {}
void cEntity::HandlePhysics(std::chrono::milliseconds, cChunk &) {}
void cEntity::TickBurning(cChunk &) {}
void cEntity::DetectCacti(void) {}
void cEntity::DetectMagma(void) {}
bool cEntity::DetectPortal(void) { return false; }
void cEntity::TickInVoid(cChunk &) {}
void cEntity::OnStartedBurning(void) {}
void cEntity::OnFinishedBurning(void) {}
void cEntity::TeleportToEntity(cEntity &) {}
void cEntity::TeleportToCoords(double, double, double) {}
void cEntity::BroadcastMovementUpdate(const cClientHandle *) {}
void cEntity::SetSwimState(cChunk &) {}
void cEntity::HandleAir(void) {}
void cEntity::OnDetach(void) {}
void cEntity::ResetPosition(Vector3d) {}

cPawn::cPawn(eEntityType a_EntityType, float a_Width, float a_Height) :
	Super(a_EntityType, Vector3d(0, 64, 0), a_Width, a_Height),
	m_EntityEffects(),
	m_LastGroundHeight(0),
	m_bTouchGround(true)
{
}

void cPawn::Tick(std::chrono::milliseconds, cChunk &) {}
void cPawn::KilledBy(TakeDamageInfo &) {}
bool cPawn::IsFireproof(void) const { return false; }
bool cPawn::IsInvisible() const { return false; }
void cPawn::HandleAir(void) {}
void cPawn::HandleFalling(void) {}
void cPawn::OnRemoveFromWorld(cWorld &) {}
void cPawn::ResetPosition(Vector3d) {}

cInventory::cInventory(cPlayer & a_Owner) :
	m_ArmorSlots(1, invArmorCount),
	m_InventorySlots(9, 3),
	m_HotbarSlots(9, 1),
	m_ShieldSlots(1, invShieldCount),
	m_EquippedSlotNum(0),
	m_Owner(a_Owner)
{
}

const cItem & cInventory::GetEquippedItem(void) const
{
	static const cItem Empty;
	return Empty;
}

const cItem & cInventory::GetShieldSlot(void) const
{
	static const cItem Empty;
	return Empty;
}

void cInventory::OnSlotChanged(cItemGrid *, int) {}

cPlayer::BodyStanceStanding::BodyStanceStanding(cPlayer &) {}

cPlayer::cPlayer(const std::shared_ptr<cClientHandle> & a_Client) :
	Super(etPlayer, 0.6f, 1.8f),
	m_BodyStance(BodyStanceStanding(*this)),
	m_Inventory(*this),
	m_EnderChestContents(9, 3),
	m_CurrentWindow(nullptr),
	m_InventoryWindow(nullptr),
	m_GameMode(gmSurvival),
	m_ClientHandle(a_Client),
	m_PlayerName("FuzzPlayer"),
	m_NormalMaxSpeed(1.0),
	m_SprintingMaxSpeed(1.3),
	m_FlyingMaxSpeed(1.0),
	m_IsChargingBow(false),
	m_IsFishing(false),
	m_IsFlightCapable(false),
	m_IsFlying(false),
	m_IsFrozen(false),
	m_IsLeftHanded(false),
	m_IsManuallyFrozen(false),
	m_IsRespawnPointForced(false),
	m_IsTeleporting(false),
	m_IsVisible(true),
	m_EatingFinishTick(-1),
	m_LifetimeTotalXp(0),
	m_CurrentXp(0),
	m_EnchantmentSeed(0),
	m_BowCharge(0),
	m_FloaterID(0),
	m_Team(nullptr),
	m_Spectating(nullptr),
	m_TicksUntilNextSave(0),
	m_SkinParts(0)
{
}

cPlayer::~cPlayer() {}
void cPlayer::AwardAchievement(CustomStatistic) {}
eGameMode cPlayer::GetEffectiveGameMode(void) const { return m_GameMode; }
const AString & cPlayer::GetName(void) const { static const AString Name("FuzzPlayer"); return Name; }
AString cPlayer::GetPlayerListName(void) const { return "FuzzPlayer"; }
const cUUID & cPlayer::GetUUID(void) const { static const cUUID U; return U; }
int cPlayer::GetXpLevel(void) const { return 0; }
float cPlayer::GetXpPercentage(void) const { return 0.0f; }
bool cPlayer::HasPermission(const AString &) const { return false; }
bool cPlayer::IsGameModeCreative(void) const { return false; }
bool cPlayer::IsGameModeSpectator(void) const { return false; }
bool cPlayer::IsLeftHanded(void) const { return m_IsLeftHanded; }
void cPlayer::SendMessageInfo(const AString &) {}
void cPlayer::SetLeftHanded(bool a_Left) { m_IsLeftHanded = a_Left; }
void cPlayer::SetSkinParts(int a_Parts) { m_SkinParts = a_Parts; }
bool cPlayer::IsCrouched(void) const { return false; }
bool cPlayer::IsSprinting(void) const { return false; }
void cPlayer::ApplyArmorDamage(int) {}
void cPlayer::BroadcastMovementUpdate(const cClientHandle *) {}
bool cPlayer::DoTakeDamage(TakeDamageInfo &) { return false; }
float cPlayer::GetEnchantmentBlastKnockbackReduction() { return 0.0f; }
bool cPlayer::IsElytraFlying(void) const { return false; }
bool cPlayer::IsInvisible() const { return false; }
void cPlayer::OnAddToWorld(cWorld &) {}
void cPlayer::OnDetach() {}
void cPlayer::OnRemoveFromWorld(cWorld &) {}
void cPlayer::SpawnOn(cClientHandle &) {}
void cPlayer::Tick(std::chrono::milliseconds, cChunk &) {}
void cPlayer::Heal(int) {}
void cPlayer::KilledBy(TakeDamageInfo &) {}
void cPlayer::Killed(const cEntity &, eDamageType) {}
void cPlayer::TeleportToCoords(double, double, double) {}

void cBoat::UpdatePaddles(bool, bool) {}

const AString & cCommandBlockEntity::GetCommand(void) const { static const AString S; return S; }
const AString & cCommandBlockEntity::GetLastOutput(void) const { static const AString S; return S; }
NIBBLETYPE cCommandBlockEntity::GetResult(void) const { return 0; }

cEntityEffect::eType cEntityEffect::GetPotionEffectType(short) { return effNoEffect; }
short cEntityEffect::GetPotionEffectIntensity(short) { return 0; }

int cHorse::GetHorseArmour(void) const { return 0; }
UInt32 cHorseWindow::GetHorseID(void) const { return 0; }

__attribute__((weak)) const cItemHandler & cItemHandler::For(int)
{
	static constexpr cItemHandler DefaultHandler(0);
	return DefaultHandler;
}
bool cItemHandler::OnItemUse(cWorld *, cPlayer *, cBlockPluginInterface &, const cItem &, const Vector3i, eBlockFace) const { return false; }
bool cItemHandler::OnDiggingBlock(cWorld *, cPlayer *, const cItem &, const Vector3i, eBlockFace) const { return false; }
bool cItemHandler::IsFood(void) const { return false; }
bool cItemHandler::IsDrinkable(short) const { return false; }
bool cItemHandler::IsPlaceable(void) const { return false; }
bool cItemHandler::CanRepairWithRawMaterial(short) const { return false; }
bool cItemHandler::CanHarvestBlock(BLOCKTYPE) const { return false; }
float cItemHandler::GetBlockBreakingStrength(BLOCKTYPE) const { return 1.0f; }
bool cItemHandler::CommitPlacement(cPlayer &, const cItem &, Vector3i, eBlockFace, Vector3i) const { return false; }
void cItemHandler::OnEntityAttack(cPlayer *, cEntity *) const {}
void cItemHandler::OnFoodEaten(cWorld *, cPlayer *, cItem *) const {}
short cItemHandler::GetDurabilityLossByAction(eDurabilityLostAction) const { return 0; }
char cItemHandler::GetMaxStackSize(void) const { return 64; }
cItemHandler::FoodInfo cItemHandler::GetFoodInfo(const cItem *) const { return FoodInfo(0, 0.0); }
bool cItemHandler::EatItem(cPlayer *, cItem *) const { return false; }

AString cMonster::MobTypeToVanillaName(eMonsterType) { return "pig"; }
AString cMonster::MobTypeToVanillaNBT(eMonsterType) { return "Pig"; }
eMonsterType cMonster::StringToMobType(const AString &) { return mtInvalidType; }

__attribute__((weak)) int cWindow::GetNumSlots(void) const { return 0; }
__attribute__((weak)) void cWindow::GetSlots(cPlayer &, cItems &) const {}
__attribute__((weak)) const AString cWindow::GetWindowTypeName(void) const { return "minecraft:chest"; }
void cClientHandle::SendChunkData(int, int, ContiguousByteBufferView a_Data)
{
	if (g_TraceEnabled)
	{
		g_Trace.OutboundBytes.assign(a_Data.data(), a_Data.size());
	}
}

