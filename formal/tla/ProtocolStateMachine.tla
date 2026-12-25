------------------------- MODULE ProtocolStateMachine -------------------------
(*
 * TLA+ model of Cuberite's Minecraft protocol framing, authentication,
 * encryption/compression activation barriers, Forge FML|HS state machine,
 * and cPacketizer overflow handling.
 *
 * Mirrors:
 *   - src/Protocol/ProtocolRecognizer.cpp  (Handshake nextState dispatch)
 *   - src/Protocol/Protocol_1_8.cpp        (Login, Encryption, Compression, Game)
 *   - src/Protocol/ForgeHandshake.cpp      (FML|HS strict phase machine)
 *   - src/Protocol/Packetizer.cpp          (64 KiB m_OutPacketBuffer overflow)
 *   - src/ClientHandle.cpp                 (ProcessProtocolIn/Out, World handoff)
 *
 * Run with:
 *   ProtocolStateMachine_buggy.cfg  (MODEL_FIXED = FALSE) -> reproduces pre-fix violations
 *   ProtocolStateMachine_fixed.cfg  (MODEL_FIXED = TRUE)  -> verifies all 5 invariants
 *)
EXTENDS Naturals

CONSTANT MODEL_FIXED

VARIABLES
    protoState,               \* "Handshaking" | "Status" | "Login" | "ForgeHandshake" | "Play" | "Disconnected"
    loginStep,                \* "AwaitLoginStart" | "AwaitEncResp" | "Authed" | "Done"
    forgePhase,               \* "None" | "ClientHello" | "ModList" | "AckWaitData" | "AckWaitComplete" | "AckPending" | "Done"
    isForgeClient,            \* BOOLEAN
    modListVerified,          \* BOOLEAN (CallHookLoginForge succeeded)
    encryptInEnabled,         \* BOOLEAN (m_IsDecryptorEnabled)
    encryptOutEnabled,        \* BOOLEAN (m_IsEncryptorEnabled)
    compressEnabled,          \* BOOLEAN (m_State == 3 / SetCompression sent)
    pendingPreEncOut,         \* BOOLEAN (outbound packet queued before encryption barrier)
    playerAttached,           \* BOOLEAN
    preAuthPlayHandled,       \* BOOLEAN (violation tracker)
    forgeOrderViolated,       \* BOOLEAN (violation tracker)
    cryptoBarrierViolated,    \* BOOLEAN (violation tracker)
    compressBarrierViolated,  \* BOOLEAN (violation tracker)
    partialPacketLeaked       \* BOOLEAN (violation tracker)

vars == <<
    protoState, loginStep, forgePhase, isForgeClient, modListVerified,
    encryptInEnabled, encryptOutEnabled, compressEnabled, pendingPreEncOut,
    playerAttached, preAuthPlayHandled, forgeOrderViolated,
    cryptoBarrierViolated, compressBarrierViolated, partialPacketLeaked
>>

Init ==
    /\ protoState = "Handshaking"
    /\ loginStep = "AwaitLoginStart"
    /\ forgePhase = "None"
    /\ isForgeClient \in BOOLEAN
    /\ modListVerified = FALSE
    /\ encryptInEnabled = FALSE
    /\ encryptOutEnabled = FALSE
    /\ compressEnabled = FALSE
    /\ pendingPreEncOut = FALSE
    /\ playerAttached = FALSE
    /\ preAuthPlayHandled = FALSE
    /\ forgeOrderViolated = FALSE
    /\ cryptoBarrierViolated = FALSE
    /\ compressBarrierViolated = FALSE
    /\ partialPacketLeaked = FALSE

(* ------------------------------------------------------------------------- *)
(* 1. Handshake dispatch (ProtocolRecognizer.cpp)                            *)
(* ------------------------------------------------------------------------- *)

HandshakeStatus ==
    /\ protoState = "Handshaking"
    /\ protoState' = "Status"
    /\ UNCHANGED <<loginStep, forgePhase, isForgeClient, modListVerified,
                   encryptInEnabled, encryptOutEnabled, compressEnabled,
                   pendingPreEncOut, playerAttached, preAuthPlayHandled,
                   forgeOrderViolated, cryptoBarrierViolated,
                   compressBarrierViolated, partialPacketLeaked>>

HandshakeLogin ==
    /\ protoState = "Handshaking"
    /\ protoState' = "Login"
    /\ UNCHANGED <<loginStep, forgePhase, isForgeClient, modListVerified,
                   encryptInEnabled, encryptOutEnabled, compressEnabled,
                   pendingPreEncOut, playerAttached, preAuthPlayHandled,
                   forgeOrderViolated, cryptoBarrierViolated,
                   compressBarrierViolated, partialPacketLeaked>>

(* Attack: client sends Handshake nextState = 3 (State::Game) directly *)
HandshakeAttackGameJump ==
    /\ protoState = "Handshaking"
    /\ IF MODEL_FIXED
       THEN protoState' = "Disconnected"
       ELSE protoState' = "Play"
    /\ UNCHANGED <<loginStep, forgePhase, isForgeClient, modListVerified,
                   encryptInEnabled, encryptOutEnabled, compressEnabled,
                   pendingPreEncOut, playerAttached, preAuthPlayHandled,
                   forgeOrderViolated, cryptoBarrierViolated,
                   compressBarrierViolated, partialPacketLeaked>>

(* ------------------------------------------------------------------------- *)
(* 2. Status state                                                           *)
(* ------------------------------------------------------------------------- *)

StatusComplete ==
    /\ protoState = "Status"
    /\ protoState' = "Disconnected"
    /\ UNCHANGED <<loginStep, forgePhase, isForgeClient, modListVerified,
                   encryptInEnabled, encryptOutEnabled, compressEnabled,
                   pendingPreEncOut, playerAttached, preAuthPlayHandled,
                   forgeOrderViolated, cryptoBarrierViolated,
                   compressBarrierViolated, partialPacketLeaked>>

(* ------------------------------------------------------------------------- *)
(* 3. Login + Encryption + Compression barriers (Protocol_1_8.cpp)           *)
(* ------------------------------------------------------------------------- *)

LoginStartOnline ==
    /\ protoState = "Login"
    /\ loginStep = "AwaitLoginStart"
    /\ loginStep' = "AwaitEncResp"
    /\ pendingPreEncOut' = TRUE  \* EncryptionRequest queued in plaintext
    /\ UNCHANGED <<protoState, forgePhase, isForgeClient, modListVerified,
                   encryptInEnabled, encryptOutEnabled, compressEnabled,
                   playerAttached, preAuthPlayHandled, forgeOrderViolated,
                   cryptoBarrierViolated, compressBarrierViolated,
                   partialPacketLeaked>>

FlushPreEncOut ==
    /\ protoState = "Login"
    /\ pendingPreEncOut = TRUE
    /\ pendingPreEncOut' = FALSE
    /\ IF encryptOutEnabled
       THEN cryptoBarrierViolated' = TRUE
       ELSE UNCHANGED cryptoBarrierViolated
    /\ UNCHANGED <<protoState, loginStep, forgePhase, isForgeClient,
                   modListVerified, encryptInEnabled, encryptOutEnabled,
                   compressEnabled, playerAttached, preAuthPlayHandled,
                   forgeOrderViolated, compressBarrierViolated,
                   partialPacketLeaked>>

ReceiveEncryptionResponse ==
    /\ protoState = "Login"
    /\ loginStep = "AwaitEncResp"
    /\ IF MODEL_FIXED
       THEN /\ ~pendingPreEncOut  \* EncryptionRequest already flushed under m_CSOutgoingData
            /\ encryptInEnabled' = TRUE
            /\ encryptOutEnabled' = TRUE
            /\ loginStep' = "Authed"
            /\ UNCHANGED cryptoBarrierViolated
       ELSE /\ encryptInEnabled' = TRUE
            /\ encryptOutEnabled' = TRUE
            /\ loginStep' = "Authed"
            /\ IF pendingPreEncOut
               THEN cryptoBarrierViolated' = TRUE
               ELSE UNCHANGED cryptoBarrierViolated
    /\ UNCHANGED <<protoState, forgePhase, isForgeClient, modListVerified,
                   compressEnabled, pendingPreEncOut, playerAttached,
                   preAuthPlayHandled, forgeOrderViolated,
                   compressBarrierViolated, partialPacketLeaked>>

LoginStartOffline ==
    /\ protoState = "Login"
    /\ loginStep = "AwaitLoginStart"
    /\ loginStep' = "Authed"
    /\ UNCHANGED <<protoState, forgePhase, isForgeClient, modListVerified,
                   encryptInEnabled, encryptOutEnabled, compressEnabled,
                   pendingPreEncOut, playerAttached, preAuthPlayHandled,
                   forgeOrderViolated, cryptoBarrierViolated,
                   compressBarrierViolated, partialPacketLeaked>>

SendSetCompressionAndLoginSuccess ==
    /\ protoState = "Login"
    /\ loginStep = "Authed"
    /\ ~pendingPreEncOut
    /\ compressEnabled' = TRUE
    /\ loginStep' = "Done"
    /\ IF isForgeClient
       THEN /\ protoState' = "ForgeHandshake"
            /\ forgePhase' = "ClientHello"
            /\ UNCHANGED playerAttached
       ELSE /\ protoState' = "Play"
            /\ forgePhase' = "Done"
            /\ playerAttached' = TRUE
    /\ UNCHANGED <<isForgeClient, modListVerified, encryptInEnabled,
                   encryptOutEnabled, pendingPreEncOut, preAuthPlayHandled,
                   forgeOrderViolated, cryptoBarrierViolated,
                   compressBarrierViolated, partialPacketLeaked>>

(* ------------------------------------------------------------------------- *)
(* 4. Forge FML|HS strict phase machine (ForgeHandshake.cpp)                 *)
(* ------------------------------------------------------------------------- *)

ForgeClientHello ==
    /\ protoState = "ForgeHandshake"
    /\ forgePhase = "ClientHello"
    /\ forgePhase' = "ModList"
    /\ UNCHANGED <<protoState, loginStep, isForgeClient, modListVerified,
                   encryptInEnabled, encryptOutEnabled, compressEnabled,
                   pendingPreEncOut, playerAttached, preAuthPlayHandled,
                   forgeOrderViolated, cryptoBarrierViolated,
                   compressBarrierViolated, partialPacketLeaked>>

ForgeModList ==
    /\ protoState = "ForgeHandshake"
    /\ forgePhase = "ModList"
    /\ modListVerified' = TRUE
    /\ forgePhase' = "AckWaitData"
    /\ UNCHANGED <<protoState, loginStep, isForgeClient, encryptInEnabled,
                   encryptOutEnabled, compressEnabled, pendingPreEncOut,
                   playerAttached, preAuthPlayHandled, forgeOrderViolated,
                   cryptoBarrierViolated, compressBarrierViolated,
                   partialPacketLeaked>>

ForgeAckWaitData ==
    /\ protoState = "ForgeHandshake"
    /\ forgePhase = "AckWaitData"
    /\ forgePhase' = "AckWaitComplete"
    /\ UNCHANGED <<protoState, loginStep, isForgeClient, modListVerified,
                   encryptInEnabled, encryptOutEnabled, compressEnabled,
                   pendingPreEncOut, playerAttached, preAuthPlayHandled,
                   forgeOrderViolated, cryptoBarrierViolated,
                   compressBarrierViolated, partialPacketLeaked>>

ForgeAckWaitComplete ==
    /\ protoState = "ForgeHandshake"
    /\ forgePhase = "AckWaitComplete"
    /\ forgePhase' = "AckPending"
    /\ UNCHANGED <<protoState, loginStep, isForgeClient, modListVerified,
                   encryptInEnabled, encryptOutEnabled, compressEnabled,
                   pendingPreEncOut, playerAttached, preAuthPlayHandled,
                   forgeOrderViolated, cryptoBarrierViolated,
                   compressBarrierViolated, partialPacketLeaked>>

ForgeAckPending ==
    /\ protoState = "ForgeHandshake"
    /\ forgePhase = "AckPending"
    /\ forgePhase' = "Done"
    /\ protoState' = "Play"
    /\ playerAttached' = TRUE
    /\ UNCHANGED <<loginStep, isForgeClient, modListVerified, encryptInEnabled,
                   encryptOutEnabled, compressEnabled, pendingPreEncOut,
                   preAuthPlayHandled, forgeOrderViolated,
                   cryptoBarrierViolated, compressBarrierViolated,
                   partialPacketLeaked>>

(* Attack: client sends HandshakeAck(COMPLETE) prematurely before ModList/AckPending *)
ForgeOutOfOrderComplete ==
    /\ protoState = "ForgeHandshake"
    /\ forgePhase /= "AckPending"
    /\ IF MODEL_FIXED
       THEN /\ protoState' = "Disconnected"
            /\ UNCHANGED <<forgePhase, playerAttached, forgeOrderViolated>>
       ELSE /\ forgePhase' = "Done"
            /\ protoState' = "Play"
            /\ playerAttached' = TRUE
            /\ IF ~modListVerified
               THEN forgeOrderViolated' = TRUE
               ELSE UNCHANGED forgeOrderViolated
    /\ UNCHANGED <<loginStep, isForgeClient, modListVerified, encryptInEnabled,
                   encryptOutEnabled, compressEnabled, pendingPreEncOut,
                   preAuthPlayHandled, cryptoBarrierViolated,
                   compressBarrierViolated, partialPacketLeaked>>

(* ------------------------------------------------------------------------- *)
(* 5. Play state: inbound gameplay packets & outbound cPacketizer overflow   *)
(* ------------------------------------------------------------------------- *)

ReceivePlayPacket ==
    /\ protoState = "Play"
    /\ IF (~playerAttached \/ loginStep /= "Done")
       THEN preAuthPlayHandled' = TRUE
       ELSE UNCHANGED preAuthPlayHandled
    /\ IF (~compressEnabled /\ loginStep = "Done")
       THEN compressBarrierViolated' = TRUE
       ELSE UNCHANGED compressBarrierViolated
    /\ UNCHANGED <<protoState, loginStep, forgePhase, isForgeClient,
                   modListVerified, encryptInEnabled, encryptOutEnabled,
                   compressEnabled, pendingPreEncOut, playerAttached,
                   forgeOrderViolated, cryptoBarrierViolated,
                   partialPacketLeaked>>

SendOversizedPacket ==
    /\ protoState = "Play"
    /\ IF MODEL_FIXED
       THEN UNCHANGED partialPacketLeaked  \* ~cPacketizer() discards incomplete buffer cleanly
       ELSE partialPacketLeaked' = TRUE
    /\ UNCHANGED <<protoState, loginStep, forgePhase, isForgeClient,
                   modListVerified, encryptInEnabled, encryptOutEnabled,
                   compressEnabled, pendingPreEncOut, playerAttached,
                   preAuthPlayHandled, forgeOrderViolated,
                   cryptoBarrierViolated, compressBarrierViolated>>

ClientDisconnect ==
    /\ protoState /= "Disconnected"
    /\ protoState' = "Disconnected"
    /\ playerAttached' = FALSE
    /\ UNCHANGED <<loginStep, forgePhase, isForgeClient, modListVerified,
                   encryptInEnabled, encryptOutEnabled, compressEnabled,
                   pendingPreEncOut, preAuthPlayHandled, forgeOrderViolated,
                   cryptoBarrierViolated, compressBarrierViolated,
                   partialPacketLeaked>>

TerminalStutter ==
    /\ protoState = "Disconnected"
    /\ UNCHANGED vars

Next ==
    \/ HandshakeStatus
    \/ HandshakeLogin
    \/ HandshakeAttackGameJump
    \/ StatusComplete
    \/ LoginStartOnline
    \/ FlushPreEncOut
    \/ ReceiveEncryptionResponse
    \/ LoginStartOffline
    \/ SendSetCompressionAndLoginSuccess
    \/ ForgeClientHello
    \/ ForgeModList
    \/ ForgeAckWaitData
    \/ ForgeAckWaitComplete
    \/ ForgeAckPending
    \/ ForgeOutOfOrderComplete
    \/ ReceivePlayPacket
    \/ SendOversizedPacket
    \/ ClientDisconnect
    \/ TerminalStutter

Spec == Init /\ [][Next]_vars

(* ------------------------------------------------------------------------- *)
(* Safety Invariants                                                         *)
(* ------------------------------------------------------------------------- *)

NoPreAuthPlayPacket == ~preAuthPlayHandled
ForgePhaseOrderInvariant == ~forgeOrderViolated
StrictCryptoBarrier == ~cryptoBarrierViolated
StrictCompressionBarrier == ~compressBarrierViolated
NoPartialPacketDesync == ~partialPacketLeaked
PlayRequiresAuthAndPlayer ==
    (protoState = "Play") => (loginStep = "Done" /\ playerAttached /\ (~isForgeClient \/ modListVerified))

=============================================================================
