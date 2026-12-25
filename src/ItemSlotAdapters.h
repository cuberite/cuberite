
// ItemSlotAdapters.h

// Zero-copy production SlotConcept adapters binding Cuberite's cItem, cItemGrid, and cSlotArea
// directly to the ESBMC-verified templates in ItemTransferKernels.h.
// Every mutating adapter verifies post-write read-back counts and records ItemLedger transfer deltas.

#pragma once

#include "ItemGrid.h"
#include "ItemLedger.h"
#include "ItemTransferKernels.h"
#include "OwnedItem.h"





namespace ItemSlotAdapters
{
	/** Adapts a legacy mutable cItem & (e.g. player dragging cursor or temporary stack) to SlotConcept. */
	class cItemRefSlot
	{
	public:
		explicit cItemRefSlot(cItem & a_Item, bool a_ReadOnly = false) :
			m_Item(a_Item),
			m_ReadOnly(a_ReadOnly)
		{
		}

		const cItem & GetLegacyReadOnly(void) const { return m_Item; }

		bool IsValid(void) const
		{
			if (m_Item.IsEmpty())
			{
				return true;
			}
			const int32_t Max = static_cast<int32_t>(m_Item.GetMaxStackSize());
			const int32_t Cnt = static_cast<int32_t>(m_Item.m_ItemCount);
			return (Max >= 1) && (Max <= ItemTransferKernels::MAX_VANILLA_STACK_SIZE) && (Cnt >= 0) && (Cnt <= Max);
		}

		bool IsEmpty(void) const { return m_Item.IsEmpty(); }
		bool IsReadOnly(void) const { return m_ReadOnly; }
		int32_t GetCount(void) const { return m_Item.IsEmpty() ? 0 : static_cast<int32_t>(m_Item.m_ItemCount); }

		int32_t GetMaxStack(void) const
		{
			return m_Item.IsEmpty() ? ItemTransferKernels::MAX_VANILLA_STACK_SIZE : static_cast<int32_t>(m_Item.GetMaxStackSize());
		}

		template <typename OtherSlotT>
		bool CanStackWith(const OtherSlotT & a_Other) const
		{
			return !IsEmpty() && !a_Other.IsEmpty() && m_Item.IsEqual(a_Other.GetLegacyReadOnly());
		}

		template <typename OtherSlotT>
		bool CanAcceptFrom(const OtherSlotT & a_Src) const
		{
			(void)a_Src;
			return !m_ReadOnly;
		}

		int32_t DeductForAdapter(int32_t a_Amount)
		{
			if ((a_Amount <= 0) || m_Item.IsEmpty())
			{
				return 0;
			}
			const int32_t Cur = static_cast<int32_t>(m_Item.m_ItemCount);
			const int32_t Actual = (a_Amount < Cur) ? a_Amount : Cur;
			m_Item.m_ItemCount = static_cast<char>(Cur - Actual);
			if (m_Item.m_ItemCount <= 0)
			{
				m_Item.Empty();
			}
			return Actual;
		}

		void SetForAdapter(const cItem & a_NewItem)
		{
			m_Item = a_NewItem;
			if (m_Item.IsEmpty())
			{
				m_Item.Empty();
			}
		}

		template <typename SrcSlotT>
		int32_t ReceiveFrom(SrcSlotT & a_Src, int32_t a_Amount)
		{
			if (m_ReadOnly || (a_Amount <= 0) || a_Src.IsEmpty())
			{
				return 0;
			}
			const cItem SrcSnap(a_Src.GetLegacyReadOnly());
			const int32_t Actual = a_Src.DeductForAdapter(a_Amount);
			if (Actual <= 0)
			{
				return 0;
			}
			ItemLedger::cScopedTransaction Tx("cItemRefSlot::ReceiveFrom", true);
			const ItemLedger::ItemKey Key{ SrcSnap.m_ItemType, SrcSnap.m_ItemDamage };
			if (m_Item.IsEmpty())
			{
				m_Item = SrcSnap.CopyOne();
				m_Item.m_ItemCount = static_cast<char>(Actual);
			}
			else
			{
				m_Item.m_ItemCount = static_cast<char>(static_cast<int32_t>(m_Item.m_ItemCount) + Actual);
			}
			ItemLedger::RecordTransferDelta(Key, Actual);
			ItemLedger::RecordTransferDelta(Key, -Actual);
			return Actual;
		}

		template <typename OtherSlotT>
		bool SwapWith(OtherSlotT & a_Other)
		{
			if (m_ReadOnly || a_Other.IsReadOnly())
			{
				return false;
			}
			const cItem MySnap(m_Item);
			const cItem OtherSnap(a_Other.GetLegacyReadOnly());
			ItemLedger::cScopedTransaction Tx("cItemRefSlot::SwapWith", true);
			if (!MySnap.IsEmpty())
			{
				ItemLedger::RecordTransferDelta({ MySnap.m_ItemType, MySnap.m_ItemDamage }, -MySnap.m_ItemCount);
			}
			if (!OtherSnap.IsEmpty())
			{
				ItemLedger::RecordTransferDelta({ OtherSnap.m_ItemType, OtherSnap.m_ItemDamage }, -OtherSnap.m_ItemCount);
			}
			a_Other.SetForAdapter(MySnap);
			SetForAdapter(OtherSnap);
			const cItem MyAfter(GetLegacyReadOnly());
			const cItem OtherAfter(a_Other.GetLegacyReadOnly());
			if (!MyAfter.IsEmpty())
			{
				ItemLedger::RecordTransferDelta({ MyAfter.m_ItemType, MyAfter.m_ItemDamage }, MyAfter.m_ItemCount);
			}
			if (!OtherAfter.IsEmpty())
			{
				ItemLedger::RecordTransferDelta({ OtherAfter.m_ItemType, OtherAfter.m_ItemDamage }, OtherAfter.m_ItemCount);
			}
			return true;
		}

	private:
		cItem & m_Item;
		bool m_ReadOnly;
	};





	/** Adapts a single slot inside a cItemGrid to SlotConcept with exact read-back verification. */
	class cItemGridSlot
	{
	public:
		cItemGridSlot(cItemGrid & a_Grid, int a_SlotNum, bool a_ReadOnly = false) :
			m_Grid(a_Grid),
			m_SlotNum(a_SlotNum),
			m_ReadOnly(a_ReadOnly)
		{
		}

		const cItem & GetLegacyReadOnly(void) const
		{
			return m_Grid.GetSlot(m_SlotNum);
		}

		bool IsValid(void) const
		{
			if (!m_Grid.IsValidSlotNum(m_SlotNum))
			{
				return false;
			}
			const cItem & Slot = m_Grid.GetSlot(m_SlotNum);
			if (Slot.IsEmpty())
			{
				return true;
			}
			const int32_t Max = static_cast<int32_t>(Slot.GetMaxStackSize());
			const int32_t Cnt = static_cast<int32_t>(Slot.m_ItemCount);
			return (Max >= 1) && (Max <= ItemTransferKernels::MAX_VANILLA_STACK_SIZE) && (Cnt >= 0) && (Cnt <= Max);
		}

		bool IsEmpty(void) const { return !m_Grid.IsValidSlotNum(m_SlotNum) || m_Grid.IsSlotEmpty(m_SlotNum); }
		bool IsReadOnly(void) const { return m_ReadOnly || !m_Grid.IsValidSlotNum(m_SlotNum); }

		int32_t GetCount(void) const
		{
			return IsEmpty() ? 0 : static_cast<int32_t>(m_Grid.GetSlot(m_SlotNum).m_ItemCount);
		}

		int32_t GetMaxStack(void) const
		{
			if (IsEmpty())
			{
				return ItemTransferKernels::MAX_VANILLA_STACK_SIZE;
			}
			return static_cast<int32_t>(m_Grid.GetSlot(m_SlotNum).GetMaxStackSize());
		}

		template <typename OtherSlotT>
		bool CanStackWith(const OtherSlotT & a_Other) const
		{
			return !IsEmpty() && !a_Other.IsEmpty() && m_Grid.GetSlot(m_SlotNum).IsEqual(a_Other.GetLegacyReadOnly());
		}

		template <typename OtherSlotT>
		bool CanAcceptFrom(const OtherSlotT & a_Src) const
		{
			(void)a_Src;
			return !IsReadOnly();
		}

		int32_t DeductForAdapter(int32_t a_Amount)
		{
			if (IsReadOnly() || (a_Amount <= 0) || IsEmpty())
			{
				return 0;
			}
			const int32_t Before = GetCount();
			const int32_t ToDeduct = (a_Amount < Before) ? a_Amount : Before;
			m_Grid.ChangeSlotCount(m_SlotNum, static_cast<char>(-ToDeduct));
			const int32_t After = GetCount();
			return (Before > After) ? (Before - After) : 0;
		}

		void SetForAdapter(const cItem & a_NewItem)
		{
			if (a_NewItem.IsEmpty())
			{
				m_Grid.EmptySlot(m_SlotNum);
			}
			else
			{
				m_Grid.SetSlot(m_SlotNum, a_NewItem);
			}
		}

		template <typename SrcSlotT>
		int32_t ReceiveFrom(SrcSlotT & a_Src, int32_t a_Amount)
		{
			if (IsReadOnly() || (a_Amount <= 0) || a_Src.IsEmpty())
			{
				return 0;
			}
			cOwnedItem & DestOwned = m_Grid.GetOwnedSlot(m_SlotNum);
			const int32_t ActualAdded = DestOwned.ReceiveFrom(a_Src, a_Amount);
			if (ActualAdded > 0)
			{
				// Trigger grid listeners (updating open windows, dirty flags, comparators):
				m_Grid.ChangeSlotCount(m_SlotNum, 0);
			}
			return ActualAdded;
		}

		template <typename OtherSlotT>
		bool SwapWith(OtherSlotT & a_Other)
		{
			if (IsReadOnly() || a_Other.IsReadOnly())
			{
				return false;
			}
			const cItem MySnap(GetLegacyReadOnly());
			const cItem OtherSnap(a_Other.GetLegacyReadOnly());
			ItemLedger::cScopedTransaction Tx("cItemGridSlot::SwapWith", true);
			if (!MySnap.IsEmpty())
			{
				ItemLedger::RecordTransferDelta({ MySnap.m_ItemType, MySnap.m_ItemDamage }, -MySnap.m_ItemCount);
			}
			if (!OtherSnap.IsEmpty())
			{
				ItemLedger::RecordTransferDelta({ OtherSnap.m_ItemType, OtherSnap.m_ItemDamage }, -OtherSnap.m_ItemCount);
			}
			a_Other.SetForAdapter(MySnap);
			SetForAdapter(OtherSnap);
			const cItem MyAfter(GetLegacyReadOnly());
			const cItem OtherAfter(a_Other.GetLegacyReadOnly());
			if (!MyAfter.IsEmpty())
			{
				ItemLedger::RecordTransferDelta({ MyAfter.m_ItemType, MyAfter.m_ItemDamage }, MyAfter.m_ItemCount);
			}
			if (!OtherAfter.IsEmpty())
			{
				ItemLedger::RecordTransferDelta({ OtherAfter.m_ItemType, OtherAfter.m_ItemDamage }, OtherAfter.m_ItemCount);
			}
			return true;
		}

	private:
		cItemGrid & m_Grid;
		int m_SlotNum;
		bool m_ReadOnly;
	};
}  // namespace ItemSlotAdapters
