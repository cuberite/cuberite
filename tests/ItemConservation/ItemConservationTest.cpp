
// ItemConservationTest.cpp

// Verifies Cuberite's pure ItemTransferKernels and the opt-in runtime survival item
// conservation ledger (CUBERITE_ENABLE_ITEM_LEDGER).

#include "Globals.h"
#include "ItemLedger.h"
#include "ItemTransferKernels.h"
#include "../TestHelpers.h"

#include <atomic>
#include <thread>





namespace
{

std::atomic<int> g_ViolationCount{ 0 };
std::atomic<int> g_LastViolationKind{ -1 };

void OnLedgerViolation(
	ItemLedger::eViolationKind a_Kind,
	const char *,
	const ItemLedger::ItemKey &,
	int64_t
)
{
	g_LastViolationKind.store(static_cast<int>(a_Kind), std::memory_order_relaxed);
	g_ViolationCount.fetch_add(1, std::memory_order_relaxed);
}

}  // namespace





static void TestTransferMoveAndSwap(void)
{
	using ItemTransferKernels::ItemSlotState;

	// Standard stack merge preserves exact item count and respects MaxStack:
	ItemSlotState Src{ 264, 0, 40, 64, false };
	ItemSlotState Dst{ 264, 0, 50, 64, false };
	const int32_t Moved = ItemTransferKernels::TransferMove(Src, Dst, 32);
	TEST_EQUAL(Moved, 14);
	TEST_EQUAL(Src.Count, 26);
	TEST_EQUAL(Dst.Count, 64);
	TEST_EQUAL(Src.Count + Dst.Count, 90);

	// Moving into a read-only output slot is strictly rejected:
	ItemSlotState Output{ -1, 0, 0, 64, true };
	TEST_EQUAL(ItemTransferKernels::TransferMove(Src, Output, 10), 0);
	TEST_EQUAL(Src.Count, 26);
	TEST_EQUAL(Output.Count, 0);

	// Moving out of a read-only slot is rejected:
	ItemSlotState ReadOnlySrc{ 264, 0, 1, 64, true };
	ItemSlotState EmptyDst{ -1, 0, 0, 64, false };
	TEST_EQUAL(ItemTransferKernels::TransferMove(ReadOnlySrc, EmptyDst, 1), 0);
	TEST_EQUAL(ReadOnlySrc.Count, 1);
	TEST_EQUAL(EmptyDst.Count, 0);

	// Full drain empties source cleanly:
	TEST_EQUAL(ItemTransferKernels::TransferMove(Src, EmptyDst, 64), 26);
	TEST_EQUAL(Src.Count, 0);
	TEST_EQUAL(Src.ItemType, -1);
	TEST_EQUAL(EmptyDst.Count, 26);
	TEST_TRUE(ItemTransferKernels::IsValidSlot(Src));
	TEST_TRUE(ItemTransferKernels::IsValidSlot(EmptyDst));

	// Swap preserves multiset and refuses ReadOnly slots:
	ItemSlotState A{ 1, 0, 12, 64, false };
	ItemSlotState B{ 276, 0, 1, 1, false };
	TEST_TRUE(ItemTransferKernels::TransferSwap(A, B));
	TEST_EQUAL(A.ItemType, 276);
	TEST_EQUAL(A.Count, 1);
	TEST_EQUAL(B.ItemType, 1);
	TEST_EQUAL(B.Count, 12);
	TEST_FALSE(ItemTransferKernels::TransferSwap(A, Output));
	TEST_EQUAL(A.ItemType, 276);
	TEST_EQUAL(Output.Count, 0);
}





static void TestDistributePaintReadOnlyProtection(void)
{
	using ItemTransferKernels::ItemSlotState;

	// Slot 0 simulates crafting/anvil/furnace output (ReadOnly = true):
	ItemSlotState Cursor{ 264, 0, 10, 64, false };
	ItemSlotState Slots[4] = {
		{ -1, 0, 0, 64, true },   // Read-only output slot
		{ -1, 0, 0, 64, false },  // Empty writable slot
		{ 264, 0, 63, 64, false },  // Nearly full slot (space = 1)
		{ 1, 0, 5, 64, false },   // Incompatible item type
	};

	const int32_t TotalBefore = Cursor.Count + Slots[0].Count + Slots[1].Count + Slots[2].Count + Slots[3].Count;
	const int32_t Moved = ItemTransferKernels::TransferDistributePaint(Cursor, Slots, 4, 3);

	TEST_EQUAL(Moved, 4);  // 0 into slot 0 (RO), 3 into slot 1, 1 into slot 2, 0 into slot 3
	TEST_EQUAL(Slots[0].Count, 0);
	TEST_EQUAL(Slots[1].Count, 3);
	TEST_EQUAL(Slots[2].Count, 64);
	TEST_EQUAL(Slots[3].Count, 5);
	TEST_EQUAL(Cursor.Count, 6);
	const int32_t TotalAfter = Cursor.Count + Slots[0].Count + Slots[1].Count + Slots[2].Count + Slots[3].Count;
	TEST_EQUAL(TotalAfter, TotalBefore);
}





static void TestPickupSingleClaimNoDuplication(void)
{
	using ItemTransferKernels::ItemSlotState;

	// Regression test for two competing hoppers sucking the same cPickup in one tick:
	bool Collected = false;
	bool Ticking = true;
	ItemSlotState Pickup{ 264, 0, 16, 64, false };
	ItemSlotState Hopper1{ -1, 0, 0, 64, false };
	ItemSlotState Hopper2{ -1, 0, 0, 64, false };

	const int32_t Claim1 = ItemTransferKernels::TransferPickupClaim(Collected, Ticking, Pickup, Hopper1);
	const int32_t Claim2 = ItemTransferKernels::TransferPickupClaim(Collected, Ticking, Pickup, Hopper2);

	TEST_EQUAL(Claim1, 16);
	TEST_EQUAL(Claim2, 0);
	TEST_TRUE(Collected);
	TEST_EQUAL(Pickup.Count, 0);
	TEST_EQUAL(Hopper1.Count, 16);
	TEST_EQUAL(Hopper2.Count, 0);

	// Partial claim leaves remainder available for second hopper without duplication:
	bool Collected2 = false;
	ItemSlotState Pickup2{ 264, 0, 10, 64, false };
	ItemSlotState NearlyFull{ 264, 0, 60, 64, false };
	ItemSlotState SecondHopper{ -1, 0, 0, 64, false };

	TEST_EQUAL(ItemTransferKernels::TransferPickupClaim(Collected2, true, Pickup2, NearlyFull), 4);
	TEST_FALSE(Collected2);
	TEST_EQUAL(Pickup2.Count, 6);
	TEST_EQUAL(ItemTransferKernels::TransferPickupClaim(Collected2, true, Pickup2, SecondHopper), 6);
	TEST_TRUE(Collected2);
	TEST_EQUAL(Pickup2.Count, 0);
	TEST_EQUAL(NearlyFull.Count + SecondHopper.Count, 70);

	// Already collected (e.g. burning pickup) cannot be claimed:
	bool BurningCollected = true;
	ItemSlotState BurningPickup{ 264, 0, 5, 64, false };
	ItemSlotState Dest{ -1, 0, 0, 64, false };
	TEST_EQUAL(ItemTransferKernels::TransferPickupClaim(BurningCollected, true, BurningPickup, Dest), 0);
	TEST_EQUAL(Dest.Count, 0);
}





static void TestEnchantTransactionValidation(void)
{
	// Valid survival enchant:
	TEST_TRUE(ItemTransferKernels::ValidateEnchantTransaction(true, 1, 30, true, false, true, 3, 3, 2000, 1395));
	// Stale option with emptied/swapped slot 0 must be rejected (prevents stale-option dupe):
	TEST_FALSE(ItemTransferKernels::ValidateEnchantTransaction(false, 0, 30, true, false, true, 3, 3, 2000, 1395));
	TEST_FALSE(ItemTransferKernels::ValidateEnchantTransaction(false, 0, 30, true, true, false, 0, 1, 0, 0));
	// Level-0 or empty option must be rejected (prevents item destruction):
	TEST_FALSE(ItemTransferKernels::ValidateEnchantTransaction(true, 1, 0, true, false, true, 3, 1, 2000, 0));
	TEST_FALSE(ItemTransferKernels::ValidateEnchantTransaction(true, 1, 5, false, false, true, 3, 1, 2000, 50));
	// Non-lapis dye in slot 1 must be rejected in survival, allowed in creative:
	TEST_FALSE(ItemTransferKernels::ValidateEnchantTransaction(true, 1, 5, true, false, false, 64, 1, 2000, 50));
	TEST_TRUE(ItemTransferKernels::ValidateEnchantTransaction(true, 1, 5, true, true, false, 0, 1, 0, 0));
}





static void TestItemLedgerRuntimeEnforcement(void)
{
	ItemLedger::Reset();
	g_ViolationCount.store(0);
	g_LastViolationKind.store(-1);

	const ItemLedger::ItemKey Diamond{ 264, 0 };

	// Authorized mint and burn track exact global balance:
	ItemLedger::RecordMint(Diamond, 10, "BlockBreak");
	TEST_EQUAL(ItemLedger::GetBalance(Diamond), 10);
	TEST_EQUAL(ItemLedger::GetTotalBalance(), 10);

	// Balanced pure move transaction reports 0 violations:
	{
		ItemLedger::cScopedTransaction Tx("BalancedMove", true);
		ItemLedger::RecordTransferDelta(Diamond, -4);
		ItemLedger::RecordTransferDelta(Diamond, +4);
	}
	TEST_EQUAL(g_ViolationCount.load(), 0);

	// Nested transactions fold into parent and validate atomically:
	{
		ItemLedger::cScopedTransaction Outer("OuterTransfer", true);
		ItemLedger::RecordTransferDelta(Diamond, -3);
		{
			ItemLedger::cScopedTransaction Inner("InnerDeposit", true);
			ItemLedger::RecordTransferDelta(Diamond, +3);
		}
	}
	TEST_EQUAL(g_ViolationCount.load(), 0);

	// Simulated duplication (+1 net without matching removal) MUST trigger UnauthorizedMint:
	{
		ItemLedger::cScopedTransaction Tx("SimulatedDupe", true);
		ItemLedger::RecordTransferDelta(Diamond, +1);
	}
	TEST_EQUAL(g_ViolationCount.load(), 1);
	TEST_EQUAL(g_LastViolationKind.load(), static_cast<int>(ItemLedger::eViolationKind::UnauthorizedMint));

	// Simulated silent survival item loss (-2 net in exact tx) MUST trigger SilentLoss:
	{
		ItemLedger::cScopedTransaction Tx("SimulatedLoss", true);
		ItemLedger::RecordTransferDelta(Diamond, -2);
	}
	TEST_EQUAL(g_ViolationCount.load(), 2);
	TEST_EQUAL(g_LastViolationKind.load(), static_cast<int>(ItemLedger::eViolationKind::SilentLoss));

	// Over-burning past global balance triggers NegativeLedgerBalance:
	ItemLedger::RecordBurn(Diamond, 10, "Lava");
	TEST_EQUAL(ItemLedger::GetBalance(Diamond), 0);
	TEST_EQUAL(g_ViolationCount.load(), 2);
	ItemLedger::RecordBurn(Diamond, 1, "OverBurn");
	TEST_EQUAL(g_ViolationCount.load(), 3);
	TEST_EQUAL(g_LastViolationKind.load(), static_cast<int>(ItemLedger::eViolationKind::NegativeLedgerBalance));

	// Multithreaded thread-local transactions must not cross-contaminate:
	g_ViolationCount.store(0);
	auto Worker = [&]()
	{
		for (int i = 0; i < 64; ++i)
		{
			ItemLedger::cScopedTransaction Tx("ConcurrentMove", true);
			ItemLedger::RecordTransferDelta(Diamond, -1);
			ItemLedger::RecordTransferDelta(Diamond, +1);
		}
	};
	std::thread T1(Worker);
	std::thread T2(Worker);
	T1.join();
	T2.join();
	TEST_EQUAL(g_ViolationCount.load(), 0);
}





static void TestShiftClickAndDoubleClickConservation(void)
{
	using ItemTransferKernels::ItemSlotState;

	// Shift-click: tops up existing stack (slot 2) before empty slot (slot 1), skips ReadOnly slot 0:
	ItemSlotState Src{ 264, 0, 20, 64, false };
	ItemSlotState Dst[4] = {
		{ -1, 0, 0, 64, true },    // ReadOnly output slot
		{ -1, 0, 0, 64, false },   // Empty writable slot
		{ 264, 0, 50, 64, false }, // Existing partial stack (space = 14)
		{ 1, 0, 10, 64, false },   // Incompatible slot
	};
	const int32_t TotalBefore = Src.Count + Dst[0].Count + Dst[1].Count + Dst[2].Count + Dst[3].Count;
	const int32_t Moved = ItemTransferKernels::TransferShiftClick(Src, Dst, 4);
	TEST_EQUAL(Moved, 20);
	TEST_EQUAL(Src.Count, 0);
	TEST_EQUAL(Dst[0].Count, 0);   // Output slot untouched
	TEST_EQUAL(Dst[2].Count, 64);  // Existing stack topped up first (+14)
	TEST_EQUAL(Dst[1].Count, 6);   // Remainder placed in empty slot (+6)
	TEST_EQUAL(Dst[3].Count, 10);
	TEST_EQUAL(Src.Count + Dst[0].Count + Dst[1].Count + Dst[2].Count + Dst[3].Count, TotalBefore);

	// Double-click: collects partial stacks before full stacks, skips ReadOnly slot 0:
	ItemSlotState Cursor{ 264, 0, 10, 64, false };
	ItemSlotState Slots[4] = {
		{ 264, 0, 5, 64, true },   // ReadOnly slot must NOT be drained
		{ 264, 0, 64, 64, false }, // Full stack
		{ 264, 0, 12, 64, false }, // Partial stack (collected first!)
		{ 1, 0, 30, 64, false },   // Different item
	};
	const int32_t DblBefore = Cursor.Count + Slots[0].Count + Slots[1].Count + Slots[2].Count + Slots[3].Count;
	const int32_t Collected = ItemTransferKernels::TransferDoubleClick(Cursor, Slots, 4);
	TEST_EQUAL(Collected, 54);
	TEST_EQUAL(Cursor.Count, 64);
	TEST_EQUAL(Slots[0].Count, 5);   // ReadOnly untouched
	TEST_EQUAL(Slots[2].Count, 0);   // Partial stack drained first (-12)
	TEST_EQUAL(Slots[1].Count, 22);  // Full stack drained second (-42)
	TEST_EQUAL(Slots[3].Count, 30);
	TEST_EQUAL(Cursor.Count + Slots[0].Count + Slots[1].Count + Slots[2].Count + Slots[3].Count, DblBefore);
}





static void TestHopperPushAndTransformConservation(void)
{
	using ItemTransferKernels::ItemSlotState;

	// Hopper push succeeds on empty and partial slots, refuses full and ReadOnly slots without losing items:
	ItemSlotState Hopper{ 264, 0, 3, 64, false };
	ItemSlotState FullDst{ 264, 0, 64, 64, false };
	ItemSlotState ReadOnlyDst{ -1, 0, 0, 64, true };
	ItemSlotState PartialDst{ 264, 0, 63, 64, false };

	TEST_FALSE(ItemTransferKernels::TransferHopperPush(Hopper, FullDst));
	TEST_EQUAL(Hopper.Count, 3);
	TEST_FALSE(ItemTransferKernels::TransferHopperPush(Hopper, ReadOnlyDst));
	TEST_EQUAL(Hopper.Count, 3);
	TEST_TRUE(ItemTransferKernels::TransferHopperPush(Hopper, PartialDst));
	TEST_EQUAL(Hopper.Count, 2);
	TEST_EQUAL(PartialDst.Count, 64);
	TEST_FALSE(ItemTransferKernels::TransferHopperPush(Hopper, PartialDst));
	TEST_EQUAL(Hopper.Count, 2);

	// Atomic transform (e.g. 1 log -> 4 planks): fails cleanly when output cannot fit without burning input!
	ItemSlotState LogIn{ 17, 0, 2, 64, false };
	ItemSlotState PlanksFull{ 5, 0, 62, 64, false };
	TEST_FALSE(ItemTransferKernels::TransferTransform(LogIn, 1, PlanksFull, 5, 0, 4, 64));
	TEST_EQUAL(LogIn.Count, 2);
	TEST_EQUAL(PlanksFull.Count, 62);

	ItemSlotState PlanksRoom{ 5, 0, 60, 64, false };
	TEST_TRUE(ItemTransferKernels::TransferTransform(LogIn, 1, PlanksRoom, 5, 0, 4, 64));
	TEST_EQUAL(LogIn.Count, 1);
	TEST_EQUAL(PlanksRoom.Count, 64);
}





static void TestRecordTransformAndWorldCustodianAudit(void)
{
	ItemLedger::Reset();
	g_ViolationCount.store(0);
	g_LastViolationKind.store(-1);

	const ItemLedger::ItemKey Log{ 17, 0 };
	const ItemLedger::ItemKey Planks{ 5, 0 };

	// Mint 2 logs (source), craft 1 log -> 4 planks (transform):
	ItemLedger::RecordMint(Log, 2, "TreeChop");
	ItemLedger::RecordTransform({ { Log, 1 } }, { { Planks, 4 } }, "CraftPlanks");
	TEST_EQUAL(ItemLedger::GetBalance(Log), 1);
	TEST_EQUAL(ItemLedger::GetBalance(Planks), 4);
	TEST_EQUAL(g_ViolationCount.load(), 0);

	// Exact live custodian snapshot passes audit:
	ItemLedger::CustodianSnapshot ExactLive{ { Log, 1 }, { Planks, 4 } };
	TEST_TRUE(ItemLedger::VerifyCustodianSnapshot(ExactLive, "ExactAudit"));
	TEST_EQUAL(g_ViolationCount.load(), 0);

	// Extra item in live snapshot triggers UnauthorizedMint:
	ItemLedger::CustodianSnapshot DupedLive{ { Log, 2 }, { Planks, 4 } };
	TEST_FALSE(ItemLedger::VerifyCustodianSnapshot(DupedLive, "DupeAudit"));
	TEST_EQUAL(g_ViolationCount.load(), 1);
	TEST_EQUAL(g_LastViolationKind.load(), static_cast<int>(ItemLedger::eViolationKind::UnauthorizedMint));

	// Missing item in live snapshot triggers SilentLoss:
	ItemLedger::CustodianSnapshot LostLive{ { Log, 1 }, { Planks, 3 } };
	TEST_FALSE(ItemLedger::VerifyCustodianSnapshot(LostLive, "LossAudit"));
	TEST_EQUAL(g_ViolationCount.load(), 2);
	TEST_EQUAL(g_LastViolationKind.load(), static_cast<int>(ItemLedger::eViolationKind::SilentLoss));

	// Completely vanished key triggers SilentLoss:
	ItemLedger::CustodianSnapshot VanishedLive{ { Log, 1 } };
	TEST_FALSE(ItemLedger::VerifyCustodianSnapshot(VanishedLive, "VanishedAudit"));
	TEST_EQUAL(g_ViolationCount.load(), 3);
	TEST_EQUAL(g_LastViolationKind.load(), static_cast<int>(ItemLedger::eViolationKind::SilentLoss));
}





static void TestNumberSwapAndAnvilShiftClickConservation(void)
{
	using ItemTransferKernels::ItemSlotState;

	// Horse / Enchanting number-key swap must reject invalid item types without cloning or deleting:
	ItemSlotState HotbarDirt{ 3, 0, 16, 64, false };
	ItemSlotState HorseSaddle{ 329, 0, 1, 1, false };
	TEST_FALSE(ItemTransferKernels::TransferNumberSwap(HotbarDirt, HorseSaddle, false));
	TEST_EQUAL(HotbarDirt.ItemType, 3);
	TEST_EQUAL(HotbarDirt.Count, 16);
	TEST_EQUAL(HorseSaddle.ItemType, 329);
	TEST_EQUAL(HorseSaddle.Count, 1);

	// Valid empty hotbar <-> horse saddle swap succeeds cleanly:
	ItemSlotState EmptyHotbar{ -1, 0, 0, 64, false };
	TEST_TRUE(ItemTransferKernels::TransferNumberSwap(EmptyHotbar, HorseSaddle, true));
	TEST_EQUAL(EmptyHotbar.ItemType, 329);
	TEST_EQUAL(EmptyHotbar.Count, 1);
	TEST_EQUAL(HorseSaddle.Count, 0);

	// Anvil shift-click with partial inventory space (only 10 free for 64 renamed diamonds) MUST reject:
	ItemSlotState AnvilInput{ 264, 0, 64, 64, false };
	ItemSlotState AnvilResult{ 264, 0, 64, 64, true };
	ItemSlotState TightInv[2] = {
		{ 264, 0, 54, 64, false },
		{ 1, 0, 64, 64, false },
	};
	TEST_FALSE(ItemTransferKernels::TransferAnvilShiftClick(AnvilInput, AnvilResult, TightInv, 2, true));
	TEST_EQUAL(AnvilInput.Count, 64);
	TEST_EQUAL(TightInv[0].Count, 54);

	// With enough space (empty slot), anvil shift-click commits atomically and consumes input:
	ItemSlotState RoomyInv[2] = {
		{ 264, 0, 54, 64, false },
		{ -1, 0, 0, 64, false },
	};
	TEST_TRUE(ItemTransferKernels::TransferAnvilShiftClick(AnvilInput, AnvilResult, RoomyInv, 2, true));
	TEST_EQUAL(AnvilInput.Count, 0);
	TEST_EQUAL(AnvilResult.Count, 0);
	TEST_EQUAL(RoomyInv[0].Count + RoomyInv[1].Count, 118);
}





static void TestRightClickHalfAndTypedSlotConcept(void)
{
	using ItemTransferKernels::ItemSlotState;

	// Right-click empty-hand split: odd stack (5 -> 3 in cursor, 2 in slot), 1-item stack (1 -> 1, 0):
	ItemSlotState OddSlot{ 264, 0, 5, 64, false };
	ItemSlotState EmptyCursor{ -1, 0, 0, 64, false };
	TEST_EQUAL(ItemTransferKernels::TransferRightClickHalf(OddSlot, EmptyCursor), 3);
	TEST_EQUAL(EmptyCursor.Count, 3);
	TEST_EQUAL(OddSlot.Count, 2);

	ItemSlotState OneSlot{ 264, 0, 1, 64, false };
	ItemSlotState EmptyCursor2{ -1, 0, 0, 64, false };
	TEST_EQUAL(ItemTransferKernels::TransferRightClickHalf(OneSlot, EmptyCursor2), 1);
	TEST_EQUAL(EmptyCursor2.Count, 1);
	TEST_EQUAL(OneSlot.Count, 0);

	// Custom typed SlotConcept adapter simulating a restricted slot (e.g. horse armor or beacon)
	// verifies that the templated TransferMove / TransferSwap reject incompatible items directly:
	struct RestrictedSlot
	{
		ItemSlotState Inner;
		int32_t AllowedType;

		bool IsValid(void) const { return Inner.IsValid(); }
		bool IsEmpty(void) const { return Inner.IsEmpty(); }
		bool IsReadOnly(void) const { return Inner.IsReadOnly(); }
		int32_t GetCount(void) const { return Inner.GetCount(); }
		int32_t GetMaxStack(void) const { return Inner.GetMaxStack(); }
		bool CanStackWith(const ItemSlotState & a_Other) const { return Inner.CanStackWith(a_Other); }
		bool CanAcceptFrom(const ItemSlotState & a_Src) const
		{
			return !Inner.ReadOnly && (a_Src.IsEmpty() || (a_Src.ItemType == AllowedType));
		}
		int32_t ReceiveFrom(ItemSlotState & a_Src, int32_t a_Amount) { return Inner.ReceiveFrom(a_Src, a_Amount); }
		bool SwapWith(ItemSlotState & a_Other) { return Inner.SwapWith(a_Other); }
	};

	ItemSlotState Dirt{ 3, 0, 16, 64, false };
	ItemSlotState Saddle{ 329, 0, 1, 1, false };
	RestrictedSlot HorseSaddleSlot{ { -1, 0, 0, 1, false }, 329 };

	// Dirt is rejected by CanAcceptFrom; saddle is accepted cleanly:
	TEST_EQUAL(ItemTransferKernels::TransferMove(Dirt, HorseSaddleSlot, 16), 0);
	TEST_EQUAL(Dirt.Count, 16);
	TEST_EQUAL(HorseSaddleSlot.GetCount(), 0);
	TEST_EQUAL(ItemTransferKernels::TransferMove(Saddle, HorseSaddleSlot, 1), 1);
	TEST_EQUAL(Saddle.Count, 0);
	TEST_EQUAL(HorseSaddleSlot.GetCount(), 1);

	// Direct ReportViolation API (used by ~cOwnedItem() destructor drop-trap):
	ItemLedger::Reset();
	g_ViolationCount.store(0);
	g_LastViolationKind.store(-1);
	ItemLedger::ReportViolation(ItemLedger::eViolationKind::SilentLoss, "cOwnedItem::~cOwnedItem", { 264, 0 }, -1);
	TEST_EQUAL(g_ViolationCount.load(), 1);
	TEST_EQUAL(g_LastViolationKind.load(), static_cast<int>(ItemLedger::eViolationKind::SilentLoss));
}





IMPLEMENT_TEST_MAIN("ItemConservation",
	ItemLedger::SetViolationCallback(&OnLedgerViolation);
	TestTransferMoveAndSwap();
	TestDistributePaintReadOnlyProtection();
	TestPickupSingleClaimNoDuplication();
	TestEnchantTransactionValidation();
	TestItemLedgerRuntimeEnforcement();
	TestShiftClickAndDoubleClickConservation();
	TestHopperPushAndTransformConservation();
	TestRecordTransformAndWorldCustodianAudit();
	TestNumberSwapAndAnvilShiftClickConservation();
	TestRightClickHalfAndTypedSlotConcept();
	ItemLedger::SetViolationCallback(nullptr);
)
