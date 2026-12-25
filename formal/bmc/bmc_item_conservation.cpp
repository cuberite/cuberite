// Bounded Model Checking harness (ESBMC / CBMC) for Cuberite in-memory item conservation kernels.
// Directly #includes ../../src/ItemTransferKernels.h so verification checks the actual production TCB:
//   - verify_transfer_move: exact multiset conservation, stack bounds, ReadOnly protection
//   - verify_transfer_swap: exact multiset conservation, ReadOnly protection
//   - verify_distribute_paint: cursor + 4 slots (including ReadOnly crafting/anvil output slot)
//   - verify_pickup_single_claim: two competing hoppers/players on one cPickup (reproduces HopperEntity dupe under BMC_TEST_BUGGY)
//   - verify_enchant_validate: rejects stale/emptied slot 0, level-0 options, invalid lapis

#include "../../src/ItemTransferKernels.h"

#include <cassert>
#include <cstdint>

extern "C" {
	int32_t __VERIFIER_nondet_int();
	bool __VERIFIER_nondet_bool();
	void __VERIFIER_assume(int);
}

using ItemTransferKernels::ItemSlotState;

static ItemSlotState nondet_valid_slot(bool a_ReadOnly)
{
	ItemSlotState S{};
	S.ItemType = __VERIFIER_nondet_int();
	S.ItemDamage = __VERIFIER_nondet_int();
	S.Count = __VERIFIER_nondet_int();
	S.MaxStack = __VERIFIER_nondet_int();
	S.ReadOnly = a_ReadOnly;
	__VERIFIER_assume((S.MaxStack == 1) || (S.MaxStack == 16) || (S.MaxStack == 64));
	__VERIFIER_assume((S.Count >= 0) && (S.Count <= S.MaxStack));
	__VERIFIER_assume((S.ItemDamage >= 0) && (S.ItemDamage <= 3));
	if (S.Count == 0)
	{
		__VERIFIER_assume(S.ItemType == -1);
	}
	else
	{
		__VERIFIER_assume((S.ItemType >= 1) && (S.ItemType <= 4));
	}
	return S;
}

static int64_t count_item(const ItemSlotState & a_S, int32_t a_Type, int32_t a_Dmg)
{
	return ((a_S.Count > 0) && (a_S.ItemType == a_Type) && (a_S.ItemDamage == a_Dmg))
		? static_cast<int64_t>(a_S.Count)
		: 0;
}

void verify_transfer_move()
{
	const bool SrcRO = __VERIFIER_nondet_bool();
	const bool DstRO = __VERIFIER_nondet_bool();
	ItemSlotState Src = nondet_valid_slot(SrcRO);
	ItemSlotState Dst = nondet_valid_slot(DstRO);
	const int32_t MaxMove = __VERIFIER_nondet_int();
	__VERIFIER_assume((MaxMove >= -10) && (MaxMove <= 128));

	const int32_t ProbeType = __VERIFIER_nondet_int();
	const int32_t ProbeDmg = __VERIFIER_nondet_int();
	__VERIFIER_assume((ProbeType >= 1) && (ProbeType <= 4));
	__VERIFIER_assume((ProbeDmg >= 0) && (ProbeDmg <= 3));

	const int64_t BeforeTotal = static_cast<int64_t>(Src.Count) + static_cast<int64_t>(Dst.Count);
	const int64_t BeforeProbe = count_item(Src, ProbeType, ProbeDmg) + count_item(Dst, ProbeType, ProbeDmg);
	const ItemSlotState DstSnapshot = Dst;

	const int32_t Moved = ItemTransferKernels::TransferMove(Src, Dst, MaxMove);

	const int64_t AfterTotal = static_cast<int64_t>(Src.Count) + static_cast<int64_t>(Dst.Count);
	const int64_t AfterProbe = count_item(Src, ProbeType, ProbeDmg) + count_item(Dst, ProbeType, ProbeDmg);

	assert(Moved >= 0);
	assert(ItemTransferKernels::IsValidSlot(Src));
	assert(ItemTransferKernels::IsValidSlot(Dst));
	assert(AfterTotal == BeforeTotal);
	assert(AfterProbe == BeforeProbe);
	if (DstRO)
	{
		assert(Moved == 0);
		assert(Dst.Count == DstSnapshot.Count);
		assert(Dst.ItemType == DstSnapshot.ItemType);
	}
}

void verify_transfer_swap()
{
	const bool ARO = __VERIFIER_nondet_bool();
	const bool BRO = __VERIFIER_nondet_bool();
	ItemSlotState A = nondet_valid_slot(ARO);
	ItemSlotState B = nondet_valid_slot(BRO);

	const int32_t ProbeType = __VERIFIER_nondet_int();
	const int32_t ProbeDmg = __VERIFIER_nondet_int();
	__VERIFIER_assume((ProbeType >= 1) && (ProbeType <= 4));
	__VERIFIER_assume((ProbeDmg >= 0) && (ProbeDmg <= 3));

	const int64_t BeforeTotal = static_cast<int64_t>(A.Count) + static_cast<int64_t>(B.Count);
	const int64_t BeforeProbe = count_item(A, ProbeType, ProbeDmg) + count_item(B, ProbeType, ProbeDmg);
	const ItemSlotState SnapA = A;
	const ItemSlotState SnapB = B;

	const bool Swapped = ItemTransferKernels::TransferSwap(A, B);

	const int64_t AfterTotal = static_cast<int64_t>(A.Count) + static_cast<int64_t>(B.Count);
	const int64_t AfterProbe = count_item(A, ProbeType, ProbeDmg) + count_item(B, ProbeType, ProbeDmg);

	assert(ItemTransferKernels::IsValidSlot(A));
	assert(ItemTransferKernels::IsValidSlot(B));
	assert(AfterTotal == BeforeTotal);
	assert(AfterProbe == BeforeProbe);
	if (ARO || BRO)
	{
		assert(!Swapped);
		assert(A.Count == SnapA.Count);
		assert(B.Count == SnapB.Count);
	}
}

void verify_distribute_paint()
{
	ItemSlotState Cursor = nondet_valid_slot(false);
	ItemSlotState Slots[4];
	// Slot 0 models a read-only crafting/anvil/furnace output slot:
	Slots[0] = nondet_valid_slot(true);
	Slots[1] = nondet_valid_slot(false);
	Slots[2] = nondet_valid_slot(false);
	Slots[3] = nondet_valid_slot(false);
	const int32_t PerSlot = __VERIFIER_nondet_int();
	__VERIFIER_assume((PerSlot >= -4) && (PerSlot <= 64));

	const int32_t ProbeType = __VERIFIER_nondet_int();
	const int32_t ProbeDmg = __VERIFIER_nondet_int();
	__VERIFIER_assume((ProbeType >= 1) && (ProbeType <= 4));
	__VERIFIER_assume((ProbeDmg >= 0) && (ProbeDmg <= 3));

	int64_t BeforeTotal = Cursor.Count;
	int64_t BeforeProbe = count_item(Cursor, ProbeType, ProbeDmg);
	for (size_t i = 0; i < 4; ++i)
	{
		BeforeTotal += Slots[i].Count;
		BeforeProbe += count_item(Slots[i], ProbeType, ProbeDmg);
	}
	const ItemSlotState OutputBefore = Slots[0];

#ifdef BMC_TEST_BUGGY
	// Pre-fix bug: writing directly into crafting output slot 0 and later discarding output on close:
	if ((Cursor.Count > 0) && (PerSlot > 0) && (Slots[0].Count == 0))
	{
		const int32_t Place = (PerSlot < Cursor.Count) ? PerSlot : Cursor.Count;
		Slots[0] = Cursor;
		Slots[0].Count = Place;
		Cursor.Count -= Place;
	}
#else
	const int32_t Moved = ItemTransferKernels::TransferDistributePaint(Cursor, Slots, 4, PerSlot);
	assert(Moved >= 0);
#endif

	int64_t AfterTotal = Cursor.Count;
	int64_t AfterProbe = count_item(Cursor, ProbeType, ProbeDmg);
	for (size_t i = 0; i < 4; ++i)
	{
		assert(ItemTransferKernels::IsValidSlot(Slots[i]));
		AfterTotal += Slots[i].Count;
		AfterProbe += count_item(Slots[i], ProbeType, ProbeDmg);
	}

	assert(ItemTransferKernels::IsValidSlot(Cursor));
	assert(AfterTotal == BeforeTotal);
	assert(AfterProbe == BeforeProbe);
	// Output slot must never absorb cursor items during paint:
	assert(Slots[0].Count == OutputBefore.Count);
	assert(Slots[0].ItemType == OutputBefore.ItemType);
}

void verify_pickup_single_claim()
{
	ItemSlotState Pickup = nondet_valid_slot(false);
	__VERIFIER_assume(Pickup.Count > 0);
	ItemSlotState Hopper1 = nondet_valid_slot(false);
	ItemSlotState Hopper2 = nondet_valid_slot(false);
	bool Collected = __VERIFIER_nondet_bool();
	bool Ticking = __VERIFIER_nondet_bool();

	const int64_t BeforeTotal =
		static_cast<int64_t>(Pickup.Count) +
		static_cast<int64_t>(Hopper1.Count) +
		static_cast<int64_t>(Hopper2.Count);

#ifdef BMC_TEST_BUGGY
	// Pre-fix cHopperEntity::TrySuckPickupIn bug: copied Pickup into Hopper1 and called Destroy()
	// without checking or setting Collected/Ticking or emptying Pickup, so Hopper2 in the same tick copied it again!
	(void)Collected;
	(void)Ticking;
	if (Hopper1.Count == 0)
	{
		Hopper1 = Pickup;
	}
	if (Hopper2.Count == 0)
	{
		Hopper2 = Pickup;
	}
#else
	(void)ItemTransferKernels::TransferPickupClaim(Collected, Ticking, Pickup, Hopper1);
	(void)ItemTransferKernels::TransferPickupClaim(Collected, Ticking, Pickup, Hopper2);
#endif

	const int64_t AfterTotal =
		static_cast<int64_t>(Pickup.Count) +
		static_cast<int64_t>(Hopper1.Count) +
		static_cast<int64_t>(Hopper2.Count);

	assert(ItemTransferKernels::IsValidSlot(Pickup));
	assert(ItemTransferKernels::IsValidSlot(Hopper1));
	assert(ItemTransferKernels::IsValidSlot(Hopper2));
	// Exact conservation across pickup + both competing hoppers (no duplication!):
	assert(AfterTotal == BeforeTotal);
}

void verify_enchant_validate()
{
	const bool HasValidTarget = __VERIFIER_nondet_bool();
	const int32_t TargetCount = __VERIFIER_nondet_int();
	const int32_t OptionLevel = __VERIFIER_nondet_int();
	const bool HasValidOption = __VERIFIER_nondet_bool();
	const bool IsCreative = __VERIFIER_nondet_bool();
	const bool IsValidLapis = __VERIFIER_nondet_bool();
	const int32_t LapisCount = __VERIFIER_nondet_int();
	const int32_t LapisCost = __VERIFIER_nondet_int();
	const int32_t PlayerXp = __VERIFIER_nondet_int();
	const int32_t RequiredXp = __VERIFIER_nondet_int();

	__VERIFIER_assume((TargetCount >= 0) && (TargetCount <= 64));
	__VERIFIER_assume((OptionLevel >= -1) && (OptionLevel <= 30));
	__VERIFIER_assume((LapisCount >= 0) && (LapisCount <= 64));
	__VERIFIER_assume((LapisCost >= 0) && (LapisCost <= 4));
	__VERIFIER_assume((PlayerXp >= 0) && (PlayerXp <= 10000));
	__VERIFIER_assume((RequiredXp >= -10) && (RequiredXp <= 10000));

	const bool Allowed = ItemTransferKernels::ValidateEnchantTransaction(
		HasValidTarget,
		TargetCount,
		OptionLevel,
		HasValidOption,
		IsCreative,
		IsValidLapis,
		LapisCount,
		LapisCost,
		PlayerXp,
		RequiredXp
	);

	if (Allowed)
	{
		// Must never allow enchanting an empty/swapped slot (stale-option dupe) or level-0/empty option (item destruction):
		assert(HasValidTarget);
		assert(TargetCount == 1);
		assert(OptionLevel > 0);
		assert(HasValidOption);
		if (!IsCreative)
		{
			assert(IsValidLapis);
			assert((LapisCost >= 1) && (LapisCost <= 3));
			assert(LapisCount >= LapisCost);
			assert((RequiredXp >= 0) && (PlayerXp >= RequiredXp));
		}
	}
}

void verify_shift_click()
{
	ItemSlotState Src = nondet_valid_slot(false);
	ItemSlotState Dst[4];
	Dst[0] = nondet_valid_slot(true);   // Read-only output slot
	Dst[1] = nondet_valid_slot(false);
	Dst[2] = nondet_valid_slot(false);
	Dst[3] = nondet_valid_slot(false);

	const int32_t ProbeType = __VERIFIER_nondet_int();
	const int32_t ProbeDmg = __VERIFIER_nondet_int();
	__VERIFIER_assume((ProbeType >= 1) && (ProbeType <= 4));
	__VERIFIER_assume((ProbeDmg >= 0) && (ProbeDmg <= 3));

	int64_t BeforeTotal = Src.Count;
	int64_t BeforeProbe = count_item(Src, ProbeType, ProbeDmg);
	for (size_t i = 0; i < 4; ++i)
	{
		BeforeTotal += Dst[i].Count;
		BeforeProbe += count_item(Dst[i], ProbeType, ProbeDmg);
	}
	const ItemSlotState OutputBefore = Dst[0];

	const int32_t Moved = ItemTransferKernels::TransferShiftClick(Src, Dst, 4);
	assert(Moved >= 0);

	int64_t AfterTotal = Src.Count;
	int64_t AfterProbe = count_item(Src, ProbeType, ProbeDmg);
	for (size_t i = 0; i < 4; ++i)
	{
		assert(ItemTransferKernels::IsValidSlot(Dst[i]));
		AfterTotal += Dst[i].Count;
		AfterProbe += count_item(Dst[i], ProbeType, ProbeDmg);
	}
	assert(ItemTransferKernels::IsValidSlot(Src));
	assert(AfterTotal == BeforeTotal);
	assert(AfterProbe == BeforeProbe);
	assert(Dst[0].Count == OutputBefore.Count);
	assert(Dst[0].ItemType == OutputBefore.ItemType);
}

void verify_double_click()
{
	ItemSlotState Cursor = nondet_valid_slot(false);
	ItemSlotState Slots[4];
	Slots[0] = nondet_valid_slot(true);   // Read-only slot must not be drained
	Slots[1] = nondet_valid_slot(false);
	Slots[2] = nondet_valid_slot(false);
	Slots[3] = nondet_valid_slot(false);

	const int32_t ProbeType = __VERIFIER_nondet_int();
	const int32_t ProbeDmg = __VERIFIER_nondet_int();
	__VERIFIER_assume((ProbeType >= 1) && (ProbeType <= 4));
	__VERIFIER_assume((ProbeDmg >= 0) && (ProbeDmg <= 3));

	int64_t BeforeTotal = Cursor.Count;
	int64_t BeforeProbe = count_item(Cursor, ProbeType, ProbeDmg);
	for (size_t i = 0; i < 4; ++i)
	{
		BeforeTotal += Slots[i].Count;
		BeforeProbe += count_item(Slots[i], ProbeType, ProbeDmg);
	}
	const ItemSlotState ReadOnlyBefore = Slots[0];

	const int32_t Collected = ItemTransferKernels::TransferDoubleClick(Cursor, Slots, 4);
	assert(Collected >= 0);

	int64_t AfterTotal = Cursor.Count;
	int64_t AfterProbe = count_item(Cursor, ProbeType, ProbeDmg);
	for (size_t i = 0; i < 4; ++i)
	{
		assert(ItemTransferKernels::IsValidSlot(Slots[i]));
		AfterTotal += Slots[i].Count;
		AfterProbe += count_item(Slots[i], ProbeType, ProbeDmg);
	}
	assert(ItemTransferKernels::IsValidSlot(Cursor));
	assert(AfterTotal == BeforeTotal);
	assert(AfterProbe == BeforeProbe);
	assert(Slots[0].Count == ReadOnlyBefore.Count);
	assert(Slots[0].ItemType == ReadOnlyBefore.ItemType);
}

void verify_hopper_push()
{
	ItemSlotState Hopper = nondet_valid_slot(false);
	const bool DstRO = __VERIFIER_nondet_bool();
	ItemSlotState Dst = nondet_valid_slot(DstRO);

	const int64_t BeforeTotal = static_cast<int64_t>(Hopper.Count) + static_cast<int64_t>(Dst.Count);

#ifdef BMC_TEST_BUGGY
	// Pre-fix MoveItemsToSlot bug: if HOOK_HOPPER_PUSHING_ITEM filled Dst to MaxStack,
	// ChangeSlotCount(Dst, +1) clamped/no-op'd while Hopper was still decremented (-1 silent loss!):
	if ((Hopper.Count > 0) && (Dst.Count == Dst.MaxStack))
	{
		Hopper.Count -= 1;
	}
#else
	(void)ItemTransferKernels::TransferHopperPush(Hopper, Dst);
#endif

	const int64_t AfterTotal = static_cast<int64_t>(Hopper.Count) + static_cast<int64_t>(Dst.Count);
	assert(ItemTransferKernels::IsValidSlot(Hopper));
	assert(ItemTransferKernels::IsValidSlot(Dst));
	assert(AfterTotal == BeforeTotal);
}

void verify_transform()
{
	ItemSlotState Input = nondet_valid_slot(false);
	ItemSlotState Output = nondet_valid_slot(false);
	const int32_t Consume = __VERIFIER_nondet_int();
	const int32_t OutType = __VERIFIER_nondet_int();
	const int32_t OutDmg = __VERIFIER_nondet_int();
	const int32_t OutCount = __VERIFIER_nondet_int();
	const int32_t OutMax = __VERIFIER_nondet_int();
	__VERIFIER_assume((Consume >= 0) && (Consume <= 8));
	__VERIFIER_assume((OutType >= -1) && (OutType <= 4));
	__VERIFIER_assume((OutDmg >= 0) && (OutDmg <= 3));
	__VERIFIER_assume((OutCount >= 0) && (OutCount <= 8));
	__VERIFIER_assume((OutMax == 1) || (OutMax == 16) || (OutMax == 64));

	const ItemSlotState InBefore = Input;
	const ItemSlotState OutBefore = Output;

	const bool Ok = ItemTransferKernels::TransferTransform(Input, Consume, Output, OutType, OutDmg, OutCount, OutMax);

	assert(ItemTransferKernels::IsValidSlot(Input));
	assert(ItemTransferKernels::IsValidSlot(Output));
	if (Ok)
	{
		// Exact atomic burn of Consume inputs paired with exact mint of OutCount outputs:
		assert(Input.Count == (InBefore.Count - Consume));
		assert(Output.Count == (OutBefore.Count + OutCount));
		assert(Output.ItemType == OutType);
		assert(Output.ItemDamage == OutDmg);
	}
	else
	{
		// Failed transform must be an exact no-op (no partial input burn or output overwrite!):
		assert(Input.Count == InBefore.Count);
		assert(Input.ItemType == InBefore.ItemType);
		assert(Output.Count == OutBefore.Count);
		assert(Output.ItemType == OutBefore.ItemType);
	}
}

void verify_number_swap()
{
	ItemSlotState Hotbar = nondet_valid_slot(false);
	const bool TargetRO = __VERIFIER_nondet_bool();
	ItemSlotState Target = nondet_valid_slot(TargetRO);
	const bool TargetAccepts = __VERIFIER_nondet_bool();

	const int64_t BeforeTotal = static_cast<int64_t>(Hotbar.Count) + static_cast<int64_t>(Target.Count);
	const ItemSlotState HotbarSnap = Hotbar;
	const ItemSlotState TargetSnap = Target;

#ifdef BMC_TEST_BUGGY
	// Pre-fix cSlotAreaHorse + cSlotArea::NumberClicked bug:
	// Hotbar unconditionally receives Target's item while Target's setter silently rejects Hotbar!
	(void)HotbarSnap;
	(void)TargetSnap;
	if (!TargetAccepts)
	{
		Hotbar = Target;
	}
#else
	const bool Swapped = ItemTransferKernels::TransferNumberSwap(Hotbar, Target, TargetAccepts);
	if (!TargetAccepts || TargetRO)
	{
		assert(!Swapped);
		assert(Hotbar.Count == HotbarSnap.Count);
		assert(Target.Count == TargetSnap.Count);
	}
#endif

	const int64_t AfterTotal = static_cast<int64_t>(Hotbar.Count) + static_cast<int64_t>(Target.Count);
	assert(ItemTransferKernels::IsValidSlot(Hotbar));
	assert(ItemTransferKernels::IsValidSlot(Target));
	assert(AfterTotal == BeforeTotal);
}

void verify_anvil_shift_click()
{
	ItemSlotState Input = nondet_valid_slot(false);
	__VERIFIER_assume(Input.Count > 0);
	ItemSlotState Result = Input;
	Result.ReadOnly = true;
	ItemSlotState Inv[3];
	Inv[0] = nondet_valid_slot(false);
	Inv[1] = nondet_valid_slot(false);
	Inv[2] = nondet_valid_slot(true);  // Read-only slot must not accept items
	const bool CanAfford = __VERIFIER_nondet_bool();

	const int64_t BeforeLive =
		static_cast<int64_t>(Input.Count) +
		static_cast<int64_t>(Inv[0].Count) +
		static_cast<int64_t>(Inv[1].Count) +
		static_cast<int64_t>(Inv[2].Count);

#ifdef BMC_TEST_BUGGY
	// Pre-fix cSlotAreaAnvil::ShiftClicked bug: moves partial Result into Inv without consuming Input!
	if (CanAfford)
	{
		ItemSlotState Tmp = Result;
		Tmp.ReadOnly = false;
		const int32_t Moved = ItemTransferKernels::TransferShiftClick(Tmp, Inv, 3);
		if ((Moved > 0) && (Tmp.Count == 0))
		{
			Input.Count = 0;
			Input.ItemType = -1;
		}
	}
#else
	(void)ItemTransferKernels::TransferAnvilShiftClick(Input, Result, Inv, 3, CanAfford);
#endif

	const int64_t AfterLive =
		static_cast<int64_t>(Input.Count) +
		static_cast<int64_t>(Inv[0].Count) +
		static_cast<int64_t>(Inv[1].Count) +
		static_cast<int64_t>(Inv[2].Count);

	assert(ItemTransferKernels::IsValidSlot(Input));
	assert(ItemTransferKernels::IsValidSlot(Inv[0]));
	assert(ItemTransferKernels::IsValidSlot(Inv[1]));
	assert(ItemTransferKernels::IsValidSlot(Inv[2]));
	// Exact conservation of real items (Input + Inv) across anvil rename shift-click:
	assert(AfterLive == BeforeLive);
}

void verify_right_click_half()
{
	const bool SrcRO = __VERIFIER_nondet_bool();
	ItemSlotState Src = nondet_valid_slot(SrcRO);
	ItemSlotState Cursor = nondet_valid_slot(false);
	const int64_t BeforeTotal = static_cast<int64_t>(Src.Count) + static_cast<int64_t>(Cursor.Count);

	const int32_t Moved = ItemTransferKernels::TransferRightClickHalf(Src, Cursor);

	const int64_t AfterTotal = static_cast<int64_t>(Src.Count) + static_cast<int64_t>(Cursor.Count);
	assert(Moved >= 0);
	assert(ItemTransferKernels::IsValidSlot(Src));
	assert(ItemTransferKernels::IsValidSlot(Cursor));
	assert(AfterTotal == BeforeTotal);
	if (!SrcRO && (BeforeTotal > 0) && (Cursor.Count == Moved) && (Moved > 0))
	{
		// Exact ceil(n / 2) split: Cursor gets ceil(n / 2), Src keeps floor(n / 2):
		assert(Cursor.Count >= Src.Count);
		assert((Cursor.Count - Src.Count) <= 1);
	}
}

int main()
{
	const int32_t Mode = __VERIFIER_nondet_int();
	if (Mode == 0)
	{
		verify_transfer_move();
	}
	else if (Mode == 1)
	{
		verify_transfer_swap();
	}
	else if (Mode == 2)
	{
		verify_distribute_paint();
	}
	else if (Mode == 3)
	{
		verify_pickup_single_claim();
	}
	else if (Mode == 4)
	{
		verify_enchant_validate();
	}
	else if (Mode == 5)
	{
		verify_shift_click();
	}
	else if (Mode == 6)
	{
		verify_double_click();
	}
	else if (Mode == 7)
	{
		verify_hopper_push();
	}
	else if (Mode == 8)
	{
		verify_transform();
	}
	else if (Mode == 9)
	{
		verify_number_swap();
	}
	else if (Mode == 10)
	{
		verify_anvil_shift_click();
	}
	else
	{
		verify_right_click_half();
	}
	return 0;
}
