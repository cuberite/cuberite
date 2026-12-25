--------------------------- MODULE AsyncIOTeardown ---------------------------
(*
 * TLA+ model of cTCPLinkImpl + cUDPEndpointImpl asynchronous I/O teardown
 * and TLS handshake callback ordering.
 *
 * Models concurrent CallerThread (Send, FlushBuffers, Shutdown, Close, UDP Send/Close),
 * LibEventThread (ReadCallback, TLS Handshake -> OnTlsHandshakeCompleted, WriteCallback),
 * and DnsThread (cUDPSendAfterLookup).
 *
 * Explicitly models the real locking & reference mechanisms (no tautological flags):
 *   - tcpCSOwner: leaf mutex cTCPLinkImpl::m_CS guarding m_Self and m_TlsContext
 *   - tlsCSOwner: cLinkTlsContext::m_CSTls serializing mbedTLS operations
 *   - tlsHandshakeState: "Handshaking" | "NotifyingHandshake" | "Ready"
 *   - udpCSOwner: cUDPEndpointImpl::m_CS guarding socket open/close and SendResolved()
 *   - dnsCallbackRef: "None" | "RawFd" (buggy pre-fix copy) | "WeakPtr" (fixed)
 *
 * Verifies:
 *   1. NoConcurrentTlsContextRace: mbedTLS context never accessed concurrently
 *   2. NoConcurrentSelfPtrRace: m_Self shared_ptr never concurrently read & reset
 *   3. NoLostShutdown: if Shutdown() ran and output buffer drained, DoActualShutdown() executes
 *   4. NoUdpFdUseAfterClose: async DNS callback never calls sendto() on a Closed/Reused OS FD
 *   5. NoHandshakeDuringTeardown: ShutdownAndDetach() never starts a TLS handshake on unhandshaken link
 *   6. NoDataBeforeHandshakeCompleted: OnReceivedData() never fires before OnTlsHandshakeCompleted()
 *      (genuinely FAILS under MODEL_FIXED = FALSE when m_CSTls is released before the callback!)
 *)

EXTENDS Naturals

CONSTANTS
    MODEL_FIXED

VARIABLES
    \* cTCPLinkImpl state:
    tcpSelfAlive,           \* m_Self != nullptr
    tcpTlsActive,           \* m_TlsContext != nullptr
    tcpTlsHandshaken,       \* HasHandshaken()
    tlsHandshakeState,      \* "Handshaking" | "NotifyingHandshake" | "Ready"
    handshakeCallbackDone,  \* OnTlsHandshakeCompleted() has finished
    dataBeforeHandshake,    \* Set TRUE if OnReceivedData() runs before OnTlsHandshakeCompleted()
    tcpShouldShutdown,      \* m_ShouldShutdown flag
    tcpOutBufPending,       \* >0 bytes in bufferevent output buffer
    tcpActualShutdown,      \* DoActualShutdown() has executed
    callerSawBufPending,    \* Local variable in pre-fix Shutdown() check-then-set race
    tcpCSOwner,             \* "NONE" | "Caller" | "LibEvent" (cTCPLinkImpl::m_CS)
    tlsCSOwner,             \* "NONE" | "Caller" | "LibEvent" (cLinkTlsContext::m_CSTls)

    \* Active critical sections & violation trackers:
    callerInTls,
    libeventInTls,
    callerResettingSelf,
    libeventReadingSelf,
    handshakeDuringTeardown,

    \* cUDPEndpointImpl + cUDPSendAfterLookup state:
    udpSockState,           \* "Open" | "Closed" | "Reused"
    udpCSOwner,             \* "NONE" | "Caller" | "Dns" (cUDPEndpointImpl::m_CS)
    dnsCallbackRef,         \* "None" | "RawFd" | "WeakPtr"
    udpSentOnClosedFd,      \* Set TRUE if sendto() actually runs when udpSockState /= "Open"

    \* Program counters:
    callerPC,
    libeventPC,
    dnsPC

vars == <<
    tcpSelfAlive, tcpTlsActive, tcpTlsHandshaken, tlsHandshakeState, handshakeCallbackDone,
    dataBeforeHandshake, tcpShouldShutdown, tcpOutBufPending,
    tcpActualShutdown, callerSawBufPending, tcpCSOwner, tlsCSOwner,
    callerInTls, libeventInTls, callerResettingSelf, libeventReadingSelf,
    handshakeDuringTeardown,
    udpSockState, udpCSOwner, dnsCallbackRef, udpSentOnClosedFd,
    callerPC, libeventPC, dnsPC
>>

Init ==
    /\ tcpSelfAlive = TRUE
    /\ tcpTlsActive = TRUE
    /\ tcpTlsHandshaken \in {FALSE, TRUE}
    /\ tlsHandshakeState = IF tcpTlsHandshaken THEN "Ready" ELSE "Handshaking"
    /\ handshakeCallbackDone = tcpTlsHandshaken
    /\ dataBeforeHandshake = FALSE
    /\ tcpShouldShutdown = FALSE
    /\ tcpOutBufPending = TRUE
    /\ tcpActualShutdown = FALSE
    /\ callerSawBufPending = FALSE
    /\ tcpCSOwner = "NONE"
    /\ tlsCSOwner = "NONE"
    /\ callerInTls = FALSE
    /\ libeventInTls = FALSE
    /\ callerResettingSelf = FALSE
    /\ libeventReadingSelf = FALSE
    /\ handshakeDuringTeardown = FALSE
    /\ udpSockState = "Open"
    /\ udpCSOwner = "NONE"
    /\ dnsCallbackRef = "None"
    /\ udpSentOnClosedFd = FALSE
    /\ callerPC = "Idle"
    /\ libeventPC = "Idle"
    /\ dnsPC = "Idle"

-----------------------------------------------------------------------------
(* CallerThread: TCP Send (TLS), FlushBuffers, Shutdown, Close; UDP Send(hostname), Close *)

CallerBeginTlsSend ==
    /\ callerPC = "Idle"
    /\ tcpTlsActive
    /\ ~tcpShouldShutdown
    /\ IF MODEL_FIXED
       THEN /\ tlsCSOwner = "NONE"
            /\ tlsCSOwner' = "Caller"
       ELSE UNCHANGED tlsCSOwner
    /\ callerInTls' = TRUE
    /\ callerPC' = "InTlsSend"
    /\ UNCHANGED <<tcpSelfAlive, tcpTlsActive, tcpTlsHandshaken, tlsHandshakeState,
                   handshakeCallbackDone, dataBeforeHandshake, tcpShouldShutdown,
                   tcpOutBufPending, tcpActualShutdown, callerSawBufPending, tcpCSOwner,
                   libeventInTls, callerResettingSelf, libeventReadingSelf,
                   handshakeDuringTeardown, udpSockState, udpCSOwner, dnsCallbackRef,
                   udpSentOnClosedFd, libeventPC, dnsPC>>

CallerEndTlsSend ==
    /\ callerPC = "InTlsSend"
    /\ callerInTls' = FALSE
    /\ tcpOutBufPending' = TRUE
    /\ tlsCSOwner' = IF MODEL_FIXED THEN "NONE" ELSE tlsCSOwner
    /\ callerPC' = "Idle"
    /\ UNCHANGED <<tcpSelfAlive, tcpTlsActive, tcpTlsHandshaken, tlsHandshakeState,
                   handshakeCallbackDone, dataBeforeHandshake, tcpShouldShutdown,
                   tcpActualShutdown, callerSawBufPending, tcpCSOwner,
                   libeventInTls, callerResettingSelf, libeventReadingSelf,
                   handshakeDuringTeardown, udpSockState, udpCSOwner, dnsCallbackRef,
                   udpSentOnClosedFd, libeventPC, dnsPC>>

\* Concurrent Caller FlushBuffers(): delivers cleartext via OnReceivedData() once Ready
CallerFlushData ==
    /\ callerPC = "Idle"
    /\ tcpTlsActive
    /\ tlsHandshakeState = "Ready"
    /\ IF ~handshakeCallbackDone
       THEN dataBeforeHandshake' = TRUE
       ELSE UNCHANGED dataBeforeHandshake
    /\ UNCHANGED <<tcpSelfAlive, tcpTlsActive, tcpTlsHandshaken, tlsHandshakeState,
                   handshakeCallbackDone, tcpShouldShutdown, tcpOutBufPending,
                   tcpActualShutdown, callerSawBufPending, tcpCSOwner, tlsCSOwner,
                   callerInTls, libeventInTls, callerResettingSelf, libeventReadingSelf,
                   handshakeDuringTeardown, udpSockState, udpCSOwner, dnsCallbackRef,
                   udpSentOnClosedFd, callerPC, libeventPC, dnsPC>>

\* Step 1 of Shutdown():
\*   Pre-fix bug: reads tcpOutBufPending WITHOUT holding a shared lock and BEFORE setting
\*   tcpShouldShutdown, AND calls FlushPendingCleartext() without checking HasHandshaken()!
\*   Fixed: acquires m_CS + m_CSTls, flushes only if Ready, sets tcpShouldShutdown
\*   atomically BEFORE inspecting tcpOutBufPending!
CallerBeginShutdown ==
    /\ callerPC = "Idle"
    /\ ~tcpShouldShutdown
    /\ IF MODEL_FIXED
       THEN /\ tcpCSOwner = "NONE" /\ tlsCSOwner = "NONE"
            /\ tcpCSOwner' = "Caller"
            /\ tlsCSOwner' = "Caller"
            /\ tcpShouldShutdown' = TRUE
            /\ tcpTlsActive' = FALSE
            /\ callerInTls' = (tcpTlsActive /\ tlsHandshakeState = "Ready")
            /\ handshakeDuringTeardown' = handshakeDuringTeardown
            /\ callerSawBufPending' = tcpOutBufPending
            /\ callerPC' = "ShutdownFinish"
       ELSE \* Pre-fix: checks buffer length FIRST without lock, then sets m_ShouldShutdown later!
            /\ UNCHANGED <<tcpCSOwner, tlsCSOwner, tcpShouldShutdown>>
            /\ callerSawBufPending' = tcpOutBufPending
            /\ tcpTlsActive' = FALSE
            /\ callerInTls' = tcpTlsActive
            /\ handshakeDuringTeardown' = (handshakeDuringTeardown \/ (tcpTlsActive /\ ~tcpTlsHandshaken))
            /\ callerPC' = "ShutdownSetFlag"
    /\ UNCHANGED <<tcpSelfAlive, tcpTlsHandshaken, tlsHandshakeState, handshakeCallbackDone,
                   dataBeforeHandshake, tcpOutBufPending, tcpActualShutdown,
                   libeventInTls, callerResettingSelf, libeventReadingSelf,
                   udpSockState, udpCSOwner, dnsCallbackRef, udpSentOnClosedFd,
                   libeventPC, dnsPC>>

\* Pre-fix intermediate step: sets m_ShouldShutdown AFTER WriteCallback may have already drained!
CallerShutdownSetFlag ==
    /\ callerPC = "ShutdownSetFlag"
    /\ tcpShouldShutdown' = TRUE
    /\ callerPC' = "ShutdownFinish"
    /\ UNCHANGED <<tcpSelfAlive, tcpTlsActive, tcpTlsHandshaken, tlsHandshakeState,
                   handshakeCallbackDone, dataBeforeHandshake, tcpOutBufPending,
                   tcpActualShutdown, callerSawBufPending, tcpCSOwner, tlsCSOwner,
                   callerInTls, libeventInTls, callerResettingSelf, libeventReadingSelf,
                   handshakeDuringTeardown, udpSockState, udpCSOwner, dnsCallbackRef,
                   udpSentOnClosedFd, libeventPC, dnsPC>>

CallerFinishShutdown ==
    /\ callerPC = "ShutdownFinish"
    /\ callerInTls' = FALSE
    /\ IF ~callerSawBufPending
       THEN tcpActualShutdown' = TRUE
       ELSE tcpActualShutdown' = tcpActualShutdown
    /\ tcpCSOwner' = IF MODEL_FIXED THEN "NONE" ELSE tcpCSOwner
    /\ tlsCSOwner' = IF MODEL_FIXED THEN "NONE" ELSE tlsCSOwner
    /\ callerPC' = "Idle"
    /\ UNCHANGED <<tcpSelfAlive, tcpTlsActive, tcpTlsHandshaken, tlsHandshakeState,
                   handshakeCallbackDone, dataBeforeHandshake, tcpShouldShutdown,
                   tcpOutBufPending, callerSawBufPending, libeventInTls,
                   callerResettingSelf, libeventReadingSelf, handshakeDuringTeardown,
                   udpSockState, udpCSOwner, dnsCallbackRef, udpSentOnClosedFd,
                   libeventPC, dnsPC>>

CallerBeginClose ==
    /\ callerPC = "Idle"
    /\ tcpSelfAlive
    /\ IF MODEL_FIXED
       THEN /\ tcpCSOwner = "NONE"
            /\ tcpCSOwner' = "Caller"
       ELSE UNCHANGED tcpCSOwner
    /\ callerResettingSelf' = TRUE
    /\ tcpTlsActive' = FALSE
    /\ callerPC' = "Closing"
    /\ UNCHANGED <<tcpSelfAlive, tcpTlsHandshaken, tlsHandshakeState, handshakeCallbackDone,
                   dataBeforeHandshake, tcpShouldShutdown, tcpOutBufPending,
                   tcpActualShutdown, callerSawBufPending, tlsCSOwner, callerInTls,
                   libeventInTls, libeventReadingSelf, handshakeDuringTeardown,
                   udpSockState, udpCSOwner, dnsCallbackRef, udpSentOnClosedFd,
                   libeventPC, dnsPC>>

CallerEndClose ==
    /\ callerPC = "Closing"
    /\ tcpSelfAlive' = FALSE
    /\ callerResettingSelf' = FALSE
    /\ tcpCSOwner' = IF MODEL_FIXED THEN "NONE" ELSE tcpCSOwner
    /\ callerPC' = "Idle"
    /\ UNCHANGED <<tcpTlsActive, tcpTlsHandshaken, tlsHandshakeState, handshakeCallbackDone,
                   dataBeforeHandshake, tcpShouldShutdown, tcpOutBufPending,
                   tcpActualShutdown, callerSawBufPending, tlsCSOwner, callerInTls,
                   libeventInTls, libeventReadingSelf, handshakeDuringTeardown,
                   udpSockState, udpCSOwner, dnsCallbackRef, udpSentOnClosedFd,
                   libeventPC, dnsPC>>

\* UDP Send(hostname): queues async DNS lookup capturing RawFd (buggy) or WeakPtr (fixed)
CallerUdpQueueDnsSend ==
    /\ callerPC = "Idle"
    /\ udpSockState = "Open"
    /\ dnsCallbackRef = "None"
    /\ dnsPC = "Idle"
    /\ dnsCallbackRef' = IF MODEL_FIXED THEN "WeakPtr" ELSE "RawFd"
    /\ UNCHANGED <<tcpSelfAlive, tcpTlsActive, tcpTlsHandshaken, tlsHandshakeState,
                   handshakeCallbackDone, dataBeforeHandshake, tcpShouldShutdown,
                   tcpOutBufPending, tcpActualShutdown, callerSawBufPending, tcpCSOwner,
                   tlsCSOwner, callerInTls, libeventInTls, callerResettingSelf,
                   libeventReadingSelf, handshakeDuringTeardown, udpSockState, udpCSOwner,
                   udpSentOnClosedFd, callerPC, libeventPC, dnsPC>>

\* UDP Close(): acquires udpCSOwner, closes OS socket FD, releases udpCSOwner
CallerUdpClose ==
    /\ callerPC = "Idle"
    /\ udpSockState = "Open"
    /\ udpCSOwner = "NONE"
    /\ udpSockState' = "Closed"
    /\ UNCHANGED <<tcpSelfAlive, tcpTlsActive, tcpTlsHandshaken, tlsHandshakeState,
                   handshakeCallbackDone, dataBeforeHandshake, tcpShouldShutdown,
                   tcpOutBufPending, tcpActualShutdown, callerSawBufPending, tcpCSOwner,
                   tlsCSOwner, callerInTls, libeventInTls, callerResettingSelf,
                   libeventReadingSelf, handshakeDuringTeardown, udpCSOwner,
                   dnsCallbackRef, udpSentOnClosedFd, callerPC, libeventPC, dnsPC>>

\* OS kernel may recycle a closed file descriptor number for an unrelated socket!
OsReuseClosedFd ==
    /\ udpSockState = "Closed"
    /\ udpSockState' = "Reused"
    /\ UNCHANGED <<tcpSelfAlive, tcpTlsActive, tcpTlsHandshaken, tlsHandshakeState,
                   handshakeCallbackDone, dataBeforeHandshake, tcpShouldShutdown,
                   tcpOutBufPending, tcpActualShutdown, callerSawBufPending, tcpCSOwner,
                   tlsCSOwner, callerInTls, libeventInTls, callerResettingSelf,
                   libeventReadingSelf, handshakeDuringTeardown, udpCSOwner,
                   dnsCallbackRef, udpSentOnClosedFd, callerPC, libeventPC, dnsPC>>

-----------------------------------------------------------------------------
(* LibEventThread: ReadCallback (TLS + Handshake callback ordering), WriteCallback (drain & shutdown) *)

LibEventBeginRead ==
    /\ libeventPC = "Idle"
    /\ tcpSelfAlive
    /\ IF MODEL_FIXED
       THEN /\ tcpCSOwner = "NONE"
            /\ tcpCSOwner' = "LibEvent"
       ELSE UNCHANGED tcpCSOwner
    /\ libeventReadingSelf' = TRUE
    /\ libeventPC' = "ReadCheckTls"
    /\ UNCHANGED <<tcpSelfAlive, tcpTlsActive, tcpTlsHandshaken, tlsHandshakeState,
                   handshakeCallbackDone, dataBeforeHandshake, tcpShouldShutdown,
                   tcpOutBufPending, tcpActualShutdown, callerSawBufPending, tlsCSOwner,
                   callerInTls, libeventInTls, callerResettingSelf, handshakeDuringTeardown,
                   udpSockState, udpCSOwner, dnsCallbackRef, udpSentOnClosedFd,
                   callerPC, dnsPC>>

LibEventReadTls ==
    /\ libeventPC = "ReadCheckTls"
    /\ libeventReadingSelf' = FALSE
    /\ tcpCSOwner' = IF MODEL_FIXED THEN "NONE" ELSE tcpCSOwner
    /\ IF tcpTlsActive
       THEN /\ IF MODEL_FIXED
               THEN /\ tlsCSOwner = "NONE"
                    /\ tlsCSOwner' = "LibEvent"
               ELSE UNCHANGED tlsCSOwner
            /\ libeventInTls' = TRUE
            /\ libeventPC' = "EndReadTls"
       ELSE /\ UNCHANGED tlsCSOwner
            /\ libeventInTls' = FALSE
            /\ libeventPC' = "Idle"
    /\ UNCHANGED <<tcpSelfAlive, tcpTlsActive, tcpTlsHandshaken, tlsHandshakeState,
                   handshakeCallbackDone, dataBeforeHandshake, tcpShouldShutdown,
                   tcpOutBufPending, tcpActualShutdown, callerSawBufPending,
                   callerInTls, callerResettingSelf, handshakeDuringTeardown,
                   udpSockState, udpCSOwner, dnsCallbackRef, udpSentOnClosedFd,
                   callerPC, dnsPC>>

\* Step 1 of TryFinishHandshaking(): finishes mbedTLS handshake and releases m_CSTls BEFORE callback!
\*   Pre-fix bug: marked Ready immediately before invoking OnTlsHandshakeCompleted(), allowing
\*   a concurrent FlushBuffers() to fire OnReceivedData() BEFORE OnTlsHandshakeCompleted()!
\*   Fixed: transitions Handshaking -> NotifyingHandshake so FlushBuffers() waits until callback finishes!
LibEventEndReadTls ==
    /\ libeventPC = "EndReadTls"
    /\ libeventInTls' = FALSE
    /\ tlsCSOwner' = IF MODEL_FIXED THEN "NONE" ELSE tlsCSOwner
    /\ IF tlsHandshakeState = "Handshaking"
       THEN /\ tcpTlsHandshaken' = TRUE
            /\ tlsHandshakeState' = IF MODEL_FIXED THEN "NotifyingHandshake" ELSE "Ready"
            /\ libeventPC' = "NotifyHandshake"
       ELSE /\ UNCHANGED <<tcpTlsHandshaken, tlsHandshakeState>>
            /\ libeventPC' = "Idle"
    /\ UNCHANGED <<tcpSelfAlive, tcpTlsActive, handshakeCallbackDone, dataBeforeHandshake,
                   tcpShouldShutdown, tcpOutBufPending, tcpActualShutdown,
                   callerSawBufPending, tcpCSOwner, callerInTls,
                   callerResettingSelf, libeventReadingSelf, handshakeDuringTeardown,
                   udpSockState, udpCSOwner, dnsCallbackRef, udpSentOnClosedFd,
                   callerPC, dnsPC>>

\* Step 2 of TryFinishHandshaking(): invokes OnTlsHandshakeCompleted() outside m_CSTls, then marks Ready
LibEventNotifyHandshake ==
    /\ libeventPC = "NotifyHandshake"
    /\ handshakeCallbackDone' = TRUE
    /\ tlsHandshakeState' = "Ready"
    /\ libeventPC' = "Idle"
    /\ UNCHANGED <<tcpSelfAlive, tcpTlsActive, tcpTlsHandshaken, dataBeforeHandshake,
                   tcpShouldShutdown, tcpOutBufPending, tcpActualShutdown,
                   callerSawBufPending, tcpCSOwner, tlsCSOwner, callerInTls,
                   libeventInTls, callerResettingSelf, libeventReadingSelf,
                   handshakeDuringTeardown, udpSockState, udpCSOwner, dnsCallbackRef,
                   udpSentOnClosedFd, callerPC, dnsPC>>

LibEventWriteDrain ==
    /\ libeventPC = "Idle"
    /\ tcpOutBufPending
    /\ IF MODEL_FIXED
       THEN tcpCSOwner = "NONE"
       ELSE TRUE
    /\ tcpOutBufPending' = FALSE
    /\ IF tcpShouldShutdown
       THEN tcpActualShutdown' = TRUE
       ELSE tcpActualShutdown' = tcpActualShutdown
    /\ UNCHANGED <<tcpSelfAlive, tcpTlsActive, tcpTlsHandshaken, tlsHandshakeState,
                   handshakeCallbackDone, dataBeforeHandshake, tcpShouldShutdown,
                   callerSawBufPending, tcpCSOwner, tlsCSOwner, callerInTls,
                   libeventInTls, callerResettingSelf, libeventReadingSelf,
                   handshakeDuringTeardown, udpSockState, udpCSOwner, dnsCallbackRef,
                   udpSentOnClosedFd, callerPC, libeventPC, dnsPC>>

-----------------------------------------------------------------------------
(* DnsThread: cUDPSendAfterLookup::OnFinished() *)

\* RawFd path (pre-fix): directly invokes sendto(m_MainSock) without locking or state check!
DnsExecuteRawFd ==
    /\ dnsPC = "Idle"
    /\ dnsCallbackRef = "RawFd"
    /\ dnsCallbackRef' = "None"
    /\ udpSentOnClosedFd' = (udpSentOnClosedFd \/ (udpSockState /= "Open"))
    /\ UNCHANGED <<tcpSelfAlive, tcpTlsActive, tcpTlsHandshaken, tlsHandshakeState,
                   handshakeCallbackDone, dataBeforeHandshake, tcpShouldShutdown,
                   tcpOutBufPending, tcpActualShutdown, callerSawBufPending, tcpCSOwner,
                   tlsCSOwner, callerInTls, libeventInTls, callerResettingSelf,
                   libeventReadingSelf, handshakeDuringTeardown, udpSockState,
                   udpCSOwner, callerPC, libeventPC, dnsPC>>

\* WeakPtr path (fixed): locks endpoint m_CS, checks udpSockState = "Open", then calls sendto()
DnsLockEndpoint ==
    /\ dnsPC = "Idle"
    /\ dnsCallbackRef = "WeakPtr"
    /\ udpCSOwner = "NONE"
    /\ udpCSOwner' = "Dns"
    /\ dnsPC' = "DnsSendUnderLock"
    /\ UNCHANGED <<tcpSelfAlive, tcpTlsActive, tcpTlsHandshaken, tlsHandshakeState,
                   handshakeCallbackDone, dataBeforeHandshake, tcpShouldShutdown,
                   tcpOutBufPending, tcpActualShutdown, callerSawBufPending, tcpCSOwner,
                   tlsCSOwner, callerInTls, libeventInTls, callerResettingSelf,
                   libeventReadingSelf, handshakeDuringTeardown, udpSockState,
                   dnsCallbackRef, udpSentOnClosedFd, callerPC, libeventPC>>

DnsSendAndUnlock ==
    /\ dnsPC = "DnsSendUnderLock"
    /\ IF udpSockState = "Open"
       THEN udpSentOnClosedFd' = (udpSentOnClosedFd \/ (udpSockState /= "Open"))
       ELSE UNCHANGED udpSentOnClosedFd
    /\ dnsCallbackRef' = "None"
    /\ udpCSOwner' = "NONE"
    /\ dnsPC' = "Idle"
    /\ UNCHANGED <<tcpSelfAlive, tcpTlsActive, tcpTlsHandshaken, tlsHandshakeState,
                   handshakeCallbackDone, dataBeforeHandshake, tcpShouldShutdown,
                   tcpOutBufPending, tcpActualShutdown, callerSawBufPending, tcpCSOwner,
                   tlsCSOwner, callerInTls, libeventInTls, callerResettingSelf,
                   libeventReadingSelf, handshakeDuringTeardown, udpSockState,
                   callerPC, libeventPC>>

-----------------------------------------------------------------------------
Next ==
    \/ CallerBeginTlsSend
    \/ CallerEndTlsSend
    \/ CallerFlushData
    \/ CallerBeginShutdown
    \/ CallerShutdownSetFlag
    \/ CallerFinishShutdown
    \/ CallerBeginClose
    \/ CallerEndClose
    \/ CallerUdpQueueDnsSend
    \/ CallerUdpClose
    \/ OsReuseClosedFd
    \/ LibEventBeginRead
    \/ LibEventReadTls
    \/ LibEventEndReadTls
    \/ LibEventNotifyHandshake
    \/ LibEventWriteDrain
    \/ DnsExecuteRawFd
    \/ DnsLockEndpoint
    \/ DnsSendAndUnlock

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
(* Safety Invariants *)

NoConcurrentTlsContextRace ==
    ~(callerInTls /\ libeventInTls)

NoConcurrentSelfPtrRace ==
    ~(callerResettingSelf /\ libeventReadingSelf)

NoLostShutdown ==
    (tcpShouldShutdown /\ ~tcpOutBufPending /\ callerPC = "Idle") => tcpActualShutdown

NoUdpFdUseAfterClose ==
    ~udpSentOnClosedFd

NoHandshakeDuringTeardown ==
    ~handshakeDuringTeardown

NoDataBeforeHandshakeCompleted ==
    ~dataBeforeHandshake

=============================================================================
