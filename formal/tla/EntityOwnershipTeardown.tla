--------------------------- MODULE EntityOwnershipTeardown ---------------------------
(*
 * TLA+ model of Cuberite Entity / BlockEntity / Player ownership and cross-pointer
 * teardown (Cuberite's #1 crash/UAF bug class across the audit):
 *
 * Models:
 *   - EntityA (e.g., Vehicle / Target / LovePartner / Chest BlockEntity)
 *     lifecycle: Alive -> QueuedDestroy -> RemovedFromWorld -> Freed
 *   - EntityB (e.g., Passenger m_Attachee, Spectator m_Spectating, Mate m_LovePartner,
 *     or Window viewer m_OpenedBy) holding a non-owning pointer refToA to EntityA
 *   - WorldTick executing Destroy(), Tick(), HandleWindowClick(), and RemoveEntity()
 *
 * Verifies:
 *   1. NoDoubleDestroyQueue: EntityA is never queued for removal more than once
 *   2. NoDanglingCrossPointer: EntityB NEVER dereferences refToA after EntityA is Freed
 *   3. NoUseAfterRemoveInTick: WorldTick never dereferences EntityA after it is Freed
 *   4. CleanTerminalState: once both entities finish teardown, no dangling links remain
 *
 * MODEL_FIXED = FALSE reproduces the real pre-fix UAFs (double Destroy queue,
 *   un-cleared m_LovePartner / m_Spectating / m_OpenedBy on OnRemoveFromWorld).
 * MODEL_FIXED = TRUE verifies all 4 invariants AND CHECK_DEADLOCK = TRUE!
 *)

EXTENDS Naturals

CONSTANTS
    MODEL_FIXED

VARIABLES
    stateA,            \* "Alive" | "QueuedDestroy" | "RemovedFromWorld" | "Freed"
    stateB,            \* "Alive" | "Freed"
    destroyQueueCount, \* Number of times EntityA was pushed to removal queue
    refBtoA,           \* TRUE while EntityB holds raw pointer to EntityA (m_Attachee / m_Spectating / m_LovePartner / m_OpenedBy)
    refAtoB,           \* TRUE while EntityA holds back-pointer to EntityB
    uafOccurred,       \* TRUE if EntityB or Tick dereferenced EntityA after stateA = "Freed"
    tickPhase          \* "Idle" | "InEntityBTick" | "InRemoveA"

vars == <<
    stateA, stateB, destroyQueueCount, refBtoA, refAtoB, uafOccurred, tickPhase
>>

Init ==
    /\ stateA = "Alive"
    /\ stateB = "Alive"
    /\ destroyQueueCount = 0
    /\ refBtoA = TRUE
    /\ refAtoB = TRUE
    /\ uafOccurred = FALSE
    /\ tickPhase = "Idle"

-----------------------------------------------------------------------------
(* EntityA::Destroy() — may be triggered multiple times before World removes it *)

DestroyA ==
    /\ tickPhase = "Idle"
    /\ stateA \in {"Alive", "QueuedDestroy"}
    /\ IF MODEL_FIXED
       THEN \* Guarded by if (m_bDestroyed) return; -> idempotent!
            IF stateA = "Alive"
            THEN /\ stateA' = "QueuedDestroy"
                 /\ destroyQueueCount' = destroyQueueCount + 1
            ELSE UNCHANGED <<stateA, destroyQueueCount>>
       ELSE \* Pre-fix: repeated Destroy() pushed EntityA onto removal queue twice!
            /\ stateA' = "QueuedDestroy"
            /\ destroyQueueCount' = destroyQueueCount + 1
    /\ UNCHANGED <<stateB, refBtoA, refAtoB, uafOccurred, tickPhase>>

(* World removes EntityA: OnRemoveFromWorld() -> erase OwnedEntity (Free) *)

BeginRemoveA ==
    /\ tickPhase = "Idle"
    /\ stateA = "QueuedDestroy"
    /\ stateA' = "RemovedFromWorld"
    /\ tickPhase' = "InRemoveA"
    /\ IF MODEL_FIXED
       THEN \* OnRemoveFromWorld() detaches all cross-entity links & closes open windows BEFORE free!
            /\ refBtoA' = FALSE
            /\ refAtoB' = FALSE
       ELSE \* Pre-fix: failed to clear m_LovePartner / m_Spectating / m_OpenedBy!
            /\ UNCHANGED <<refBtoA, refAtoB>>
    /\ UNCHANGED <<stateB, destroyQueueCount, uafOccurred>>

FinishFreeA ==
    /\ tickPhase = "InRemoveA"
    /\ stateA = "RemovedFromWorld"
    /\ stateA' = "Freed"
    /\ tickPhase' = "Idle"
    /\ UNCHANGED <<stateB, destroyQueueCount, refBtoA, refAtoB, uafOccurred>>

(* EntityB::Tick() / WindowClick() dereferences refBtoA if non-null *)

EntityBUseRefA ==
    /\ tickPhase = "Idle"
    /\ stateB = "Alive"
    /\ refBtoA = TRUE
    /\ uafOccurred' = (uafOccurred \/ (stateA = "Freed"))
    /\ UNCHANGED <<stateA, stateB, destroyQueueCount, refBtoA, refAtoB, tickPhase>>

(* EntityB itself is destroyed & detaches from EntityA *)

DestroyAndFreeB ==
    /\ tickPhase = "Idle"
    /\ stateB = "Alive"
    /\ stateB' = "Freed"
    /\ refBtoA' = FALSE
    /\ refAtoB' = FALSE
    /\ UNCHANGED <<stateA, destroyQueueCount, uafOccurred, tickPhase>>

\* Clean terminal stuttering step when both entities are Freed (enables CHECK_DEADLOCK TRUE!)
Terminated ==
    /\ stateA = "Freed"
    /\ stateB = "Freed"
    /\ tickPhase = "Idle"
    /\ UNCHANGED vars

-----------------------------------------------------------------------------
Next ==
    \/ DestroyA
    \/ BeginRemoveA
    \/ FinishFreeA
    \/ EntityBUseRefA
    \/ DestroyAndFreeB
    \/ Terminated

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
(* Safety Invariants *)

NoDoubleDestroyQueue ==
    destroyQueueCount <= 1

NoDanglingCrossPointer ==
    (stateA = "Freed") => ~refBtoA

NoUseAfterRemoveInTick ==
    ~uafOccurred

CleanTerminalState ==
    (stateA = "Freed" /\ stateB = "Freed") => (~refBtoA /\ ~refAtoB)

=============================================================================
