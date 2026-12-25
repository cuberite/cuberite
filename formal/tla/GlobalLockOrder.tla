--------------------------- MODULE GlobalLockOrder ---------------------------
(*
 * TLA+ model of Cuberite's global mutex lock-order graph across all subsystems:
 *   Server_CSClients, World_CSChunks, PluginManager_CS, PluginLua_CS,
 *   WebAdmin_CS, TemplateScript_CS, Client_CSState, Client_CSOutgoing,
 *   Client_CSProtocolIn, Scoreboard_CSObjectives, Scoreboard_CSTeams,
 *   TCPLink_CS, TCPLink_CSTls, UDPEndpoint_CS, LibEvent_Lock.
 *
 * Models concurrent threads (ServerTick, WorldTick, WebAdmin, LibEvent, RCON,
 * ServerShutdown) taking real lock sequences observed in Cuberite, and checks
 * general transitive-closure deadlock freedom:
 *     NoDeadlockCycle == ~\E t \in Threads : WaitReachable(t, t)
 * (detects cycles of ANY length 2..Cardinality(Threads), not just 2- or 3-cycles).
 *
 * MODEL_FIXED = FALSE reproduces real AB-BA deadlocks fixed during this audit:
 *   - cServer::TickClients() holding Server_CSClients across PluginLua_CS
 *   - cServer::Shutdown() holding Server_CSClients across Destroy() -> Client_CSState/Outgoing
 *   - cChunkMap::AddEntity() / UnloadUnusedChunks() holding World_CSChunks across PluginLua_CS
 * MODEL_FIXED = TRUE verifies strict global acyclicity across all 6 concurrent roles.
 *)

EXTENDS Naturals, FiniteSets

CONSTANTS
    MODEL_FIXED

Locks == {
    "Server_CSClients",
    "World_CSChunks",
    "PluginManager_CS",
    "PluginLua_CS",
    "WebAdmin_CS",
    "TemplateScript_CS",
    "Client_CSState",
    "Client_CSOutgoing",
    "Client_CSProtocolIn",
    "Scoreboard_CSObjectives",
    "Scoreboard_CSTeams",
    "TCPLink_CS",
    "TCPLink_CSTls",
    "UDPEndpoint_CS",
    "LibEvent_Lock"
}

Threads == {"ServerTick", "WorldTick", "WebAdmin", "LibEvent", "RCON", "ServerShutdown"}

VARIABLES
    owner,    \* [Locks -> Threads \cup {"NONE"}]
    pc,       \* [Threads -> Nat]
    waiting   \* [Threads -> Locks \cup {"NONE"}]

vars == <<owner, pc, waiting>>

Init ==
    /\ owner = [l \in Locks |-> "NONE"]
    /\ pc = [t \in Threads |-> 0]
    /\ waiting = [t \in Threads |-> "NONE"]

Acquire(t, l, nextPC) ==
    IF owner[l] = "NONE" \/ owner[l] = t
    THEN /\ owner' = [owner EXCEPT ![l] = t]
         /\ pc' = [pc EXCEPT ![t] = nextPC]
         /\ waiting' = [waiting EXCEPT ![t] = "NONE"]
    ELSE /\ waiting' = [waiting EXCEPT ![t] = l]
         /\ UNCHANGED <<owner, pc>>

Release(t, l, nextPC) ==
    /\ owner[l] = t
    /\ owner' = [owner EXCEPT ![l] = "NONE"]
    /\ pc' = [pc EXCEPT ![t] = nextPC]
    /\ waiting' = [waiting EXCEPT ![t] = "NONE"]

-----------------------------------------------------------------------------
(* Thread 1: ServerTick -> TickClients -> ProcessProtocolIn -> CallHookLogin -> Lua *)
ServerTickStep ==
    IF ~MODEL_FIXED THEN
        \/ (pc["ServerTick"] = 0 /\ Acquire("ServerTick", "Server_CSClients", 1))
        \/ (pc["ServerTick"] = 1 /\ Acquire("ServerTick", "Client_CSProtocolIn", 2))
        \/ (pc["ServerTick"] = 2 /\ Acquire("ServerTick", "PluginManager_CS", 3))
        \/ (pc["ServerTick"] = 3 /\ Release("ServerTick", "PluginManager_CS", 4))
        \/ (pc["ServerTick"] = 4 /\ Acquire("ServerTick", "PluginLua_CS", 5))
        \/ (pc["ServerTick"] = 5 /\ Release("ServerTick", "PluginLua_CS", 6))
        \/ (pc["ServerTick"] = 6 /\ Release("ServerTick", "Client_CSProtocolIn", 7))
        \/ (pc["ServerTick"] = 7 /\ Release("ServerTick", "Server_CSClients", 0))
    ELSE
        \/ (pc["ServerTick"] = 0 /\ Acquire("ServerTick", "Server_CSClients", 1))
        \/ (pc["ServerTick"] = 1 /\ Release("ServerTick", "Server_CSClients", 2))
        \/ (pc["ServerTick"] = 2 /\ Acquire("ServerTick", "Client_CSProtocolIn", 3))
        \/ (pc["ServerTick"] = 3 /\ Acquire("ServerTick", "PluginManager_CS", 4))
        \/ (pc["ServerTick"] = 4 /\ Release("ServerTick", "PluginManager_CS", 5))
        \/ (pc["ServerTick"] = 5 /\ Acquire("ServerTick", "PluginLua_CS", 6))
        \/ (pc["ServerTick"] = 6 /\ Release("ServerTick", "PluginLua_CS", 7))
        \/ (pc["ServerTick"] = 7 /\ Release("ServerTick", "Client_CSProtocolIn", 0))

(* Thread 2: WorldTick -> AddEntity / UnloadUnusedChunks / ChunkStay + Lua hook -> Scoreboard / ChunkMap / Send *)
WorldTickStep ==
    IF ~MODEL_FIXED THEN
        \* Pre-fix:
        \*   (a) AddEntity / UnloadUnusedChunks / cLuaChunkStay held World_CSChunks while calling PluginLua_CS!
        \*   (b) Scoreboard RegisterObjective/RemoveObjective/AddPlayerScore held Scoreboard_CSObjectives
        \*       while calling Broadcast* -> ForEachPlayer -> World_CSChunks!
        \/ (pc["WorldTick"] = 0 /\ Acquire("WorldTick", "World_CSChunks", 1))
        \/ (pc["WorldTick"] = 1 /\ Acquire("WorldTick", "PluginLua_CS", 2))
        \/ (pc["WorldTick"] = 2 /\ Release("WorldTick", "PluginLua_CS", 3))
        \/ (pc["WorldTick"] = 3 /\ Release("WorldTick", "World_CSChunks", 4))
        \/ (pc["WorldTick"] = 4 /\ Acquire("WorldTick", "Scoreboard_CSObjectives", 5))
        \/ (pc["WorldTick"] = 5 /\ Acquire("WorldTick", "World_CSChunks", 6))
        \/ (pc["WorldTick"] = 6 /\ Release("WorldTick", "World_CSChunks", 7))
        \/ (pc["WorldTick"] = 7 /\ Release("WorldTick", "Scoreboard_CSObjectives", 0))
    ELSE
        \* Fixed:
        \*   - AddEntity, UnloadUnusedChunks, SetChunkData/AddChunkStay/DelChunkStay release World_CSChunks
        \*     BEFORE calling PluginLua_CS (cLuaChunkStay::Disable / OnDisabled).
        \*   - Scoreboard RegisterObjective/RemoveObjective/AddPlayerScore release Scoreboard_CSObjectives
        \*     BEFORE calling Broadcast* -> ForEachPlayer -> World_CSChunks.
        \/ (pc["WorldTick"] = 0 /\ Acquire("WorldTick", "World_CSChunks", 1))
        \/ (pc["WorldTick"] = 1 /\ Release("WorldTick", "World_CSChunks", 2))
        \/ (pc["WorldTick"] = 2 /\ Acquire("WorldTick", "PluginLua_CS", 3))
        \/ (pc["WorldTick"] = 3 /\ Acquire("WorldTick", "Server_CSClients", 4))
        \/ (pc["WorldTick"] = 4 /\ Release("WorldTick", "Server_CSClients", 5))
        \/ (pc["WorldTick"] = 5 /\ Acquire("WorldTick", "Scoreboard_CSObjectives", 6))
        \/ (pc["WorldTick"] = 6 /\ Acquire("WorldTick", "Scoreboard_CSTeams", 7))
        \/ (pc["WorldTick"] = 7 /\ Release("WorldTick", "Scoreboard_CSTeams", 8))
        \/ (pc["WorldTick"] = 8 /\ Release("WorldTick", "Scoreboard_CSObjectives", 9))
        \/ (pc["WorldTick"] = 9 /\ Acquire("WorldTick", "World_CSChunks", 10))
        \/ (pc["WorldTick"] = 10 /\ Release("WorldTick", "World_CSChunks", 11))
        \/ (pc["WorldTick"] = 11 /\ Acquire("WorldTick", "Client_CSOutgoing", 12))
        \/ (pc["WorldTick"] = 12 /\ Acquire("WorldTick", "TCPLink_CS", 13))
        \/ (pc["WorldTick"] = 13 /\ Release("WorldTick", "TCPLink_CS", 14))
        \/ (pc["WorldTick"] = 14 /\ Acquire("WorldTick", "TCPLink_CSTls", 15))
        \/ (pc["WorldTick"] = 15 /\ Release("WorldTick", "TCPLink_CSTls", 16))
        \/ (pc["WorldTick"] = 16 /\ Release("WorldTick", "Client_CSOutgoing", 17))
        \/ (pc["WorldTick"] = 17 /\ Release("WorldTick", "PluginLua_CS", 0))

(* Thread 3: WebAdmin HTTP -> TemplateScript -> WebAdmin_CS -> PluginLua_CS -> World_CSChunks -> Scoreboard_CSObjectives / WebAdmin_CS *)
WebAdminStep ==
    \/ (pc["WebAdmin"] = 0 /\ Acquire("WebAdmin", "TemplateScript_CS", 1))
    \/ (pc["WebAdmin"] = 1 /\ Acquire("WebAdmin", "WebAdmin_CS", 2))
    \/ (pc["WebAdmin"] = 2 /\ Release("WebAdmin", "WebAdmin_CS", 3))
    \/ (pc["WebAdmin"] = 3 /\ Acquire("WebAdmin", "PluginLua_CS", 4))
    \/ (pc["WebAdmin"] = 4 /\ Acquire("WebAdmin", "World_CSChunks", 5))
    \/ (pc["WebAdmin"] = 5 /\ Acquire("WebAdmin", "Scoreboard_CSObjectives", 6))
    \/ (pc["WebAdmin"] = 6 /\ Release("WebAdmin", "Scoreboard_CSObjectives", 7))
    \/ (pc["WebAdmin"] = 7 /\ Release("WebAdmin", "World_CSChunks", 8))
    \/ (pc["WebAdmin"] = 8 /\ Acquire("WebAdmin", "WebAdmin_CS", 9))
    \/ (pc["WebAdmin"] = 9 /\ Release("WebAdmin", "WebAdmin_CS", 10))
    \/ (pc["WebAdmin"] = 10 /\ Release("WebAdmin", "PluginLua_CS", 11))
    \/ (pc["WebAdmin"] = 11 /\ Release("WebAdmin", "TemplateScript_CS", 0))

(* Thread 4: LibEvent I/O callback -> UDPEndpoint / TCPLink / TCPLink_CSTls / Client_CSState / Client_CSOutgoing *)
LibEventStep ==
    \/ (pc["LibEvent"] = 0 /\ Acquire("LibEvent", "LibEvent_Lock", 1))
    \/ (pc["LibEvent"] = 1 /\ Acquire("LibEvent", "UDPEndpoint_CS", 2))
    \/ (pc["LibEvent"] = 2 /\ Release("LibEvent", "UDPEndpoint_CS", 3))
    \/ (pc["LibEvent"] = 3 /\ Acquire("LibEvent", "Client_CSState", 4))
    \/ (pc["LibEvent"] = 4 /\ Release("LibEvent", "Client_CSState", 5))
    \/ (pc["LibEvent"] = 5 /\ Acquire("LibEvent", "Client_CSOutgoing", 6))
    \/ (pc["LibEvent"] = 6 /\ Acquire("LibEvent", "TCPLink_CS", 7))
    \/ (pc["LibEvent"] = 7 /\ Release("LibEvent", "TCPLink_CS", 8))
    \/ (pc["LibEvent"] = 8 /\ Acquire("LibEvent", "TCPLink_CSTls", 9))
    \/ (pc["LibEvent"] = 9 /\ Release("LibEvent", "TCPLink_CSTls", 10))
    \/ (pc["LibEvent"] = 10 /\ Release("LibEvent", "Client_CSOutgoing", 11))
    \/ (pc["LibEvent"] = 11 /\ Release("LibEvent", "LibEvent_Lock", 0))

(* Thread 5: RCON / Console command -> PluginLua_CS -> Server_CSClients / Client_CSState / UDPEndpoint::Close *)
RCONStep ==
    \/ (pc["RCON"] = 0 /\ Acquire("RCON", "PluginLua_CS", 1))
    \/ (pc["RCON"] = 1 /\ Acquire("RCON", "Server_CSClients", 2))
    \/ (pc["RCON"] = 2 /\ Release("RCON", "Server_CSClients", 3))
    \/ (pc["RCON"] = 3 /\ Acquire("RCON", "Client_CSState", 4))
    \/ (pc["RCON"] = 4 /\ Release("RCON", "Client_CSState", 5))
    \/ (pc["RCON"] = 5 /\ Acquire("RCON", "UDPEndpoint_CS", 6))
    \/ (pc["RCON"] = 6 /\ Release("RCON", "UDPEndpoint_CS", 7))
    \* UDPEndpoint::Close releases UDPEndpoint_CS BEFORE calling event_free (LibEvent_Lock)!
    \/ (pc["RCON"] = 7 /\ Acquire("RCON", "LibEvent_Lock", 8))
    \/ (pc["RCON"] = 8 /\ Release("RCON", "LibEvent_Lock", 9))
    \/ (pc["RCON"] = 9 /\ Release("RCON", "PluginLua_CS", 0))

(* Thread 6: Server::Shutdown -> snapshot/release Server_CSClients -> Client->Destroy() *)
ServerShutdownStep ==
    IF ~MODEL_FIXED THEN
        \* Pre-fix: held Server_CSClients across Client->Destroy() -> Client_CSState & Client_CSOutgoing!
        \/ (pc["ServerShutdown"] = 0 /\ Acquire("ServerShutdown", "Server_CSClients", 1))
        \/ (pc["ServerShutdown"] = 1 /\ Acquire("ServerShutdown", "Client_CSState", 2))
        \/ (pc["ServerShutdown"] = 2 /\ Release("ServerShutdown", "Client_CSState", 3))
        \/ (pc["ServerShutdown"] = 3 /\ Acquire("ServerShutdown", "Client_CSOutgoing", 4))
        \/ (pc["ServerShutdown"] = 4 /\ Release("ServerShutdown", "Client_CSOutgoing", 5))
        \/ (pc["ServerShutdown"] = 5 /\ Release("ServerShutdown", "Server_CSClients", 0))
    ELSE
        \* Fixed: swaps m_Clients out and releases Server_CSClients BEFORE calling Destroy()!
        \/ (pc["ServerShutdown"] = 0 /\ Acquire("ServerShutdown", "Server_CSClients", 1))
        \/ (pc["ServerShutdown"] = 1 /\ Release("ServerShutdown", "Server_CSClients", 2))
        \/ (pc["ServerShutdown"] = 2 /\ Acquire("ServerShutdown", "Client_CSState", 3))
        \/ (pc["ServerShutdown"] = 3 /\ Release("ServerShutdown", "Client_CSState", 4))
        \/ (pc["ServerShutdown"] = 4 /\ Acquire("ServerShutdown", "Client_CSOutgoing", 5))
        \/ (pc["ServerShutdown"] = 5 /\ Release("ServerShutdown", "Client_CSOutgoing", 6))
        \/ (pc["ServerShutdown"] = 6 /\ Acquire("ServerShutdown", "TCPLink_CS", 7))
        \/ (pc["ServerShutdown"] = 7 /\ Release("ServerShutdown", "TCPLink_CS", 0))

Next ==
    \/ ServerTickStep
    \/ WorldTickStep
    \/ WebAdminStep
    \/ LibEventStep
    \/ RCONStep
    \/ ServerShutdownStep

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
(* General Transitive-Closure Deadlock-Freedom Invariant (cycles of ANY length 2..N) *)

WaitsOn(t1, t2) ==
    /\ waiting[t1] /= "NONE"
    /\ owner[waiting[t1]] = t2
    /\ t1 /= t2

RECURSIVE ReachInSteps(_, _, _)
ReachInSteps(a, b, k) ==
    IF k = 1 THEN WaitsOn(a, b)
    ELSE WaitsOn(a, b) \/ (\E m \in Threads : WaitsOn(a, m) /\ ReachInSteps(m, b, k - 1))

NoDeadlockCycle ==
    ~\E t \in Threads : ReachInSteps(t, t, Cardinality(Threads))

=============================================================================
