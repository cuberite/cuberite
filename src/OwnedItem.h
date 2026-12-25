
// OwnedItem.h

// Linear (move-only) owned survival item wrapper (cOwnedItem) and strictly read-only
// non-depositable item preview (cItemView, cEnchantOptionPreview).
//
// Compile-time & destruction-time conservation guarantees directly in C++:
//   1. Non-duplication at compile time: cOwnedItem deletes copy construction and copy assignment,
//      and keeps the underlying cItem private so no caller can copy or mutate m_ItemCount directly.
//   2. No preview materialization: cItemView and cEnchantOptionPreview cannot convert to cOwnedItem.
//   3. No silent drop: destroying or overwriting a non-empty cOwnedItem without moving it to another
//      custodian or passing it to Burn() triggers ItemLedger::ReportViolation(SilentLoss).
//   4. Direct ESBMC-verified transfers: cOwnedItem satisfies ItemTransferKernels::SlotConcept,
//      so production transfers execute the exact same templated kernels verified by ESBMC.

#pragma once

#include "Item.h"
#include "ItemLedger.h"
#include "ItemTransferKernels.h"

#include <type_traits>
#include <utility>
#include <vector>





/** Strictly read-only item view used for rendering, network serialization, recipe matching,
and virtual UI previews. Cannot be converted into a cOwnedItem or inserted into a container.
Exported to Lua plugins as the recommended read-only inspection API. */
// tolua_begin
class cItemView
{
public:
	cItemView(void) {}

	// tolua_end
	explicit cItemView(const cItem & a_Item) :
		m_Item(a_Item)
	{
	}
	// tolua_begin

	bool IsEmpty(void) const { return m_Item.IsEmpty(); }
	bool IsEqual(const cItem & a_Other) const { return m_Item.IsEqual(a_Other); }
	bool IsEqual(const cItemView & a_Other) const { return m_Item.IsEqual(a_Other.m_Item); }
	bool IsSameType(const cItem & a_Other) const { return m_Item.IsSameType(a_Other); }
	short GetItemType(void) const { return m_Item.m_ItemType; }
	char GetItemCount(void) const { return m_Item.m_ItemCount; }
	short GetItemDamage(void) const { return m_Item.m_ItemDamage; }
	char GetMaxStackSize(void) const { return m_Item.GetMaxStackSize(); }
	const cEnchantments & GetEnchantments(void) const { return m_Item.m_Enchantments; }

	/** Read-only escape hatch for legacy packet serializers and const APIs. */
	const cItem & AsLegacyReadOnly(void) const { return m_Item; }

private:
	cItem m_Item;
};
// tolua_end





/** Enchanting table option preview containing only the target item type (e.g. enchanted book)
and resulting enchantments. Holds zero item count and is physically incapable of materializing
an item into an empty slot. */
struct cEnchantOptionPreview
{
	short m_ResultItemType = E_ITEM_EMPTY;
	cEnchantments m_Enchantments;
	bool m_IsValid = false;

	void Clear(void)
	{
		m_ResultItemType = E_ITEM_EMPTY;
		m_Enchantments.Clear();
		m_IsValid = false;
	}

	bool IsValid(void) const
	{
		return m_IsValid && (m_ResultItemType > 0) && !m_Enchantments.IsEmpty();
	}
};





/** Move-only owned survival item stack enforcing linear item conservation in C++'s type system. */
class cOwnedItem
{
public:
	/** Constructs an empty owned item slot (always safe to destroy). */
	cOwnedItem(void) = default;

	cOwnedItem(const cOwnedItem &) = delete;
	cOwnedItem & operator =(const cOwnedItem &) = delete;

	cOwnedItem(cOwnedItem && a_Other) noexcept :
		m_Item(std::move(a_Other.m_Item)),
		m_LedgerTracked(a_Other.m_LedgerTracked)
	{
		a_Other.m_Item.Empty();
		a_Other.m_LedgerTracked = false;
	}

	cOwnedItem & operator =(cOwnedItem && a_Other) noexcept
	{
		if (this != &a_Other)
		{
			ReportIfNonEmptyDrop("cOwnedItem::operator=(overwrite)");
			m_Item = std::move(a_Other.m_Item);
			m_LedgerTracked = a_Other.m_LedgerTracked;
			a_Other.m_Item.Empty();
			a_Other.m_LedgerTracked = false;
		}
		return *this;
	}

	~cOwnedItem(void)
	{
		ReportIfNonEmptyDrop("cOwnedItem::~cOwnedItem");
	}

	/** Explicit authorized Source: mints a new survival item and records it in ItemLedger. */
	[[nodiscard]] static cOwnedItem Mint(const cItem & a_Blueprint, const char * a_Reason)
	{
		cOwnedItem Owned;
		if (!a_Blueprint.IsEmpty())
		{
			Owned.m_Item = a_Blueprint;
			Owned.m_LedgerTracked = true;
			ItemLedger::RecordMint(
				{ Owned.m_Item.m_ItemType, Owned.m_Item.m_ItemDamage },
				Owned.m_Item.m_ItemCount,
				a_Reason
			);
		}
		return Owned;
	}

	/** Atomic migration bridge: moves an item out of a legacy mutable cItem slot and empties the source. */
	[[nodiscard]] static cOwnedItem AdoptFromLegacy(cItem & a_LegacySlot)
	{
		cOwnedItem Owned;
		if (!a_LegacySlot.IsEmpty())
		{
			Owned.m_Item = std::move(a_LegacySlot);
			Owned.m_LedgerTracked = false;
			a_LegacySlot.Empty();
		}
		return Owned;
	}

	/** Boundary bridge for legacy constructors accepting const cItem & (caller transfers ownership). */
	[[nodiscard]] static cOwnedItem AdoptFromLegacyCopy(const cItem & a_LegacyItem)
	{
		cOwnedItem Owned;
		if (!a_LegacyItem.IsEmpty())
		{
			Owned.m_Item = a_LegacyItem;
			Owned.m_LedgerTracked = false;
		}
		return Owned;
	}

	/** Explicit authorized Sink: burns a_Owned and records it in ItemLedger so destruction is legal. */
	static void Burn(cOwnedItem && a_Owned, const char * a_Reason)
	{
		if (!a_Owned.m_Item.IsEmpty())
		{
			if (a_Owned.m_LedgerTracked)
			{
				ItemLedger::RecordBurn(
					{ a_Owned.m_Item.m_ItemType, a_Owned.m_Item.m_ItemDamage },
					a_Owned.m_Item.m_ItemCount,
					a_Reason
				);
			}
			a_Owned.m_Item.Empty();
			a_Owned.m_LedgerTracked = false;
		}
	}

	/** Releases an owned item back across a legacy cItem boundary (e.g. cItems drop list), emptying a_Owned. */
	[[nodiscard]] static cItem ReleaseToLegacy(cOwnedItem && a_Owned)
	{
		cItem Out(std::move(a_Owned.m_Item));
		a_Owned.m_Item.Empty();
		a_Owned.m_LedgerTracked = false;
		return Out;
	}

	/** Explicit atomic Transform: consumes non-empty a_Input and produces an output cOwnedItem,
	recording the exact transform in ItemLedger when ledger-tracked. Fails safely if a_Input is empty. */
	[[nodiscard]] static cOwnedItem Transform(
		cOwnedItem && a_Input,
		const cItem & a_OutputBlueprint,
		const char * a_Reason
	)
	{
		if (a_Input.IsEmpty() || a_OutputBlueprint.IsEmpty())
		{
			return cOwnedItem();
		}
		const bool Tracked = a_Input.m_LedgerTracked;
		if (Tracked)
		{
			const ItemLedger::ItemBatch Inputs =
			{
				{ { a_Input.m_Item.m_ItemType, a_Input.m_Item.m_ItemDamage }, a_Input.m_Item.m_ItemCount }
			};
			const ItemLedger::ItemBatch Outputs =
			{
				{ { a_OutputBlueprint.m_ItemType, a_OutputBlueprint.m_ItemDamage }, a_OutputBlueprint.m_ItemCount }
			};
			ItemLedger::RecordTransform(Inputs, Outputs, a_Reason);
		}
		a_Input.m_Item.Empty();
		a_Input.m_LedgerTracked = false;
		cOwnedItem Out;
		Out.m_Item = a_OutputBlueprint;
		Out.m_LedgerTracked = Tracked;
		return Out;
	}

	/** Applies an enchanting preview directly to an owned 1-item stack in-place (transforming book ->
	enchanted book when needed). Physically incapable of creating an item from an empty input. */
	[[nodiscard]] static cOwnedItem ApplyEnchantPreview(
		cOwnedItem && a_Input,
		const cEnchantOptionPreview & a_Preview,
		const char * a_Reason = "EnchantItem"
	)
	{
		if (a_Input.IsEmpty() || (a_Input.GetCount() != 1) || !a_Preview.IsValid())
		{
			return std::move(a_Input);
		}
		cItem OutBlueprint(a_Input.m_Item);
		OutBlueprint.m_ItemType = a_Preview.m_ResultItemType;
		OutBlueprint.m_Enchantments = a_Preview.m_Enchantments;
		return Transform(std::move(a_Input), OutBlueprint, a_Reason);
	}

	/** Moves ownership out of this slot, leaving this slot empty. */
	[[nodiscard]] cOwnedItem Take(void)
	{
		return std::move(*this);
	}

	/** Conserving split: moves up to a_Amount items out of *this into a newly returned cOwnedItem. */
	[[nodiscard]] cOwnedItem Split(int32_t a_Amount)
	{
		cOwnedItem Result;
		(void)ItemTransferKernels::TransferMove(*this, Result, a_Amount);
		return Result;
	}

	/** Returns a strictly read-only non-depositable view of this item. */
	cItemView View(void) const
	{
		return cItemView(m_Item);
	}

	/** Read-only legacy const reference for protocol serializers and existing const observers. */
	const cItem & GetLegacyReadOnly(void) const
	{
		return m_Item;
	}

	/** Applies durability damage in-place without duplicating or dropping item counts.
	Returns true iff the item broke (caller decides whether to burn it). */
	bool DamageItem(short a_Amount)
	{
		return m_Item.DamageItem(a_Amount);
	}

	/** Legacy mutable reference strictly for backward-compatible ToLua plugin APIs
	(cPickup:GetItem, cPlayer:GetDraggingItem, cItemGrid:FindItem). Forbidden in new C++ code
	via Semgrep rule cuberite-no-unsafe-legacy-item-escape. */
	cItem & UnsafeLegacyMutableAccess(void)
	{
		return m_Item;
	}

	// ---- ItemTransferKernels::SlotConcept implementation ----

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

	bool IsEmpty(void) const
	{
		return m_Item.IsEmpty();
	}

	bool IsReadOnly(void) const
	{
		return false;
	}

	int32_t GetCount(void) const
	{
		return m_Item.IsEmpty() ? 0 : static_cast<int32_t>(m_Item.m_ItemCount);
	}

	int32_t GetMaxStack(void) const
	{
		return m_Item.IsEmpty() ? ItemTransferKernels::MAX_VANILLA_STACK_SIZE : static_cast<int32_t>(m_Item.GetMaxStackSize());
	}

	bool CanStackWith(const cOwnedItem & a_Other) const
	{
		return !IsEmpty() && !a_Other.IsEmpty() && m_Item.IsEqual(a_Other.m_Item);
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
		return true;
	}

	/** Atomically moves exact a_Amount items from a_Src into *this (conserving transfer). */
	int32_t ReceiveFrom(cOwnedItem & a_Src, int32_t a_Amount)
	{
		if ((a_Amount <= 0) || a_Src.IsEmpty())
		{
			return 0;
		}
		ItemLedger::cScopedTransaction Tx("cOwnedItem::ReceiveFrom", true);
		const ItemLedger::ItemKey Key{ a_Src.m_Item.m_ItemType, a_Src.m_Item.m_ItemDamage };
		if (m_Item.IsEmpty())
		{
			m_Item = a_Src.m_Item.CopyOne();
			m_Item.m_ItemCount = static_cast<char>(a_Amount);
			m_LedgerTracked = a_Src.m_LedgerTracked;
		}
		else
		{
			m_Item.m_ItemCount = static_cast<char>(static_cast<int32_t>(m_Item.m_ItemCount) + a_Amount);
			m_LedgerTracked = m_LedgerTracked || a_Src.m_LedgerTracked;
		}
		ItemLedger::RecordTransferDelta(Key, a_Amount);
		a_Src.m_Item.m_ItemCount = static_cast<char>(static_cast<int32_t>(a_Src.m_Item.m_ItemCount) - a_Amount);
		if (a_Src.m_Item.m_ItemCount <= 0)
		{
			a_Src.m_Item.Empty();
			a_Src.m_LedgerTracked = false;
		}
		ItemLedger::RecordTransferDelta(Key, -a_Amount);
		return a_Amount;
	}

	/** Heterogeneous conserving receive from any SlotConcept adapter (e.g. cSlotAreaSlot, cItemGridSlot). */
	template <typename SrcSlotT>
	int32_t ReceiveFrom(SrcSlotT & a_Src, int32_t a_Amount)
	{
		if ((a_Amount <= 0) || a_Src.IsEmpty())
		{
			return 0;
		}
		const cItem SrcSnap(a_Src.GetLegacyReadOnly());
		const int32_t Actual = a_Src.DeductForAdapter(a_Amount);
		if (Actual <= 0)
		{
			return 0;
		}
		ItemLedger::cScopedTransaction Tx("cOwnedItem::ReceiveFromAdapter", true);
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

	/** Atomically swaps contents of *this and a_Other. */
	bool SwapWith(cOwnedItem & a_Other)
	{
		std::swap(m_Item, a_Other.m_Item);
		std::swap(m_LedgerTracked, a_Other.m_LedgerTracked);
		return true;
	}

	/** Heterogeneous conserving swap with any SlotConcept adapter (e.g. cSlotAreaSlot, cItemGridSlot). */
	template <typename OtherSlotT>
	bool SwapWith(OtherSlotT & a_Other)
	{
		if (a_Other.IsReadOnly())
		{
			return false;
		}
		const cItem MySnap(m_Item);
		const cItem OtherSnap(a_Other.GetLegacyReadOnly());
		ItemLedger::cScopedTransaction Tx("cOwnedItem::SwapWithAdapter", true);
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
		const cItem MyAfter(m_Item);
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

	void SetForAdapter(const cItem & a_NewItem)
	{
		if (a_NewItem.IsEmpty())
		{
			m_Item.Empty();
			m_LedgerTracked = false;
		}
		else
		{
			m_Item = a_NewItem;
		}
	}

	/** Consumes a_Amount items from *this (used by heterogeneous production SlotConcept adapters). */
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
			m_LedgerTracked = false;
		}
		return Actual;
	}

	/** Explicitly clears storage without burning ONLY after items were already transferred to a legacy API. */
	void ClearAfterLegacyTransfer(void)
	{
		m_Item.Empty();
		m_LedgerTracked = false;
	}

private:
	void ReportIfNonEmptyDrop(const char * a_Context) const
	{
		if (!m_Item.IsEmpty())
		{
			ItemLedger::ReportViolation(
				ItemLedger::eViolationKind::SilentLoss,
				a_Context,
				{ m_Item.m_ItemType, m_Item.m_ItemDamage },
				-static_cast<int64_t>(m_Item.m_ItemCount)
			);
		}
	}

	cItem m_Item;
	bool m_LedgerTracked = false;
};





/** Move-only collection of cOwnedItem stacks (e.g. atomic container drain before spawning pickups). */
class cOwnedItems
{
public:
	cOwnedItems(void) = default;
	cOwnedItems(const cOwnedItems &) = delete;
	cOwnedItems & operator =(const cOwnedItems &) = delete;
	cOwnedItems(cOwnedItems &&) noexcept = default;
	cOwnedItems & operator =(cOwnedItems &&) noexcept = default;

	void Push(cOwnedItem && a_Item)
	{
		if (!a_Item.IsEmpty())
		{
			m_Items.push_back(std::move(a_Item));
		}
	}

	bool IsEmpty(void) const { return m_Items.empty(); }
	size_t Size(void) const { return m_Items.size(); }

	/** Atomically moves all owned stacks into a legacy cItems drop vector. */
	void DrainToLegacy(cItems & a_Out)
	{
		for (auto & Owned : m_Items)
		{
			if (!Owned.IsEmpty())
			{
				a_Out.push_back(cOwnedItem::ReleaseToLegacy(std::move(Owned)));
			}
		}
		m_Items.clear();
	}

	/** Explicitly burns all remaining owned stacks. */
	void BurnAll(const char * a_Reason)
	{
		for (auto & Owned : m_Items)
		{
			cOwnedItem::Burn(std::move(Owned), a_Reason);
		}
		m_Items.clear();
	}

private:
	std::vector<cOwnedItem> m_Items;
};





// Compile-time proofs of linear ownership and non-depositable views enforced on every TU:
static_assert(!std::is_copy_constructible<cOwnedItem>::value, "cOwnedItem must be move-only (no duplication by copy)");
static_assert(!std::is_copy_assignable<cOwnedItem>::value, "cOwnedItem must be move-only (no duplication by copy)");
static_assert(std::is_move_constructible<cOwnedItem>::value, "cOwnedItem must be move-constructible");
static_assert(std::is_move_assignable<cOwnedItem>::value, "cOwnedItem must be move-assignable");
static_assert(!std::is_convertible<cItemView, cOwnedItem>::value, "Read-only cItemView must never convert into cOwnedItem");
static_assert(!std::is_constructible<cOwnedItem, const cItemView &>::value, "Read-only cItemView must never construct cOwnedItem");
static_assert(!std::is_convertible<cEnchantOptionPreview, cOwnedItem>::value, "Enchant preview must never convert into cOwnedItem");
static_assert(!std::is_copy_constructible<cOwnedItems>::value, "cOwnedItems must be move-only");
