--------------------------- MODULE ClientHandleLifecycle ---------------------------
(*
 * TLA+ model of full cClientHandle + ProtocolRecognizer + cForgeHandshake +
 * cServer -> cWorld handoff lifecycle, ProcessProtocolOut vs Destroy ordering,
 * and multi-step FinishAuthenticate teardown.
 *
 * Starts at csConnected and models:
 *   1. ProtocolThread / AuthThread:
 *        csConnected -> HandleLoginStart/SetUsername -> csAuthenticating ->
 *        Authenticate() -> optional cForgeHandshake (ClientHello -> ModList -> Ack -> Complete) ->
 *        FinishAuthenticate() -> csDownloadingWorld -> CreatePlayer -> World Initialize
 *        (multi-step Initialize() failure teardown so NetSocketClosed can interleave!)
 *   2. NetThread: SocketClosed() / Kick() / PacketError() / Destroy() (with outgoing send)
 *   3. WorldThread: ProcessProtocolOut() (outgoing send) + OnRemoveFromWorld()
 *
 * MODEL_FIXED = FALSE reproduces pre-fix bugs:
 *   - m_Username race
 *   - ghost TAB/playerCount on Initialize failure
 *   - Join after early Destroy
 *   - NetSocketClosed interleaving between m_Player = nullptr and m_HasAuthenticated = false
 *   - ProcessProtocolOut releasing m_CSOutgoingData before Link->Send, reordering AES ciphertext vs Destroy
 * MODEL_FIXED = TRUE verifies all 7 safety invariants AND CHECK_DEADLOCK = TRUE!
 *)

EXTENDS Naturals

CONSTANTS
    MODEL_FIXED

VARIABLES
    state,               \* "Connected" | "Authenticating" | "DownloadingWorld" | "Destroyed"
    forgePhase,          \* "None" | "ClientHello" | "ModList" | "Complete"
    isForgeClient,       \* Nondeterministic: vanilla or Forge client
    hasAuthenticated,    \* m_HasAuthenticated atomic bool
    hasPlayer,           \* m_Player != nullptr
    inWorld,             \* Player added to cWorld entity list
    movedFromServer,     \* ClientMovedToWorld() called

    authPC,
    netPC,
    worldPC,

    writingUsername,
    readingUsername,

    joinedHookCount,
    disconnectHookCount,
    destroyedHookCount,
    tabEntryActive,
    playerCountDelta,
    initFailed,

    \* Fine-grained teardown & outgoing ciphertext ordering trackers:
    disconnectWithNullPlayer,
    outLockOwner,        \* "NONE" | "World" | "Net" (m_CSOutgoingData)
    outSendInFlight,     \* World thread has encrypted data pending Link->Send
    ciphertextReordered  \* Set TRUE if Net thread sends encrypted disconnect while World send is in flight

vars == <<
    state, forgePhase, isForgeClient, hasAuthenticated, hasPlayer, inWorld, movedFromServer,
    authPC, netPC, worldPC,
    writingUsername, readingUsername,
    joinedHookCount, disconnectHookCount, destroyedHookCount,
    tabEntryActive, playerCountDelta, initFailed,
    disconnectWithNullPlayer, outLockOwner, outSendInFlight, ciphertextReordered
>>

Init ==
    /\ state = "Connected"
    /\ forgePhase = "None"
    /\ isForgeClient \in {FALSE, TRUE}
    /\ hasAuthenticated = FALSE
    /\ hasPlayer = FALSE
    /\ inWorld = FALSE
    /\ movedFromServer = FALSE
    /\ authPC = "Connected"
    /\ netPC = "Idle"
    /\ worldPC = "Idle"
    /\ writingUsername = FALSE
    /\ readingUsername = FALSE
    /\ joinedHookCount = 0
    /\ disconnectHookCount = 0
    /\ destroyedHookCount = 0
    /\ tabEntryActive = FALSE
    /\ playerCountDelta = 0
    /\ initFailed = FALSE
    /\ disconnectWithNullPlayer = FALSE
    /\ outLockOwner = "NONE"
    /\ outSendInFlight = FALSE
    /\ ciphertextReordered = FALSE

-----------------------------------------------------------------------------
(* Protocol / Auth / ForgeHandshake Thread *)

\* Step 0: ProtocolRecognizer -> HandleLoginStart -> SetUsername under m_CSState
LoginBeginSetUsername ==
    /\ authPC = "Connected"
    /\ IF state = "Connected"
       THEN /\ IF MODEL_FIXED THEN ~readingUsername ELSE TRUE
            /\ writingUsername' = TRUE
            /\ authPC' = "LoginEndSetUsername"
       ELSE /\ writingUsername' = FALSE
            /\ authPC' = "Done"
    /\ UNCHANGED <<state, forgePhase, isForgeClient, hasAuthenticated, hasPlayer, inWorld,
                   movedFromServer, netPC, worldPC, readingUsername, joinedHookCount,
                   disconnectHookCount, destroyedHookCount, tabEntryActive,
                   playerCountDelta, initFailed, disconnectWithNullPlayer,
                   outLockOwner, outSendInFlight, ciphertextReordered>>

LoginEndSetUsername ==
    /\ authPC = "LoginEndSetUsername"
    /\ writingUsername' = FALSE
    /\ IF state = "Connected"
       THEN /\ state' = "Authenticating"
            /\ authPC' = "StartAuth"
       ELSE /\ state' = state
            /\ authPC' = "Done"
    /\ UNCHANGED <<forgePhase, isForgeClient, hasAuthenticated, hasPlayer, inWorld,
                   movedFromServer, netPC, worldPC, readingUsername, joinedHookCount,
                   disconnectHookCount, destroyedHookCount, tabEntryActive,
                   playerCountDelta, initFailed, disconnectWithNullPlayer,
                   outLockOwner, outSendInFlight, ciphertextReordered>>

\* Step 1: Authenticate() updates canonical m_Username under m_CSState
AuthBeginWriteUsername ==
    /\ authPC = "StartAuth"
    /\ IF state = "Authenticating"
       THEN /\ IF MODEL_FIXED THEN ~readingUsername ELSE TRUE
            /\ writingUsername' = TRUE
            /\ authPC' = "EndWriteUsername"
       ELSE /\ writingUsername' = FALSE
            /\ authPC' = "Done"
    /\ UNCHANGED <<state, forgePhase, isForgeClient, hasAuthenticated, hasPlayer, inWorld,
                   movedFromServer, netPC, worldPC, readingUsername, joinedHookCount,
                   disconnectHookCount, destroyedHookCount, tabEntryActive,
                   playerCountDelta, initFailed, disconnectWithNullPlayer,
                   outLockOwner, outSendInFlight, ciphertextReordered>>

AuthEndWriteUsername ==
    /\ authPC = "EndWriteUsername"
    /\ writingUsername' = FALSE
    /\ IF isForgeClient
       THEN /\ forgePhase' = "ClientHello"
            /\ authPC' = "ForgeHandshake"
       ELSE /\ forgePhase' = "Complete"
            /\ authPC' = "EnterFinishAuth"
    /\ UNCHANGED <<state, isForgeClient, hasAuthenticated, hasPlayer, inWorld,
                   movedFromServer, netPC, worldPC, readingUsername, joinedHookCount,
                   disconnectHookCount, destroyedHookCount, tabEntryActive,
                   playerCountDelta, initFailed, disconnectWithNullPlayer,
                   outLockOwner, outSendInFlight, ciphertextReordered>>

\* Optional cForgeHandshake phase transitions (may abort early on Destroy or invalid packet)
ForgeAdvanceToModList ==
    /\ authPC = "ForgeHandshake"
    /\ forgePhase = "ClientHello"
    /\ IF state = "Authenticating"
       THEN /\ forgePhase' = "ModList"
            /\ authPC' = "ForgeHandshake"
       ELSE /\ forgePhase' = forgePhase
            /\ authPC' = "Done"
    /\ UNCHANGED <<state, isForgeClient, hasAuthenticated, hasPlayer, inWorld,
                   movedFromServer, netPC, worldPC, writingUsername, readingUsername,
                   joinedHookCount, disconnectHookCount, destroyedHookCount,
                   tabEntryActive, playerCountDelta, initFailed, disconnectWithNullPlayer,
                   outLockOwner, outSendInFlight, ciphertextReordered>>

ForgeComplete ==
    /\ authPC = "ForgeHandshake"
    /\ forgePhase = "ModList"
    /\ IF state = "Authenticating"
       THEN /\ forgePhase' = "Complete"
            /\ authPC' = "EnterFinishAuth"
       ELSE /\ forgePhase' = forgePhase
            /\ authPC' = "Done"
    /\ UNCHANGED <<state, isForgeClient, hasAuthenticated, hasPlayer, inWorld,
                   movedFromServer, netPC, worldPC, writingUsername, readingUsername,
                   joinedHookCount, disconnectHookCount, destroyedHookCount,
                   tabEntryActive, playerCountDelta, initFailed, disconnectWithNullPlayer,
                   outLockOwner, outSendInFlight, ciphertextReordered>>

\* Step 2: FinishAuthenticate() advances state to DownloadingWorld
FinishAuthSetState ==
    /\ authPC = "EnterFinishAuth"
    /\ IF state = "Authenticating"
       THEN /\ state' = "DownloadingWorld"
            /\ authPC' = "CreatePlayer"
       ELSE /\ state' = state
            /\ authPC' = "Done"
    /\ UNCHANGED <<forgePhase, isForgeClient, hasAuthenticated, hasPlayer, inWorld,
                   movedFromServer, netPC, worldPC, writingUsername, readingUsername,
                   joinedHookCount, disconnectHookCount, destroyedHookCount,
                   tabEntryActive, playerCountDelta, initFailed, disconnectWithNullPlayer,
                   outLockOwner, outSendInFlight, ciphertextReordered>>

\* Step 3: std::make_unique<cPlayer> (succeed or throw on corrupt save)
FinishAuthCreatePlayerOk ==
    /\ authPC = "CreatePlayer"
    /\ hasPlayer' = TRUE
    /\ authPC' = "AfterCreatePlayer"
    /\ UNCHANGED <<state, forgePhase, isForgeClient, hasAuthenticated, inWorld,
                   movedFromServer, netPC, worldPC, writingUsername, readingUsername,
                   joinedHookCount, disconnectHookCount, destroyedHookCount,
                   tabEntryActive, playerCountDelta, initFailed, disconnectWithNullPlayer,
                   outLockOwner, outSendInFlight, ciphertextReordered>>

FinishAuthCreatePlayerThrow ==
    /\ authPC = "CreatePlayer"
    /\ authPC' = "Done"
    /\ UNCHANGED <<state, forgePhase, isForgeClient, hasAuthenticated, hasPlayer, inWorld,
                   movedFromServer, netPC, worldPC, writingUsername, readingUsername,
                   joinedHookCount, disconnectHookCount, destroyedHookCount,
                   tabEntryActive, playerCountDelta, initFailed, disconnectWithNullPlayer,
                   outLockOwner, outSendInFlight, ciphertextReordered>>

\* Step 4: Fire PlayerCreated + CallHookPlayerJoined + mark hasAuthenticated
FinishAuthJoin ==
    /\ authPC = "AfterCreatePlayer"
    /\ IF MODEL_FIXED /\ state = "Destroyed"
       THEN /\ hasPlayer' = FALSE
            /\ authPC' = "Done"
            /\ UNCHANGED <<playerCountDelta, joinedHookCount, hasAuthenticated, tabEntryActive>>
       ELSE /\ playerCountDelta' = playerCountDelta + 1
            /\ joinedHookCount' = joinedHookCount + 1
            /\ hasAuthenticated' = TRUE
            /\ tabEntryActive' = TRUE
            /\ authPC' = "InitInWorld"
            /\ UNCHANGED <<hasPlayer>>
    /\ UNCHANGED <<state, forgePhase, isForgeClient, inWorld, movedFromServer,
                   netPC, worldPC, writingUsername, readingUsername,
                   disconnectHookCount, destroyedHookCount, initFailed,
                   disconnectWithNullPlayer, outLockOwner, outSendInFlight,
                   ciphertextReordered>>

\* Step 5a: m_Player->Initialize() succeeds -> player is in World
FinishAuthInitOk ==
    /\ authPC = "InitInWorld"
    /\ movedFromServer' = TRUE
    /\ inWorld' = TRUE
    /\ authPC' = "Done"
    /\ UNCHANGED <<state, forgePhase, isForgeClient, hasAuthenticated, hasPlayer,
                   netPC, worldPC, writingUsername, readingUsername, joinedHookCount,
                   disconnectHookCount, destroyedHookCount, tabEntryActive,
                   playerCountDelta, initFailed, disconnectWithNullPlayer,
                   outLockOwner, outSendInFlight, ciphertextReordered>>

\* Step 5b-1: m_Player->Initialize() returns FALSE (multi-step teardown!)
\*   Pre-fix bug: cleared m_Player = nullptr FIRST while m_HasAuthenticated was still TRUE,
\*   leaving a window for NetSocketClosed to run HOOK_PLAYER_DISCONNECTED with m_Player == nullptr!
\*   Fixed: clears m_HasAuthenticated = FALSE FIRST before destroying m_Player!
FinishAuthInitFailStep1 ==
    /\ authPC = "InitInWorld"
    /\ movedFromServer' = TRUE
    /\ initFailed' = TRUE
    /\ IF MODEL_FIXED
       THEN /\ hasAuthenticated' = FALSE
            /\ UNCHANGED hasPlayer
       ELSE /\ hasPlayer' = FALSE
            /\ UNCHANGED hasAuthenticated
    /\ authPC' = "InitFailCleanup"
    /\ UNCHANGED <<state, forgePhase, isForgeClient, inWorld, netPC, worldPC,
                   writingUsername, readingUsername, joinedHookCount, disconnectHookCount,
                   destroyedHookCount, tabEntryActive, playerCountDelta,
                   disconnectWithNullPlayer, outLockOwner, outSendInFlight,
                   ciphertextReordered>>

\* Step 5b-2: Complete teardown after Initialize() failure
FinishAuthInitFailStep2 ==
    /\ authPC = "InitFailCleanup"
    /\ hasPlayer' = FALSE
    /\ hasAuthenticated' = FALSE
    /\ state' = "Destroyed"
    /\ authPC' = "Done"
    /\ IF MODEL_FIXED
       THEN /\ tabEntryActive' = FALSE
            /\ destroyedHookCount' = destroyedHookCount + 1
            /\ playerCountDelta' = playerCountDelta - 1
       ELSE /\ UNCHANGED <<tabEntryActive, destroyedHookCount, playerCountDelta>>
    /\ UNCHANGED <<forgePhase, isForgeClient, inWorld, movedFromServer, netPC, worldPC,
                   writingUsername, readingUsername, joinedHookCount, disconnectHookCount,
                   initFailed, disconnectWithNullPlayer, outLockOwner, outSendInFlight,
                   ciphertextReordered>>

-----------------------------------------------------------------------------
(* NetThread: SocketClosed() / Kick() / Destroy() *)

NetBeginReadUsername ==
    /\ netPC = "Idle"
    /\ IF MODEL_FIXED
       THEN /\ ~writingUsername
            /\ readingUsername' = TRUE
       ELSE /\ readingUsername' = TRUE
    /\ netPC' = "EndReadUsername"
    /\ UNCHANGED <<state, forgePhase, isForgeClient, hasAuthenticated, hasPlayer, inWorld,
                   movedFromServer, authPC, worldPC, writingUsername, joinedHookCount,
                   disconnectHookCount, destroyedHookCount, tabEntryActive,
                   playerCountDelta, initFailed, disconnectWithNullPlayer,
                   outLockOwner, outSendInFlight, ciphertextReordered>>

NetEndReadUsername ==
    /\ netPC = "EndReadUsername"
    /\ readingUsername' = FALSE
    /\ netPC' = "Idle"
    /\ UNCHANGED <<state, forgePhase, isForgeClient, hasAuthenticated, hasPlayer, inWorld,
                   movedFromServer, authPC, worldPC, writingUsername, joinedHookCount,
                   disconnectHookCount, destroyedHookCount, tabEntryActive,
                   playerCountDelta, initFailed, disconnectWithNullPlayer,
                   outLockOwner, outSendInFlight, ciphertextReordered>>

\* NetSocketClosed / Destroy: flushes encrypted disconnect packet under m_CSOutgoingData
NetSocketClosed ==
    /\ netPC = "Idle"
    /\ outLockOwner = "NONE"
    /\ IF hasAuthenticated
       THEN /\ disconnectHookCount' = disconnectHookCount + 1
            /\ IF ~hasPlayer
               THEN disconnectWithNullPlayer' = TRUE
               ELSE UNCHANGED disconnectWithNullPlayer
       ELSE /\ disconnectHookCount' = disconnectHookCount
            /\ UNCHANGED disconnectWithNullPlayer
    /\ IF outSendInFlight
       THEN ciphertextReordered' = TRUE
       ELSE UNCHANGED ciphertextReordered
    /\ state' = "Destroyed"
    /\ netPC' = "Closed"
    /\ UNCHANGED <<forgePhase, isForgeClient, hasAuthenticated, hasPlayer, inWorld,
                   movedFromServer, authPC, worldPC, writingUsername, readingUsername,
                   joinedHookCount, destroyedHookCount, tabEntryActive,
                   playerCountDelta, initFailed, outLockOwner, outSendInFlight>>

-----------------------------------------------------------------------------
(* WorldThread: ProcessProtocolOut() + OnRemoveFromWorld() *)

\* ProcessProtocolOut Step 1: pop encrypted bytes under m_CSOutgoingData
\*   Pre-fix bug: released m_CSOutgoingData BEFORE Link->Send(), allowing Destroy() to overtake!
\*   Fixed: holds m_CSOutgoingData across Link->Send()!
WorldBeginSendOut ==
    /\ worldPC = "Idle"
    /\ inWorld = TRUE
    /\ outLockOwner = "NONE"
    /\ outSendInFlight' = TRUE
    /\ outLockOwner' = IF MODEL_FIXED THEN "World" ELSE "NONE"
    /\ worldPC' = "SendingOut"
    /\ UNCHANGED <<state, forgePhase, isForgeClient, hasAuthenticated, hasPlayer, inWorld,
                   movedFromServer, authPC, netPC, writingUsername, readingUsername,
                   joinedHookCount, disconnectHookCount, destroyedHookCount,
                   tabEntryActive, playerCountDelta, initFailed, disconnectWithNullPlayer,
                   ciphertextReordered>>

WorldEndSendOut ==
    /\ worldPC = "SendingOut"
    /\ outSendInFlight' = FALSE
    /\ outLockOwner' = "NONE"
    /\ worldPC' = "Idle"
    /\ UNCHANGED <<state, forgePhase, isForgeClient, hasAuthenticated, hasPlayer, inWorld,
                   movedFromServer, authPC, netPC, writingUsername, readingUsername,
                   joinedHookCount, disconnectHookCount, destroyedHookCount,
                   tabEntryActive, playerCountDelta, initFailed, disconnectWithNullPlayer,
                   ciphertextReordered>>

WorldRemoveDestroyedPlayer ==
    /\ worldPC = "Idle"
    /\ inWorld = TRUE
    /\ state = "Destroyed"
    /\ inWorld' = FALSE
    /\ tabEntryActive' = FALSE
    /\ destroyedHookCount' = destroyedHookCount + 1
    /\ playerCountDelta' = playerCountDelta - 1
    /\ worldPC' = "Removed"
    /\ UNCHANGED <<state, forgePhase, isForgeClient, hasAuthenticated, hasPlayer,
                   movedFromServer, authPC, netPC, writingUsername, readingUsername,
                   joinedHookCount, disconnectHookCount, initFailed,
                   disconnectWithNullPlayer, outLockOwner, outSendInFlight,
                   ciphertextReordered>>

\* Clean terminal stuttering step once the full lifecycle has terminated (enables CHECK_DEADLOCK TRUE!)
Terminated ==
    /\ authPC = "Done"
    /\ netPC = "Closed"
    /\ ~inWorld
    /\ worldPC \in {"Idle", "Removed"}
    /\ UNCHANGED vars

-----------------------------------------------------------------------------
Next ==
    \/ LoginBeginSetUsername
    \/ LoginEndSetUsername
    \/ AuthBeginWriteUsername
    \/ AuthEndWriteUsername
    \/ ForgeAdvanceToModList
    \/ ForgeComplete
    \/ FinishAuthSetState
    \/ FinishAuthCreatePlayerOk
    \/ FinishAuthCreatePlayerThrow
    \/ FinishAuthJoin
    \/ FinishAuthInitOk
    \/ FinishAuthInitFailStep1
    \/ FinishAuthInitFailStep2
    \/ NetBeginReadUsername
    \/ NetEndReadUsername
    \/ NetSocketClosed
    \/ WorldBeginSendOut
    \/ WorldEndSendOut
    \/ WorldRemoveDestroyedPlayer
    \/ Terminated

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
(* Safety Invariants *)

NoDisconnectWithoutJoin ==
    disconnectHookCount <= joinedHookCount

NoDoublePlayerDestroyed ==
    /\ destroyedHookCount <= 1
    /\ playerCountDelta >= 0

NoConcurrentUsernameRace ==
    ~(writingUsername /\ readingUsername)

TerminalCleanup ==
    (authPC = "Done" /\ netPC = "Closed" /\ ~inWorld) =>
        (/\ ~tabEntryActive
         /\ playerCountDelta = 0
         /\ destroyedHookCount = joinedHookCount)

NoJoinAfterEarlyDestroy ==
    (authPC = "Done" /\ state = "Destroyed" /\ netPC = "Closed" /\ ~inWorld) =>
        (~tabEntryActive /\ playerCountDelta = 0)

NoDisconnectWithNullPlayer ==
    ~disconnectWithNullPlayer

NoCiphertextReordering ==
    ~ciphertextReordered

=============================================================================
