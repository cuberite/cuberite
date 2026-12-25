
// ItemTransferKernels.h

// Zero-copy templated item conservation transfer algorithms shared directly between Cuberite
// production code (SlotArea, Window, HopperEntity, Pickup, OwnedItem) and ESBMC Bounded Model
// Checking harnesses in formal bmc_item_conservation.cpp.
//
// Every transfer template operates over any SlotConcept (ItemSlotState for ESBMC, cOwnedItem,
// cItemRefSlot, cItemGridSlot, cSlotAreaSlot for production) so ESBMC proves the exact same
// control flow, overflow checks, stack capping, read-only guards, and conservation logic that
// runs on the production server:
//   - No item duplication (sum_after <= sum_before, exact equality for moves, swaps, paints)
//   - No stack count overflow or underflow (0 <= Count <= MaxStack, MaxStack in [1, 64])
//   - Read-only output slots never absorb player items and are never drained by double-click
//   - Typed slot CanAcceptFrom checks prevent clone-and-delete swaps and transmutation
//   - Single-claim pickup semantics prevent concurrent hopper, player, and combine duplication

#pragma once

#include <cstddef>
#include <cstdint>





namespace ItemTransferKernels
{
	/** Maximum vanilla Minecraft stack size. */
	static constexpr int32_t MAX_VANILLA_STACK_SIZE = 64;





	/** Lightweight POD slot satisfying SlotConcept for ESBMC SMT verification and unit tests. */
	struct ItemSlotState
	{
		int32_t ItemType;
		int32_t ItemDamage;
		int32_t Count;
		int32_t MaxStack;
		bool ReadOnly;

		bool IsValid(void) const
		{
			if ((MaxStack < 1) || (MaxStack > MAX_VANILLA_STACK_SIZE))
			{
				return false;
			}
			if ((Count < 0) || (Count > MaxStack))
			{
				return false;
			}
			if (Count == 0)
			{
				return (ItemType <= 0);
			}
			return (ItemType > 0);
		}

		bool IsEmpty(void) const
		{
			return (Count == 0);
		}

		bool IsReadOnly(void) const
		{
			return ReadOnly;
		}

		int32_t GetCount(void) const
		{
			return Count;
		}

		int32_t GetMaxStack(void) const
		{
			return MaxStack;
		}

		bool CanStackWith(const ItemSlotState & a_Other) const
		{
			return (
				(Count > 0) &&
				(a_Other.Count > 0) &&
				(ItemType == a_Other.ItemType) &&
				(ItemDamage == a_Other.ItemDamage) &&
				(MaxStack == a_Other.MaxStack)
			);
		}

		bool CanAcceptFrom(const ItemSlotState & a_Src) const
		{
			(void)a_Src;
			return !ReadOnly;
		}

		/** Atomically transfers exact a_Amount items from a_Src into *this. */
		int32_t ReceiveFrom(ItemSlotState & a_Src, int32_t a_Amount)
		{
			if (a_Amount <= 0)
			{
				return 0;
			}
			if (Count == 0)
			{
				ItemType = a_Src.ItemType;
				ItemDamage = a_Src.ItemDamage;
				MaxStack = a_Src.MaxStack;
				Count = a_Amount;
			}
			else
			{
				Count += a_Amount;
			}
			a_Src.Count -= a_Amount;
			if (a_Src.Count == 0)
			{
				a_Src.ItemType = -1;
				a_Src.ItemDamage = 0;
			}
			return a_Amount;
		}

		/** Atomically swaps contents of *this and a_Other while preserving ReadOnly flags. */
		bool SwapWith(ItemSlotState & a_Other)
		{
			const int32_t TmpType = ItemType;
			const int32_t TmpDamage = ItemDamage;
			const int32_t TmpCount = Count;
			const int32_t TmpMax = MaxStack;

			ItemType = a_Other.ItemType;
			ItemDamage = a_Other.ItemDamage;
			Count = a_Other.Count;
			MaxStack = a_Other.MaxStack;

			a_Other.ItemType = TmpType;
			a_Other.ItemDamage = TmpDamage;
			a_Other.Count = TmpCount;
			a_Other.MaxStack = TmpMax;
			return true;
		}
	};





	/** Returns true iff a_Slot satisfies the canonical slot invariant. */
	inline bool IsValidSlot(const ItemSlotState & a_Slot)
	{
		return a_Slot.IsValid();
	}





	/** Returns true iff two non-empty slots hold stack-compatible items. */
	inline bool CanStack(const ItemSlotState & a_A, const ItemSlotState & a_B)
	{
		return a_A.CanStackWith(a_B);
	}





	/** Computes how many items can be placed into a single paint target slot without exceeding
	a_MaxStack, overflowing, or writing into a read-only output slot. */
	inline int32_t ComputePaintPlacement(
		int32_t a_ExistingCount,
		int32_t a_NumToEachSlot,
		int32_t a_MaxStack,
		bool a_IsReadOnly
	)
	{
		if (a_IsReadOnly || (a_NumToEachSlot <= 0) || (a_MaxStack <= 0) || (a_ExistingCount < 0))
		{
			return 0;
		}
		if (a_ExistingCount >= a_MaxStack)
		{
			return 0;
		}
		const int32_t Space = a_MaxStack - a_ExistingCount;
		return (a_NumToEachSlot < Space) ? a_NumToEachSlot : Space;
	}





	/** Atomically moves up to a_MaxMove items from a_Src to a_Dst while preserving exact item conservation.
	Refuses writes into ReadOnly or incompatible destination slots and moves out of ReadOnly source slots.
	Shared directly between production C++ slot adapters and ESBMC proofs.
	Returns the exact number of items moved (always in [0, a_MaxMove]). */
	template <typename SrcSlotT, typename DstSlotT>
	inline int32_t TransferMove(SrcSlotT & a_Src, DstSlotT & a_Dst, int32_t a_MaxMove)
	{
		if (
			(a_MaxMove <= 0) ||
			a_Src.IsReadOnly() ||
			a_Dst.IsReadOnly() ||
			!a_Src.IsValid() ||
			!a_Dst.IsValid() ||
			(a_Src.GetCount() <= 0) ||
			!a_Dst.CanAcceptFrom(a_Src)
		)
		{
			return 0;
		}

		const int32_t SrcCount = a_Src.GetCount();
		int32_t ToMove = 0;
		if (a_Dst.IsEmpty())
		{
			const int32_t Limit = (a_MaxMove < SrcCount) ? a_MaxMove : SrcCount;
			const int32_t SrcMax = a_Src.GetMaxStack();
			ToMove = (Limit < SrcMax) ? Limit : SrcMax;
		}
		else if (a_Dst.CanStackWith(a_Src))
		{
			const int32_t DstMax = a_Dst.GetMaxStack();
			const int32_t DstCount = a_Dst.GetCount();
			if (DstCount >= DstMax)
			{
				return 0;
			}
			const int32_t Space = DstMax - DstCount;
			const int32_t Limit = (a_MaxMove < SrcCount) ? a_MaxMove : SrcCount;
			ToMove = (Limit < Space) ? Limit : Space;
		}
		else
		{
			return 0;
		}

		if (ToMove <= 0)
		{
			return 0;
		}
		return a_Dst.ReceiveFrom(a_Src, ToMove);
	}





	/** Atomically transfers ceil(a_Src.GetCount() / 2) items from a_Src to an empty a_Dst
	(right-click split into empty cursor without floating-point rounding). */
	template <typename SrcSlotT, typename DstSlotT>
	inline int32_t TransferRightClickHalf(SrcSlotT & a_Src, DstSlotT & a_Dst)
	{
		if (a_Src.IsEmpty() || !a_Dst.IsEmpty())
		{
			return 0;
		}
		const int32_t HalfCount = (a_Src.GetCount() + 1) / 2;
		return TransferMove(a_Src, a_Dst, HalfCount);
	}





	/** Atomically swaps the item contents of two mutable slots while checking ReadOnly and CanAcceptFrom
	in both directions. Shared directly between production C++ and ESBMC proofs.
	Returns true iff the swap occurred. */
	template <typename SlotA, typename SlotB>
	inline bool TransferSwap(SlotA & a_A, SlotB & a_B)
	{
		if (
			a_A.IsReadOnly() ||
			a_B.IsReadOnly() ||
			!a_A.IsValid() ||
			!a_B.IsValid() ||
			!a_A.CanAcceptFrom(a_B) ||
			!a_B.CanAcceptFrom(a_A)
		)
		{
			return false;
		}
		return a_A.SwapWith(a_B);
	}





	/** Distributes up to a_PerSlot items from a_Cursor into each eligible non-ReadOnly slot in a_Slots.
	Guarantees exact multiset conservation:
	a_Cursor.Count_before + sum(a_Slots[i].Count_before) == a_Cursor.Count_after + sum(a_Slots[i].Count_after).
	Returns the exact total number of items moved out of a_Cursor. */
	template <typename CursorT, typename SlotT>
	inline int32_t TransferDistributePaint(
		CursorT & a_Cursor,
		SlotT * a_Slots,
		size_t a_NumSlots,
		int32_t a_PerSlot
	)
	{
		if (
			(a_Slots == nullptr) ||
			(a_NumSlots == 0) ||
			(a_PerSlot <= 0) ||
			a_Cursor.IsReadOnly() ||
			!a_Cursor.IsValid() ||
			(a_Cursor.GetCount() <= 0)
		)
		{
			return 0;
		}

		int32_t TotalMoved = 0;
		for (size_t i = 0; i < a_NumSlots; ++i)
		{
			if (a_Cursor.GetCount() <= 0)
			{
				break;
			}
			const int32_t Moved = TransferMove(a_Cursor, a_Slots[i], a_PerSlot);
			TotalMoved += Moved;
		}
		return TotalMoved;
	}





	/** Enforces single-claim transfer from a world pickup into a destination slot (player inventory,
	hopper slot, or combining pickup). Prevents double-suck, burning-pickup, and collected-pickup dupes:
	Rejects if already collected, not ticking, or empty;
	atomically decrements a_PickupSlot and marks a_PickupCollected = true when emptied. */
	template <typename PickupSlotT, typename DstSlotT>
	inline int32_t TransferPickupClaim(
		bool & a_PickupCollected,
		bool a_PickupTicking,
		PickupSlotT & a_PickupSlot,
		DstSlotT & a_DestSlot
	)
	{
		if (a_PickupCollected || !a_PickupTicking || !a_PickupSlot.IsValid() || (a_PickupSlot.GetCount() <= 0))
		{
			return 0;
		}
		const int32_t Moved = TransferMove(a_PickupSlot, a_DestSlot, a_PickupSlot.GetCount());
		if ((Moved > 0) && (a_PickupSlot.GetCount() == 0))
		{
			a_PickupCollected = true;
		}
		return Moved;
	}





	/** Validates an enchanting table transaction before consuming XP or lapis or writing slot 0.
	Prevents stale-option item duplication (when slot 0 is emptied or swapped) and level-0 item destruction. */
	inline bool ValidateEnchantTransaction(
		bool a_HasValidTarget,
		int32_t a_TargetCount,
		int32_t a_OptionLevel,
		bool a_HasValidOption,
		bool a_IsCreative,
		bool a_IsValidLapis,
		int32_t a_LapisCount,
		int32_t a_LapisCost,
		int32_t a_PlayerXp,
		int32_t a_RequiredXp
	)
	{
		if (!a_HasValidTarget || (a_TargetCount != 1) || (a_OptionLevel <= 0) || !a_HasValidOption)
		{
			return false;
		}
		if (a_IsCreative)
		{
			return true;
		}
		if ((a_LapisCost < 1) || (a_LapisCost > 3) || !a_IsValidLapis || (a_LapisCount < a_LapisCost))
		{
			return false;
		}
		return (a_RequiredXp >= 0) && (a_PlayerXp >= a_RequiredXp);
	}





	/** Two-pass Minecraft shift-click transfer: first tops up existing compatible stacks in a_DstSlots,
	then fills empty non-ReadOnly slots. Guarantees exact multiset conservation and never writes ReadOnly slots.
	Returns the exact number of items moved out of a_Src. */
	template <typename SrcSlotT, typename DstSlotT>
	inline int32_t TransferShiftClick(
		SrcSlotT & a_Src,
		DstSlotT * a_DstSlots,
		size_t a_NumDstSlots,
		bool a_PassExisting = true,
		bool a_PassEmpty = true
	)
	{
		if (
			(a_DstSlots == nullptr) ||
			(a_NumDstSlots == 0) ||
			a_Src.IsReadOnly() ||
			!a_Src.IsValid() ||
			(a_Src.GetCount() <= 0)
		)
		{
			return 0;
		}

		int32_t TotalMoved = 0;
		if (a_PassExisting)
		{
			// Pass 1: merge into existing compatible non-ReadOnly stacks:
			for (size_t i = 0; (i < a_NumDstSlots) && (a_Src.GetCount() > 0); ++i)
			{
				if (!a_DstSlots[i].IsReadOnly() && a_DstSlots[i].CanStackWith(a_Src))
				{
					TotalMoved += TransferMove(a_Src, a_DstSlots[i], a_Src.GetCount());
				}
			}
		}
		if (a_PassEmpty)
		{
			// Pass 2: fill empty non-ReadOnly slots:
			for (size_t i = 0; (i < a_NumDstSlots) && (a_Src.GetCount() > 0); ++i)
			{
				if (!a_DstSlots[i].IsReadOnly() && a_DstSlots[i].IsEmpty())
				{
					TotalMoved += TransferMove(a_Src, a_DstSlots[i], a_Src.GetCount());
				}
			}
		}
		return TotalMoved;
	}





	/** Two-pass Minecraft double-click collect-to-hand: collects matching items from partial stacks first,
	then full stacks, into a_Cursor up to a_Cursor.GetMaxStack(), skipping ReadOnly slots.
	Guarantees exact multiset conservation. Returns exact items collected. */
	template <typename CursorT, typename SlotT>
	inline int32_t TransferDoubleClick(
		CursorT & a_Cursor,
		SlotT * a_Slots,
		size_t a_NumSlots,
		bool a_CollectFullStacks = true
	)
	{
		if (
			(a_Slots == nullptr) ||
			(a_NumSlots == 0) ||
			a_Cursor.IsReadOnly() ||
			!a_Cursor.IsValid() ||
			(a_Cursor.GetCount() <= 0) ||
			(a_Cursor.GetCount() >= a_Cursor.GetMaxStack())
		)
		{
			return 0;
		}

		int32_t TotalCollected = 0;
		// Pass 1: partial stacks first:
		for (size_t i = 0; (i < a_NumSlots) && (a_Cursor.GetCount() < a_Cursor.GetMaxStack()); ++i)
		{
			if (
				!a_Slots[i].IsReadOnly() &&
				a_Slots[i].CanStackWith(a_Cursor) &&
				(a_Slots[i].GetCount() < a_Slots[i].GetMaxStack())
			)
			{
				const int32_t Need = a_Cursor.GetMaxStack() - a_Cursor.GetCount();
				TotalCollected += TransferMove(a_Slots[i], a_Cursor, Need);
			}
		}
		if (a_CollectFullStacks)
		{
			// Pass 2: full stacks:
			for (size_t i = 0; (i < a_NumSlots) && (a_Cursor.GetCount() < a_Cursor.GetMaxStack()); ++i)
			{
				if (!a_Slots[i].IsReadOnly() && a_Slots[i].CanStackWith(a_Cursor))
				{
					const int32_t Need = a_Cursor.GetMaxStack() - a_Cursor.GetCount();
					TotalCollected += TransferMove(a_Slots[i], a_Cursor, Need);
				}
			}
		}
		return TotalCollected;
	}





	/** Atomic single-item hopper push transfer matching post-hook re-validation in cHopperEntity::MoveItemsToSlot.
	Guarantees exact conservation: decrements a_HopperSlot iff a_DstSlot actually accepted +1 item. */
	template <typename HopperSlotT, typename DstSlotT>
	inline bool TransferHopperPush(HopperSlotT & a_HopperSlot, DstSlotT & a_DstSlot)
	{
		return (TransferMove(a_HopperSlot, a_DstSlot, 1) == 1);
	}





	/** Atomic all-or-nothing item transformation (crafting, smelting, brewing, repair):
	validates input availability and output stack capacity BEFORE mutating either slot,
	ensuring inputs are never silently destroyed when output cannot fit and outputs are
	never minted without consuming exact inputs. */
	inline bool TransferTransform(
		ItemSlotState & a_InputSlot,
		int32_t a_InputConsume,
		ItemSlotState & a_OutputSlot,
		int32_t a_OutType,
		int32_t a_OutDamage,
		int32_t a_OutCount,
		int32_t a_OutMaxStack
	)
	{
		if (
			a_InputSlot.ReadOnly ||
			a_OutputSlot.ReadOnly ||
			!IsValidSlot(a_InputSlot) ||
			!IsValidSlot(a_OutputSlot) ||
			(a_InputConsume <= 0) ||
			(a_InputSlot.Count < a_InputConsume) ||
			(a_OutType <= 0) ||
			(a_OutCount <= 0) ||
			(a_OutMaxStack < 1) ||
			(a_OutMaxStack > MAX_VANILLA_STACK_SIZE) ||
			(a_OutCount > a_OutMaxStack)
		)
		{
			return false;
		}

		if (a_OutputSlot.Count == 0)
		{
			a_OutputSlot.ItemType = a_OutType;
			a_OutputSlot.ItemDamage = a_OutDamage;
			a_OutputSlot.MaxStack = a_OutMaxStack;
			a_OutputSlot.Count = a_OutCount;
		}
		else
		{
			if (
				(a_OutputSlot.ItemType != a_OutType) ||
				(a_OutputSlot.ItemDamage != a_OutDamage) ||
				(a_OutputSlot.MaxStack != a_OutMaxStack) ||
				((a_OutputSlot.MaxStack - a_OutputSlot.Count) < a_OutCount)
			)
			{
				return false;
			}
			a_OutputSlot.Count += a_OutCount;
		}

		a_InputSlot.Count -= a_InputConsume;
		if (a_InputSlot.Count == 0)
		{
			a_InputSlot.ItemType = -1;
			a_InputSlot.ItemDamage = 0;
		}
		return true;
	}





	/** Hotbar number-key swap respecting CanAcceptFrom and ReadOnly flags.
	Prevents cSlotAreaHorse and cSlotAreaEnchanting clone-and-delete bugs when swapping invalid items. */
	template <typename HotbarT, typename TargetT>
	inline bool TransferNumberSwap(
		HotbarT & a_Hotbar,
		TargetT & a_Target,
		bool a_TargetAcceptsHotbar = true
	)
	{
		if (!a_TargetAcceptsHotbar || a_Target.IsReadOnly() || a_Hotbar.IsReadOnly())
		{
			return false;
		}
		return TransferSwap(a_Hotbar, a_Target);
	}





	/** Dry-run-verified anvil shift-click: tests whether the ENTIRE anvil result fits into a_InvSlots
	before committing, preventing partial-transfer duplication where OnTakeResult() was skipped.
	Returns true iff the full anvil result was moved and a_Input was consumed. */
	inline bool TransferAnvilShiftClick(
		ItemSlotState & a_Input,
		ItemSlotState & a_Result,
		ItemSlotState * a_InvSlots,
		size_t a_NumInvSlots,
		bool a_CanAfford
	)
	{
		if (
			!a_CanAfford ||
			(a_InvSlots == nullptr) ||
			(a_NumInvSlots == 0) ||
			!IsValidSlot(a_Input) ||
			!IsValidSlot(a_Result) ||
			(a_Input.Count <= 0) ||
			(a_Result.Count <= 0) ||
			(a_Input.Count != a_Result.Count)
		)
		{
			return false;
		}

		// Dry-run capacity calculation across eligible non-ReadOnly inventory slots:
		int32_t TotalCapacity = 0;
		for (size_t i = 0; i < a_NumInvSlots; ++i)
		{
			if (!IsValidSlot(a_InvSlots[i]) || a_InvSlots[i].ReadOnly)
			{
				continue;
			}
			if (a_InvSlots[i].Count == 0)
			{
				TotalCapacity += a_Result.MaxStack;
			}
			else if (CanStack(a_Result, a_InvSlots[i]))
			{
				TotalCapacity += (a_InvSlots[i].MaxStack - a_InvSlots[i].Count);
			}
			if (TotalCapacity >= a_Result.Count)
			{
				break;
			}
		}

		if (TotalCapacity < a_Result.Count)
		{
			return false;
		}

		// Commit full transfer atomically and consume input:
		ItemSlotState MutableResult = a_Result;
		MutableResult.ReadOnly = false;
		const int32_t Moved = TransferShiftClick(MutableResult, a_InvSlots, a_NumInvSlots);
		if (Moved != a_Result.Count)
		{
			return false;
		}
		a_Result.Count = 0;
		a_Result.ItemType = -1;
		a_Result.ItemDamage = 0;
		a_Input.Count = 0;
		a_Input.ItemType = -1;
		a_Input.ItemDamage = 0;
		return true;
	}
}  // namespace ItemTransferKernels
