--------------------------- MODULE ItemNonDuplication ---------------------------
(*
 * TLA+ model of strict in-memory survival item conservation outside explicit
 * Sources (mintedItems) and Sinks (burnedItems) across Cuberite's core
 * item custodians, entity/container lifecycles, and Lua hook boundaries:
 *
 *   Custodians:
 *     - p1Inv, p2Inv       : Player 1 & Player 2 inventories
 *     - p1Cursor           : Player 1 dragging cursor during window clicks/paint
 *     - chestItems         : Shared chest block entity (breakable while open!)
 *     - hopper1Items       : Hopper 1 pulling/pushing chest & sucking pickups
 *     - hopper2Items       : Hopper 2 competing on same pickup in the same tick
 *     - pickupItems        : World cPickup entity (ticking / collected / destroyed)
 *     - enchantSlot0       : Enchanting table slot 0 (+ cached option state)
 *     - craftOutSlot       : Crafting/anvil read-only output slot (lost on close if writable!)
 *     - worldFloorItems    : Dropped pickups on container break / window close / disconnect
 *
 *   Explicit Accounting Boundaries:
 *     - mintedItems        : Explicit authorized Sources (block break / loot / recipe output)
 *     - burnedItems        : Explicit authorized Sinks (fire / despawn / recipe input)
 *
 *   MODEL_FIXED = FALSE reproduces EIGHT real Cuberite duplication & silent-loss bugs:
 *     1. Hopper pickup double-suck: Hopper1 copies pickup and marks Destroy without clearing
 *        pickupItems/collected, so Hopper2 or P2 collects the same pickup in the same tick!
 *     2. Enchanting stale-option dupe: P1 puts item in slot 0 (caching enchant option),
 *        removes item from slot 0 without clearing cached option, then clicks enchant -> 2x item!
 *     3. Re-entrant HOOK_HOPPER_PULLING_ITEM stale-copy dupe: Hopper1 snapshots chest item,
 *        chest breaks/empties during hook, Hopper1 deposits stale copy!
 *     4. Re-entrant HOOK_HOPPER_PUSHING_ITEM silent-loss: Hopper1 pushes to chest, hook fills
 *        chest to cap, Hopper1 still decrements its own slot -> silent item destruction!
 *     5. Writable crafting output slot: paint writes into craftOutSlot, then window close
 *        skips slot 0 in TossItems -> silent item loss!
 *     6. Horse / Minecart-with-Chest death while window open: GetDrops() copies items without
 *        clearing or closing window -> player withdraws items AND collects dropped copy!
 *     7. Explosion destroying chest: Explodinator calls SetBlock(AIR) without DrainToPickups()
 *        -> all chest items silently destroyed!
 *     8. Double-click CollectItemsToHand over virtual crafting output -> steals output without
 *        consuming inputs!
 *
 *   MODEL_FIXED = TRUE exhaustively proves across all reachable interleavings:
 *     - NoNegativeCounts       : all custodian counts >= 0
 *     - NoItemDuplication      : TotalLiveItems <= InitialTotalItems + mintedItems
 *     - ExactConservation      : TotalLiveItems + burnedItems = InitialTotalItems + mintedItems
 *     - NoStaleEnchantOption   : enchantSlot0 = 0 => ~enchantOptionCached
 *     - NoWriteToReadOnlyOutput: craftOutSlot = 0
 *     - CHECK_DEADLOCK TRUE
 *)

EXTENDS Naturals

CONSTANTS
    MODEL_FIXED

InitialTotalItems == 5
ChestMaxCapacity == 2

VARIABLES
    \* Item custodians (all live survival items in the system):
    p1Inv,
    p2Inv,
    p1Cursor,
    chestItems,
    horseItems,
    hopper1Items,
    hopper2Items,
    pickupItems,
    enchantSlot0,
    craftOutSlot,
    worldFloorItems,

    \* Explicit Source / Sink accounting counters:
    mintedItems,
    burnedItems,

    \* Lifecycle / state flags:
    chestAlive,
    horseAlive,
    horseWindowOpen,
    pickupTicking,
    pickupCollected,
    enchantOptionCached,
    craftWindowOpen,
    p1Connected,

    \* Hopper 1 hook re-entrancy states (HOOK_HOPPER_PULLING_ITEM / HOOK_HOPPER_PUSHING_ITEM):
    hopperPullPC,          \* "Idle" | "InHook"
    hopperPushPC,          \* "Idle" | "InHook"

    \* Step bound so TLC explores finite reachable horizon cleanly + clean termination:
    opsRemaining

vars == <<
    p1Inv, p2Inv, p1Cursor, chestItems, horseItems, hopper1Items, hopper2Items,
    pickupItems, enchantSlot0, craftOutSlot, worldFloorItems,
    mintedItems, burnedItems,
    chestAlive, horseAlive, horseWindowOpen, pickupTicking, pickupCollected, enchantOptionCached,
    craftWindowOpen, p1Connected, hopperPullPC, hopperPushPC, opsRemaining
>>

TotalLiveItems ==
    p1Inv + p2Inv + p1Cursor + chestItems + horseItems + hopper1Items + hopper2Items +
    pickupItems + enchantSlot0 + craftOutSlot + worldFloorItems

Init ==
    /\ p1Inv = 1
    /\ p2Inv = 0
    /\ p1Cursor = 1
    /\ chestItems = 1
    /\ horseItems = 1
    /\ hopper1Items = 0
    /\ hopper2Items = 0
    /\ pickupItems = 1
    /\ enchantSlot0 = 0
    /\ craftOutSlot = 0
    /\ worldFloorItems = 0
    /\ mintedItems = 0
    /\ burnedItems = 0
    /\ chestAlive = TRUE
    /\ horseAlive = TRUE
    /\ horseWindowOpen = TRUE
    /\ pickupTicking = TRUE
    /\ pickupCollected = FALSE
    /\ enchantOptionCached = FALSE
    /\ craftWindowOpen = TRUE
    /\ p1Connected = TRUE
    /\ hopperPullPC = "Idle"
    /\ hopperPushPC = "Idle"
    /\ opsRemaining = 4

-----------------------------------------------------------------------------
(* 1. Hopper 1 / Hopper 2 / Player 2 competing on the same world cPickup *)

Hopper1SuckPickup ==
    /\ opsRemaining > 0
    /\ IF MODEL_FIXED THEN
           /\ pickupTicking
           /\ ~pickupCollected
           /\ pickupItems > 0
           /\ hopper1Items' = hopper1Items + pickupItems
           /\ pickupItems' = 0
           /\ pickupCollected' = TRUE
           /\ pickupTicking' = FALSE
       ELSE
           \* Pre-fix bug: Hopper1 copied pickup and queued Destroy() without clearing pickupItems/pickupCollected!
           /\ pickupItems > 0
           /\ hopper1Items' = hopper1Items + pickupItems
           /\ pickupTicking' = FALSE
           /\ UNCHANGED <<pickupItems, pickupCollected>>
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p1Inv, p2Inv, p1Cursor, chestItems, horseItems, hopper2Items,
                   enchantSlot0, craftOutSlot, worldFloorItems, mintedItems, burnedItems,
                   chestAlive, horseAlive, horseWindowOpen, enchantOptionCached, craftWindowOpen, p1Connected,
                   hopperPullPC, hopperPushPC>>

Hopper2SuckPickup ==
    /\ opsRemaining > 0
    /\ IF MODEL_FIXED THEN
           /\ pickupTicking
           /\ ~pickupCollected
           /\ pickupItems > 0
           /\ hopper2Items' = hopper2Items + pickupItems
           /\ pickupItems' = 0
           /\ pickupCollected' = TRUE
           /\ pickupTicking' = FALSE
       ELSE
           \* Pre-fix bug: Hopper2 did not check pickupTicking or pickupCollected!
           /\ pickupItems > 0
           /\ hopper2Items' = hopper2Items + pickupItems
           /\ pickupTicking' = FALSE
           /\ UNCHANGED <<pickupItems, pickupCollected>>
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p1Inv, p2Inv, p1Cursor, chestItems, horseItems, hopper1Items,
                   enchantSlot0, craftOutSlot, worldFloorItems, mintedItems, burnedItems,
                   chestAlive, horseAlive, horseWindowOpen, enchantOptionCached, craftWindowOpen, p1Connected,
                   hopperPullPC, hopperPushPC>>

Player2CollectPickup ==
    /\ opsRemaining > 0
    /\ pickupTicking
    /\ ~pickupCollected
    /\ pickupItems > 0
    /\ p2Inv' = p2Inv + pickupItems
    /\ pickupItems' = 0
    /\ pickupCollected' = TRUE
    /\ pickupTicking' = FALSE
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p1Inv, p1Cursor, chestItems, horseItems, hopper1Items, hopper2Items,
                   enchantSlot0, craftOutSlot, worldFloorItems, mintedItems, burnedItems,
                   chestAlive, horseAlive, horseWindowOpen, enchantOptionCached, craftWindowOpen, p1Connected,
                   hopperPullPC, hopperPushPC>>

\* Explicit Sink: burning pickup in fire/lava
PickupBurnInFire ==
    /\ opsRemaining > 0
    /\ pickupTicking
    /\ ~pickupCollected
    /\ pickupItems > 0
    /\ burnedItems' = burnedItems + pickupItems
    /\ pickupItems' = 0
    /\ pickupCollected' = TRUE
    /\ pickupTicking' = FALSE
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p1Inv, p2Inv, p1Cursor, chestItems, horseItems, hopper1Items, hopper2Items,
                   enchantSlot0, craftOutSlot, worldFloorItems, mintedItems,
                   chestAlive, horseAlive, horseWindowOpen, enchantOptionCached, craftWindowOpen, p1Connected,
                   hopperPullPC, hopperPushPC>>

\* Explicit Source: authorized mint (e.g. mining a block into chest/world)
AuthorizedBlockDropMint ==
    /\ opsRemaining > 0
    /\ mintedItems = 0
    /\ chestAlive
    /\ chestItems < ChestMaxCapacity
    /\ chestItems' = chestItems + 1
    /\ mintedItems' = mintedItems + 1
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p1Inv, p2Inv, p1Cursor, horseItems, hopper1Items, hopper2Items,
                   pickupItems, enchantSlot0, craftOutSlot, worldFloorItems, burnedItems,
                   chestAlive, horseAlive, horseWindowOpen, pickupTicking, pickupCollected, enchantOptionCached,
                   craftWindowOpen, p1Connected, hopperPullPC, hopperPushPC>>

-----------------------------------------------------------------------------
(* 2. Hopper 1 pulling from & pushing to Chest across Lua hooks + Chest break *)

Hopper1BeginPullFromChest ==
    /\ opsRemaining > 0
    /\ hopperPullPC = "Idle"
    /\ chestAlive
    /\ chestItems > 0
    /\ hopperPullPC' = "InHook"
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p1Inv, p2Inv, p1Cursor, chestItems, horseItems, hopper1Items, hopper2Items,
                   pickupItems, enchantSlot0, craftOutSlot, worldFloorItems,
                   mintedItems, burnedItems, chestAlive, horseAlive, horseWindowOpen, pickupTicking, pickupCollected,
                   enchantOptionCached, craftWindowOpen, p1Connected, hopperPushPC>>

Hopper1FinishPullFromChest ==
    /\ opsRemaining > 0
    /\ hopperPullPC = "InHook"
    /\ hopperPullPC' = "Idle"
    /\ IF MODEL_FIXED THEN
           \* Fixed: re-validate chestAlive & chestItems > 0 after HOOK_HOPPER_PULLING_ITEM returns!
           IF chestAlive /\ chestItems > 0 THEN
               /\ chestItems' = chestItems - 1
               /\ hopper1Items' = hopper1Items + 1
           ELSE
               UNCHANGED <<chestItems, hopper1Items>>
       ELSE
           \* Pre-fix bug: deposited stale snapshot even if chest became empty during hook!
           /\ hopper1Items' = hopper1Items + 1
           /\ chestItems' = IF chestItems > 0 THEN chestItems - 1 ELSE 0
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p1Inv, p2Inv, p1Cursor, horseItems, hopper2Items, pickupItems,
                   enchantSlot0, craftOutSlot, worldFloorItems, mintedItems, burnedItems,
                   chestAlive, horseAlive, horseWindowOpen, pickupTicking, pickupCollected, enchantOptionCached,
                   craftWindowOpen, p1Connected, hopperPushPC>>

Hopper1BeginPushToChest ==
    /\ opsRemaining > 0
    /\ hopperPushPC = "Idle"
    /\ chestAlive
    /\ hopper1Items > 0
    /\ chestItems < ChestMaxCapacity
    /\ hopperPushPC' = "InHook"
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p1Inv, p2Inv, p1Cursor, chestItems, horseItems, hopper1Items, hopper2Items,
                   pickupItems, enchantSlot0, craftOutSlot, worldFloorItems,
                   mintedItems, burnedItems, chestAlive, horseAlive, horseWindowOpen, pickupTicking, pickupCollected,
                   enchantOptionCached, craftWindowOpen, p1Connected, hopperPullPC>>

Hopper1FinishPushToChest ==
    /\ opsRemaining > 0
    /\ hopperPushPC = "InHook"
    /\ hopperPushPC' = "Idle"
    /\ IF MODEL_FIXED THEN
           \* Fixed: re-validate chestAlive, chest space, and hopper1Items > 0 after HOOK_HOPPER_PUSHING_ITEM!
           IF chestAlive /\ (chestItems < ChestMaxCapacity) /\ (hopper1Items > 0) THEN
               /\ chestItems' = chestItems + 1
               /\ hopper1Items' = hopper1Items - 1
           ELSE
               UNCHANGED <<chestItems, hopper1Items>>
       ELSE
           \* Pre-fix bug: ChangeSlotCount(chest, +1) clamped at ChestMaxCapacity while hopper1Items still lost -1!
           /\ chestItems' = IF chestAlive /\ (chestItems < ChestMaxCapacity) THEN chestItems + 1 ELSE chestItems
           /\ hopper1Items' = IF hopper1Items > 0 THEN hopper1Items - 1 ELSE 0
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p1Inv, p2Inv, p1Cursor, horseItems, hopper2Items, pickupItems,
                   enchantSlot0, craftOutSlot, worldFloorItems, mintedItems, burnedItems,
                   chestAlive, horseAlive, horseWindowOpen, pickupTicking, pickupCollected, enchantOptionCached,
                   craftWindowOpen, p1Connected, hopperPullPC>>

\* Player 2 breaks chest while open / during hopper hook (drops all chest items to world floor):
Player2BreakChest ==
    /\ opsRemaining > 0
    /\ chestAlive
    /\ worldFloorItems' = worldFloorItems + chestItems
    /\ chestItems' = 0
    /\ chestAlive' = FALSE
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p1Inv, p2Inv, p1Cursor, horseItems, hopper1Items, hopper2Items,
                   pickupItems, enchantSlot0, craftOutSlot, mintedItems, burnedItems,
                   horseAlive, horseWindowOpen, pickupTicking, pickupCollected, enchantOptionCached,
                   craftWindowOpen, p1Connected, hopperPullPC, hopperPushPC>>

-----------------------------------------------------------------------------
(* 3. Enchanting Table: place item -> remove item -> click enchant *)

Player1PlaceInEnchantSlot0 ==
    /\ opsRemaining > 0
    /\ p1Connected
    /\ p1Inv > 0
    /\ enchantSlot0 = 0
    /\ p1Inv' = p1Inv - 1
    /\ enchantSlot0' = 1
    /\ enchantOptionCached' = TRUE
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p2Inv, p1Cursor, chestItems, horseItems, hopper1Items, hopper2Items,
                   pickupItems, craftOutSlot, worldFloorItems, mintedItems, burnedItems,
                   chestAlive, horseAlive, horseWindowOpen, pickupTicking, pickupCollected, craftWindowOpen, p1Connected,
                   hopperPullPC, hopperPushPC>>

Player1TakeFromEnchantSlot0 ==
    /\ opsRemaining > 0
    /\ p1Connected
    /\ enchantSlot0 = 1
    /\ enchantSlot0' = 0
    /\ p1Inv' = p1Inv + 1
    /\ enchantOptionCached' = IF MODEL_FIXED THEN FALSE ELSE enchantOptionCached
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p2Inv, p1Cursor, chestItems, horseItems, hopper1Items, hopper2Items,
                   pickupItems, craftOutSlot, worldFloorItems, mintedItems, burnedItems,
                   chestAlive, horseAlive, horseWindowOpen, pickupTicking, pickupCollected, craftWindowOpen, p1Connected,
                   hopperPullPC, hopperPushPC>>

Player1ClickEnchant ==
    /\ opsRemaining > 0
    /\ p1Connected
    /\ enchantOptionCached
    /\ IF MODEL_FIXED THEN
           \* Fixed: requires enchantSlot0 = 1 (exact 1->1 in-place transform) and clears cache!
           /\ enchantSlot0 = 1
           /\ enchantSlot0' = 1
           /\ enchantOptionCached' = FALSE
       ELSE
           \* Pre-fix bug: stale cached option overwrote empty slot 0 with a second copy of the item!
           /\ enchantSlot0' = 1
           /\ enchantOptionCached' = FALSE
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p1Inv, p2Inv, p1Cursor, chestItems, horseItems, hopper1Items, hopper2Items,
                   pickupItems, craftOutSlot, worldFloorItems, mintedItems, burnedItems,
                   chestAlive, horseAlive, horseWindowOpen, pickupTicking, pickupCollected, craftWindowOpen, p1Connected,
                   hopperPullPC, hopperPushPC>>

-----------------------------------------------------------------------------
(* 4. Drag-painting across Crafting/Anvil output slot + window close / player disconnect *)

Player1PaintAcrossCraftOutput ==
    /\ opsRemaining > 0
    /\ p1Connected
    /\ craftWindowOpen
    /\ p1Cursor > 0
    /\ IF MODEL_FIXED THEN
           \* Fixed: IsSlotReadOnly(0) skips craftOutSlot; cursor keeps item intact!
           UNCHANGED <<p1Cursor, craftOutSlot>>
       ELSE
           \* Pre-fix bug: SetSlot(0) accepted paint item into output slot!
           /\ p1Cursor' = p1Cursor - 1
           /\ craftOutSlot' = craftOutSlot + 1
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p1Inv, p2Inv, chestItems, horseItems, hopper1Items, hopper2Items,
                   pickupItems, enchantSlot0, worldFloorItems, mintedItems, burnedItems,
                   chestAlive, horseAlive, horseWindowOpen, pickupTicking, pickupCollected, enchantOptionCached,
                   craftWindowOpen, p1Connected, hopperPullPC, hopperPushPC>>

Player1CloseCraftWindow ==
    /\ opsRemaining > 0
    /\ p1Connected
    /\ craftWindowOpen
    /\ craftWindowOpen' = FALSE
    \* OnPlayerRemoved calls TossItems(1, m_NumSlots), skipping output slot 0!
    /\ craftOutSlot' = 0
    /\ worldFloorItems' = worldFloorItems + p1Cursor
    /\ p1Cursor' = 0
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p1Inv, p2Inv, chestItems, horseItems, hopper1Items, hopper2Items,
                   pickupItems, enchantSlot0, mintedItems, burnedItems,
                   chestAlive, horseAlive, horseWindowOpen, pickupTicking, pickupCollected, enchantOptionCached,
                   p1Connected, hopperPullPC, hopperPushPC>>

\* Player 1 disconnects while holding cursor / temporary enchanting slot:
\* ClosedByPlayer tosses dragging item and temporary slots cleanly to world floor!
Player1Disconnect ==
    /\ opsRemaining > 0
    /\ p1Connected
    /\ p1Connected' = FALSE
    /\ craftWindowOpen' = FALSE
    /\ horseWindowOpen' = FALSE
    /\ worldFloorItems' = worldFloorItems + p1Cursor + enchantSlot0
    /\ p1Cursor' = 0
    /\ enchantSlot0' = 0
    /\ craftOutSlot' = 0
    /\ enchantOptionCached' = FALSE
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p1Inv, p2Inv, chestItems, horseItems, hopper1Items, hopper2Items,
                   pickupItems, mintedItems, burnedItems,
                   chestAlive, horseAlive, pickupTicking, pickupCollected,
                   hopperPullPC, hopperPushPC>>

\* Explosion destroys chest (Explodinator::DestroyBlock):
ExplosionDestroyChest ==
    /\ opsRemaining > 0
    /\ chestAlive
    /\ chestAlive' = FALSE
    /\ IF MODEL_FIXED THEN
           \* Fixed: DrainToPickups() drops stored chestItems before SetBlock(AIR)!
           /\ worldFloorItems' = worldFloorItems + chestItems
           /\ chestItems' = 0
       ELSE
           \* Pre-fix bug: SetBlock(AIR) erased block entity without DrainToPickups() -> silent loss!
           /\ chestItems' = 0
           /\ UNCHANGED worldFloorItems
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p1Inv, p2Inv, p1Cursor, horseItems, hopper1Items, hopper2Items,
                   pickupItems, enchantSlot0, craftOutSlot, mintedItems, burnedItems,
                   horseAlive, horseWindowOpen, pickupTicking, pickupCollected, enchantOptionCached,
                   craftWindowOpen, p1Connected, hopperPullPC, hopperPushPC>>

\* Horse / Minecart-with-Chest killed while player has its window open:
HorseOrCartKilled ==
    /\ opsRemaining > 0
    /\ horseAlive
    /\ horseAlive' = FALSE
    /\ IF MODEL_FIXED THEN
           \* Fixed: GetDrops() atomically drains horseItems AND closes window immediately!
           /\ worldFloorItems' = worldFloorItems + horseItems
           /\ horseItems' = 0
           /\ horseWindowOpen' = FALSE
       ELSE
           \* Pre-fix bug: GetDrops() copied horseItems without clearing or closing window!
           /\ worldFloorItems' = worldFloorItems + horseItems
           /\ UNCHANGED <<horseItems, horseWindowOpen>>
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p1Inv, p2Inv, p1Cursor, chestItems, hopper1Items, hopper2Items,
                   pickupItems, enchantSlot0, craftOutSlot, mintedItems, burnedItems,
                   chestAlive, pickupTicking, pickupCollected, enchantOptionCached,
                   craftWindowOpen, p1Connected, hopperPullPC, hopperPushPC>>

Player1WithdrawFromHorseWindow ==
    /\ opsRemaining > 0
    /\ p1Connected
    /\ horseWindowOpen
    /\ horseItems > 0
    /\ p1Inv' = p1Inv + horseItems
    /\ horseItems' = 0
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p2Inv, p1Cursor, chestItems, hopper1Items, hopper2Items,
                   pickupItems, enchantSlot0, craftOutSlot, worldFloorItems, mintedItems, burnedItems,
                   chestAlive, horseAlive, horseWindowOpen, pickupTicking, pickupCollected,
                   enchantOptionCached, craftWindowOpen, p1Connected, hopperPullPC, hopperPushPC>>

Player1DoubleClickCollect ==
    /\ opsRemaining > 0
    /\ p1Connected
    /\ craftWindowOpen
    /\ p1Cursor > 0
    /\ IF MODEL_FIXED THEN
           \* Fixed: CollectItemsToHand skips IsSlotReadOnly virtual crafting output!
           UNCHANGED p1Cursor
       ELSE
           \* Pre-fix bug: CollectItemsToHand stole virtual crafting output without consuming inputs!
           p1Cursor' = p1Cursor + 1
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p1Inv, p2Inv, chestItems, horseItems, hopper1Items, hopper2Items,
                   pickupItems, enchantSlot0, craftOutSlot, worldFloorItems, mintedItems, burnedItems,
                   chestAlive, horseAlive, horseWindowOpen, pickupTicking, pickupCollected,
                   enchantOptionCached, craftWindowOpen, p1Connected, hopperPullPC, hopperPushPC>>

-----------------------------------------------------------------------------
(* Clean terminal stuttering step once operation budget finishes (enables CHECK_DEADLOCK TRUE) *)

Terminated ==
    /\ opsRemaining = 0
    /\ UNCHANGED vars

IdleTick ==
    /\ opsRemaining > 0
    /\ opsRemaining' = opsRemaining - 1
    /\ UNCHANGED <<p1Inv, p2Inv, p1Cursor, chestItems, horseItems, hopper1Items, hopper2Items,
                   pickupItems, enchantSlot0, craftOutSlot, worldFloorItems,
                   mintedItems, burnedItems, chestAlive, horseAlive, horseWindowOpen, pickupTicking, pickupCollected,
                   enchantOptionCached, craftWindowOpen, p1Connected, hopperPullPC, hopperPushPC>>

Next ==
    \/ Hopper1SuckPickup
    \/ Hopper2SuckPickup
    \/ Player2CollectPickup
    \/ PickupBurnInFire
    \/ AuthorizedBlockDropMint
    \/ Hopper1BeginPullFromChest
    \/ Hopper1FinishPullFromChest
    \/ Hopper1BeginPushToChest
    \/ Hopper1FinishPushToChest
    \/ Player2BreakChest
    \/ ExplosionDestroyChest
    \/ HorseOrCartKilled
    \/ Player1WithdrawFromHorseWindow
    \/ Player1DoubleClickCollect
    \/ Player1PlaceInEnchantSlot0
    \/ Player1TakeFromEnchantSlot0
    \/ Player1ClickEnchant
    \/ Player1PaintAcrossCraftOutput
    \/ Player1CloseCraftWindow
    \/ Player1Disconnect
    \/ IdleTick
    \/ Terminated

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
(* Strict Conservation & Non-Duplication Invariants *)

NoNegativeCounts ==
    /\ p1Inv >= 0 /\ p2Inv >= 0 /\ p1Cursor >= 0
    /\ chestItems >= 0 /\ horseItems >= 0 /\ hopper1Items >= 0 /\ hopper2Items >= 0
    /\ pickupItems >= 0 /\ enchantSlot0 >= 0 /\ craftOutSlot >= 0
    /\ worldFloorItems >= 0 /\ mintedItems >= 0 /\ burnedItems >= 0

NoItemDuplication ==
    TotalLiveItems <= InitialTotalItems + mintedItems

ExactConservation ==
    TotalLiveItems + burnedItems = InitialTotalItems + mintedItems

NoStaleEnchantOption ==
    (enchantSlot0 = 0) => ~enchantOptionCached

NoWriteToReadOnlyOutput ==
    craftOutSlot = 0

=============================================================================
