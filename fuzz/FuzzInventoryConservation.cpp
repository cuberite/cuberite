// Stateful UI Window & Inventory Item-Conservation Fuzzer
//
// Drives REAL Cuberite src/UI/Window.cpp (cWindow::Clicked, OnPaintBegin/Progress/End,
// DistributeItemToSlots, DistributeStackToAreas, CollectItemsToHand, GetSlot, SetSlot)
// together with cSlotArea subclasses (9-slot Chest, 1-slot ReadOnly/Restricted output slot,
// 27-slot Main Inventory, 9-slot Hotbar) and cItemGrid against an exact per-(ItemType, ItemDamage)
// survival item-conservation oracle:
//
//   1. Exact item conservation:
//        sum(Chest) + sum(ReadOnly) + sum(MainInv) + sum(Hotbar) + Dragging + Tossed == InitialLedger
//      (ZERO item duplication and ZERO silent survival item loss!)
//   2. Slot invariant: every non-empty slot has 1 <= m_ItemCount <= GetMaxStackSize()
//   3. Paint invariant: painting across arbitrary/duplicate/out-of-bounds/read-only slots
//      never duplicates or destroys items and caps paint slots cleanly.
//   4. cItemGrid query consistency: HowManyCanFit() matches AddItem() exactly.

#include "Globals.h"
#include "ProtocolStubs.h"
#include "Bindings/PluginManager.h"
#include "ClientHandle.h"
#include "Entities/Player.h"
#include "Item.h"
#include "ItemGrid.h"
#include "Items/ItemHandler.h"
#include "Root.h"
#include "UI/SlotArea.h"
#include "UI/Window.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fuzzer/FuzzedDataProvider.h>
#include <map>
#include <utility>
#include <vector>

namespace
{

using ItemKey = std::pair<short, short>;  // (ItemType, ItemDamage)
using Ledger = std::map<ItemKey, int64_t>;

static Ledger * g_ActiveTossedLedger = nullptr;

static void AddToLedger(Ledger & a_Ledger, const cItem & a_Item, int64_t a_Sign = 1)
{
	if (a_Item.IsEmpty())
	{
		return;
	}
	const ItemKey Key{ a_Item.m_ItemType, a_Item.m_ItemDamage };
	a_Ledger[Key] += a_Sign * static_cast<int64_t>(a_Item.m_ItemCount);
	if (a_Ledger[Key] == 0)
	{
		a_Ledger.erase(Key);
	}
}

static char GetTestMaxStackSize(short a_ItemType)
{
	switch (a_ItemType)
	{
		case E_ITEM_EGG:
		case E_ITEM_SNOWBALL:
		case E_ITEM_BUCKET:
			return 16;
		case E_ITEM_WATER_BUCKET:
		case E_ITEM_DIAMOND_SWORD:
		case E_ITEM_POTION:
			return 1;
		default:
			return 64;
	}
}

class cFuzzItemHandler final : public cItemHandler
{
public:
	constexpr explicit cFuzzItemHandler(int a_ItemType) : cItemHandler(a_ItemType) {}
	virtual char GetMaxStackSize(void) const override { return GetTestMaxStackSize(static_cast<short>(m_ItemType)); }
};

}  // namespace

////////////////////////////////////////////////////////////////////////////////
// Strong overrides / missing UI hooks for src/UI/Window.cpp:

const cItemHandler & cItemHandler::For(int a_ItemType)
{
	static constexpr cFuzzItemHandler Stone(E_BLOCK_STONE);
	static constexpr cFuzzItemHandler Planks(E_BLOCK_PLANKS);
	static constexpr cFuzzItemHandler Dye(E_ITEM_DYE);
	static constexpr cFuzzItemHandler Egg(E_ITEM_EGG);
	static constexpr cFuzzItemHandler Snowball(E_ITEM_SNOWBALL);
	static constexpr cFuzzItemHandler Bucket(E_ITEM_BUCKET);
	static constexpr cFuzzItemHandler WaterBucket(E_ITEM_WATER_BUCKET);
	static constexpr cFuzzItemHandler Sword(E_ITEM_DIAMOND_SWORD);
	static constexpr cFuzzItemHandler Potion(E_ITEM_POTION);
	static constexpr cFuzzItemHandler Fallback(E_BLOCK_STONE);
	switch (a_ItemType)
	{
		case E_BLOCK_STONE:        return Stone;
		case E_BLOCK_PLANKS:       return Planks;
		case E_ITEM_DYE:           return Dye;
		case E_ITEM_EGG:           return Egg;
		case E_ITEM_SNOWBALL:      return Snowball;
		case E_ITEM_BUCKET:        return Bucket;
		case E_ITEM_WATER_BUCKET:  return WaterBucket;
		case E_ITEM_DIAMOND_SWORD: return Sword;
		case E_ITEM_POTION:        return Potion;
		default:                   return Fallback;
	}
}

bool cPluginManager::CallHookPlayerTossingItem(cPlayer &) { return false; }

void cClientHandle::SendInventorySlot(char, short, const cItem &) {}
void cClientHandle::SendWholeInventory(const cWindow &) {}
void cClientHandle::SendWindowClose(const cWindow &) {}
void cClientHandle::SendWindowOpen(const cWindow &) {}
void cClientHandle::SendWindowProperty(const cWindow &, size_t, short) {}

void cPlayer::CloseWindow(bool) {}

void cPlayer::TossHeldItem(char a_Amount)
{
	if (m_DraggingItem.IsEmpty() || (a_Amount <= 0))
	{
		return;
	}
	const int DropCount = std::min<int>(a_Amount, m_DraggingItem.m_ItemCount);
	cItem Dropped(m_DraggingItem);
	Dropped.m_ItemCount = static_cast<char>(DropCount);
	if (g_ActiveTossedLedger != nullptr)
	{
		AddToLedger(*g_ActiveTossedLedger, Dropped, 1);
	}
	m_DraggingItem.m_ItemCount = static_cast<char>(m_DraggingItem.m_ItemCount - DropCount);
	if (m_DraggingItem.m_ItemCount <= 0)
	{
		m_DraggingItem.Empty();
	}
}

void cPlayer::TossPickup(const cItem & a_Item)
{
	if (g_ActiveTossedLedger != nullptr)
	{
		AddToLedger(*g_ActiveTossedLedger, a_Item, 1);
	}
}

void cPlayer::ClearInventoryPaintSlots(void)
{
	m_InventoryPaintSlots.clear();
}

void cPlayer::AddInventoryPaintSlot(int a_SlotNum)
{
	static constexpr size_t MaxPaintSlots = 128;
	if (m_InventoryPaintSlots.size() >= MaxPaintSlots)
	{
		return;
	}
	if (std::find(m_InventoryPaintSlots.begin(), m_InventoryPaintSlots.end(), a_SlotNum) == m_InventoryPaintSlots.end())
	{
		m_InventoryPaintSlots.push_back(a_SlotNum);
	}
}

const cSlotNums & cPlayer::GetInventoryPaintSlots(void) const
{
	return m_InventoryPaintSlots;
}

////////////////////////////////////////////////////////////////////////////////
// cSlotArea base implementation (survival click/shift/dbl/drop/number/distribute/collect):

cSlotArea::cSlotArea(int a_NumSlots, cWindow & a_ParentWindow) :
	m_NumSlots(a_NumSlots),
	m_ParentWindow(a_ParentWindow)
{
}

void cSlotArea::OnPlayerAdded(cPlayer &) {}
void cSlotArea::OnPlayerRemoved(cPlayer &) {}
void cSlotArea::MiddleClicked(cPlayer &, int) {}

void cSlotArea::Clicked(cPlayer & a_Player, int a_SlotNum, eClickAction a_ClickAction, const cItem & a_ClickedItem)
{
	if ((a_SlotNum < 0) || (a_SlotNum >= m_NumSlots))
	{
		return;
	}
	const cItem * SlotPtr = GetSlot(a_SlotNum, a_Player);
	if (SlotPtr == nullptr)
	{
		return;
	}

	switch (a_ClickAction)
	{
		case caShiftLeftClick:
		case caShiftRightClick:
			ShiftClicked(a_Player, a_SlotNum, a_ClickedItem);
			return;
		case caDblClick:
			DblClicked(a_Player, a_SlotNum);
			return;
		case caMiddleClick:
			MiddleClicked(a_Player, a_SlotNum);
			return;
		case caDropKey:
		case caCtrlDropKey:
			DropClicked(a_Player, a_SlotNum, (a_ClickAction == caCtrlDropKey));
			return;
		case caNumber1:
		case caNumber2:
		case caNumber3:
		case caNumber4:
		case caNumber5:
		case caNumber6:
		case caNumber7:
		case caNumber8:
		case caNumber9:
			NumberClicked(a_Player, a_SlotNum, a_ClickAction);
			return;
		default:
			break;
	}

	cItem Slot(*SlotPtr);
	cItem & Dragging = a_Player.GetDraggingItem();
	if (a_ClickAction == caLeftClick)
	{
		if (Dragging.IsEmpty())
		{
			if (!Slot.IsEmpty())
			{
				Dragging = Slot;
				SetSlot(a_SlotNum, a_Player, cItem());
			}
		}
		else if (Slot.IsEmpty())
		{
			SetSlot(a_SlotNum, a_Player, Dragging);
			const cItem * AfterPtr = GetSlot(a_SlotNum, a_Player);
			if ((AfterPtr != nullptr) && !AfterPtr->IsEmpty())
			{
				Dragging.Empty();
			}
		}
		else if (Slot.IsEqual(Dragging))
		{
			const int Space = Slot.GetMaxStackSize() - Slot.m_ItemCount;
			const int Move = std::min<int>(Space, Dragging.m_ItemCount);
			if (Move > 0)
			{
				const int Before = Slot.m_ItemCount;
				Slot.m_ItemCount = static_cast<char>(Slot.m_ItemCount + Move);
				SetSlot(a_SlotNum, a_Player, Slot);
				const cItem * AfterPtr = GetSlot(a_SlotNum, a_Player);
				const int After = ((AfterPtr != nullptr) && !AfterPtr->IsEmpty()) ? AfterPtr->m_ItemCount : 0;
				const int Placed = std::max(0, After - Before);
				Dragging.m_ItemCount = static_cast<char>(Dragging.m_ItemCount - Placed);
				if (Dragging.m_ItemCount <= 0)
				{
					Dragging.Empty();
				}
			}
		}
		else
		{
			cItem OldSlot = Slot;
			SetSlot(a_SlotNum, a_Player, Dragging);
			const cItem * AfterPtr = GetSlot(a_SlotNum, a_Player);
			if ((AfterPtr != nullptr) && AfterPtr->IsEqual(Dragging) && (AfterPtr->m_ItemCount == Dragging.m_ItemCount))
			{
				Dragging = OldSlot;
			}
		}
	}
	else if (a_ClickAction == caRightClick)
	{
		if (Dragging.IsEmpty())
		{
			if (!Slot.IsEmpty())
			{
				const int Take = (Slot.m_ItemCount + 1) / 2;
				cItem Remain = Slot;
				Remain.m_ItemCount = static_cast<char>(Slot.m_ItemCount - Take);
				if (Remain.m_ItemCount <= 0)
				{
					Remain.Empty();
				}
				SetSlot(a_SlotNum, a_Player, Remain);
				Dragging = Slot;
				Dragging.m_ItemCount = static_cast<char>(Take);
			}
		}
		else if (Slot.IsEmpty())
		{
			cItem One = Dragging.CopyOne();
			SetSlot(a_SlotNum, a_Player, One);
			const cItem * AfterPtr = GetSlot(a_SlotNum, a_Player);
			if ((AfterPtr != nullptr) && !AfterPtr->IsEmpty())
			{
				Dragging.m_ItemCount = static_cast<char>(Dragging.m_ItemCount - 1);
				if (Dragging.m_ItemCount <= 0)
				{
					Dragging.Empty();
				}
			}
		}
		else if (Slot.IsEqual(Dragging) && (Slot.m_ItemCount < Slot.GetMaxStackSize()))
		{
			const int Before = Slot.m_ItemCount;
			Slot.m_ItemCount = static_cast<char>(Slot.m_ItemCount + 1);
			SetSlot(a_SlotNum, a_Player, Slot);
			const cItem * AfterPtr = GetSlot(a_SlotNum, a_Player);
			if ((AfterPtr != nullptr) && (AfterPtr->m_ItemCount > Before))
			{
				Dragging.m_ItemCount = static_cast<char>(Dragging.m_ItemCount - 1);
				if (Dragging.m_ItemCount <= 0)
				{
					Dragging.Empty();
				}
			}
		}
	}
}

void cSlotArea::ShiftClicked(cPlayer & a_Player, int a_SlotNum, const cItem &)
{
	const cItem * SlotPtr = GetSlot(a_SlotNum, a_Player);
	if ((SlotPtr == nullptr) || SlotPtr->IsEmpty())
	{
		return;
	}
	cItem Stack(*SlotPtr);
	m_ParentWindow.DistributeStack(Stack, a_SlotNum, a_Player, this, true);
	SetSlot(a_SlotNum, a_Player, Stack);
}

void cSlotArea::DblClicked(cPlayer & a_Player, int a_SlotNum)
{
	cItem & Dragging = a_Player.GetDraggingItem();
	if (Dragging.IsEmpty())
	{
		const cItem * SlotPtr = GetSlot(a_SlotNum, a_Player);
		if ((SlotPtr == nullptr) || SlotPtr->IsEmpty())
		{
			return;
		}
		Dragging = *SlotPtr;
		SetSlot(a_SlotNum, a_Player, cItem());
	}
	if (!m_ParentWindow.CollectItemsToHand(Dragging, *this, a_Player, false))
	{
		m_ParentWindow.CollectItemsToHand(Dragging, *this, a_Player, true);
	}
}

void cSlotArea::DropClicked(cPlayer & a_Player, int a_SlotNum, bool a_DropStack)
{
	const cItem * SlotPtr = GetSlot(a_SlotNum, a_Player);
	if ((SlotPtr == nullptr) || SlotPtr->IsEmpty())
	{
		return;
	}
	cItem Slot(*SlotPtr);
	cItem Dropped(Slot);
	if (a_DropStack)
	{
		SetSlot(a_SlotNum, a_Player, cItem());
	}
	else
	{
		Dropped.m_ItemCount = 1;
		Slot.m_ItemCount = static_cast<char>(Slot.m_ItemCount - 1);
		if (Slot.m_ItemCount <= 0)
		{
			Slot.Empty();
		}
		SetSlot(a_SlotNum, a_Player, Slot);
	}
	a_Player.TossPickup(Dropped);
}

void cSlotArea::NumberClicked(cPlayer & a_Player, int a_SlotNum, eClickAction a_ClickAction)
{
	const int HotbarOffset = static_cast<int>(a_ClickAction) - static_cast<int>(caNumber1);
	if ((HotbarOffset < 0) || (HotbarOffset >= 9))
	{
		return;
	}
	const int HotbarGlobalSlot = m_ParentWindow.GetNumSlots() - 9 + HotbarOffset;
	const cItem * SlotPtr = GetSlot(a_SlotNum, a_Player);
	const cItem * HotbarPtr = m_ParentWindow.GetSlot(a_Player, HotbarGlobalSlot);
	if ((SlotPtr == nullptr) || (HotbarPtr == nullptr) || (SlotPtr == HotbarPtr))
	{
		return;
	}
	cItem SlotCopy(*SlotPtr);
	cItem HotbarCopy(*HotbarPtr);
	SetSlot(a_SlotNum, a_Player, HotbarCopy);
	const cItem * AfterSlot = GetSlot(a_SlotNum, a_Player);
	if ((AfterSlot != nullptr) && (AfterSlot->IsEqual(HotbarCopy) && (AfterSlot->m_ItemCount == HotbarCopy.m_ItemCount)))
	{
		m_ParentWindow.SetSlot(a_Player, HotbarGlobalSlot, SlotCopy);
	}
}

void cSlotArea::DistributeStack(cItem & a_ItemStack, cPlayer & a_Player, bool a_ShouldApply, bool a_KeepEmptySlots, bool a_BackFill)
{
	for (int i = 0; i < m_NumSlots; ++i)
	{
		const int Idx = a_BackFill ? (m_NumSlots - 1 - i) : i;
		const cItem * SlotPtr = GetSlot(Idx, a_Player);
		if (SlotPtr == nullptr)
		{
			continue;
		}
		if (SlotPtr->IsEmpty())
		{
			if (a_KeepEmptySlots)
			{
				continue;
			}
			const int Place = std::min<int>(a_ItemStack.m_ItemCount, a_ItemStack.GetMaxStackSize());
			if (Place <= 0)
			{
				continue;
			}
			if (a_ShouldApply)
			{
				cItem ToSet(a_ItemStack);
				ToSet.m_ItemCount = static_cast<char>(Place);
				SetSlot(Idx, a_Player, ToSet);
				const cItem * After = GetSlot(Idx, a_Player);
				const int Placed = ((After != nullptr) && !After->IsEmpty()) ? After->m_ItemCount : 0;
				a_ItemStack.m_ItemCount = static_cast<char>(a_ItemStack.m_ItemCount - Placed);
			}
			else
			{
				a_ItemStack.m_ItemCount = static_cast<char>(a_ItemStack.m_ItemCount - Place);
			}
			if (a_ItemStack.m_ItemCount <= 0)
			{
				a_ItemStack.Empty();
				return;
			}
		}
		else if (SlotPtr->IsEqual(a_ItemStack))
		{
			const int Space = SlotPtr->GetMaxStackSize() - SlotPtr->m_ItemCount;
			const int Place = std::min<int>(Space, a_ItemStack.m_ItemCount);
			if (Place <= 0)
			{
				continue;
			}
			if (a_ShouldApply)
			{
				const int Before = SlotPtr->m_ItemCount;
				cItem Updated(*SlotPtr);
				Updated.m_ItemCount = static_cast<char>(Updated.m_ItemCount + Place);
				SetSlot(Idx, a_Player, Updated);
				const cItem * After = GetSlot(Idx, a_Player);
				const int AfterCount = ((After != nullptr) && !After->IsEmpty()) ? After->m_ItemCount : 0;
				const int Placed = std::max(0, AfterCount - Before);
				a_ItemStack.m_ItemCount = static_cast<char>(a_ItemStack.m_ItemCount - Placed);
			}
			else
			{
				a_ItemStack.m_ItemCount = static_cast<char>(a_ItemStack.m_ItemCount - Place);
			}
			if (a_ItemStack.m_ItemCount <= 0)
			{
				a_ItemStack.Empty();
				return;
			}
		}
	}
}

bool cSlotArea::CollectItemsToHand(cItem & a_Dragging, cPlayer & a_Player, bool a_CollectFullStacks)
{
	if (a_Dragging.IsEmpty())
	{
		return false;
	}
	const int MaxStack = a_Dragging.GetMaxStackSize();
	if (a_Dragging.m_ItemCount >= MaxStack)
	{
		return true;
	}
	for (int i = 0; i < m_NumSlots; ++i)
	{
		const cItem * SlotPtr = GetSlot(i, a_Player);
		if ((SlotPtr == nullptr) || SlotPtr->IsEmpty() || !SlotPtr->IsEqual(a_Dragging))
		{
			continue;
		}
		if (!a_CollectFullStacks && (SlotPtr->m_ItemCount >= MaxStack))
		{
			continue;
		}
		const int Take = std::min<int>(MaxStack - a_Dragging.m_ItemCount, SlotPtr->m_ItemCount);
		if (Take <= 0)
		{
			continue;
		}
		cItem Remaining(*SlotPtr);
		Remaining.m_ItemCount = static_cast<char>(Remaining.m_ItemCount - Take);
		if (Remaining.m_ItemCount <= 0)
		{
			Remaining.Empty();
		}
		SetSlot(i, a_Player, Remaining);
		a_Dragging.m_ItemCount = static_cast<char>(a_Dragging.m_ItemCount + Take);
		if (a_Dragging.m_ItemCount >= MaxStack)
		{
			return true;
		}
	}
	return false;
}

////////////////////////////////////////////////////////////////////////////////
// Concrete test SlotAreas & cWindow driving REAL src/UI/Window.cpp:

namespace
{

class cFuzzGridSlotArea final : public cSlotArea
{
public:
	cFuzzGridSlotArea(cItemGrid & a_Grid, cWindow & a_Parent) :
		cSlotArea(a_Grid.GetNumSlots(), a_Parent),
		m_Grid(a_Grid)
	{
	}

	virtual const cItem * GetSlot(int a_SlotNum, cPlayer &) const override
	{
		if ((a_SlotNum < 0) || (a_SlotNum >= m_Grid.GetNumSlots()))
		{
			return nullptr;
		}
		return &m_Grid.GetSlot(a_SlotNum);
	}

	virtual void SetSlot(int a_SlotNum, cPlayer &, const cItem & a_Item) override
	{
		if ((a_SlotNum < 0) || (a_SlotNum >= m_Grid.GetNumSlots()))
		{
			return;
		}
		m_Grid.SetSlot(a_SlotNum, a_Item);
	}

private:
	cItemGrid & m_Grid;
};

// Simulates a crafting/anvil output slot whose SetSlot() ACTUALLY accepts writes
// while CanAcceptPlayerPlacement(0) returns false (matching real cSlotAreaCrafting slot 0 / cSlotAreaAnvil slot 2).
// If cWindow::DistributeItemToSlots() ever paints into this slot, m_OutputSlot swallows the items
// and AssertConserved() immediately traps!
class cFuzzOutputOnlySlotArea final : public cSlotArea
{
public:
	explicit cFuzzOutputOnlySlotArea(cWindow & a_Parent) :
		cSlotArea(1, a_Parent)
	{
	}

	virtual bool CanAcceptPlayerPlacement(int a_SlotNum) const override
	{
		return (a_SlotNum != 0);
	}

	// Real output-only slot areas (cSlotAreaCrafting slot 0 / cSlotAreaAnvil slot 2 / cSlotAreaFurnace slot 2)
	// override Clicked() to reject direct placement; only cWindow::DistributeItemToSlots() bypasses Clicked():
	virtual void Clicked(cPlayer &, int, eClickAction, const cItem &) override {}

	virtual const cItem * GetSlot(int a_SlotNum, cPlayer &) const override
	{
		return (a_SlotNum == 0) ? &m_OutputSlot : nullptr;
	}

	virtual void SetSlot(int a_SlotNum, cPlayer &, const cItem & a_Item) override
	{
		if (a_SlotNum == 0)
		{
			m_OutputSlot = a_Item;
		}
	}

private:
	cItem m_OutputSlot;
};

class cFuzzChestWindow final : public cWindow
{
public:
	cFuzzChestWindow(cItemGrid & a_Chest, cItemGrid & a_MainInv, cItemGrid & a_Hotbar) :
		cWindow(wtChest, "FuzzChest")
	{
		m_ChestArea = new cFuzzGridSlotArea(a_Chest, *this);
		m_OutputOnlyArea = new cFuzzOutputOnlySlotArea(*this);
		m_MainInvArea = new cFuzzGridSlotArea(a_MainInv, *this);
		m_HotbarArea = new cFuzzGridSlotArea(a_Hotbar, *this);
		m_SlotAreas.push_back(m_ChestArea);
		m_SlotAreas.push_back(m_OutputOnlyArea);
		m_SlotAreas.push_back(m_MainInvArea);
		m_SlotAreas.push_back(m_HotbarArea);
	}

	virtual void DistributeStack(cItem & a_ItemStack, int, cPlayer & a_Player, cSlotArea * a_ClickedArea, bool a_ShouldApply) override
	{
		cSlotAreas Areas;
		if (a_ClickedArea == m_ChestArea)
		{
			Areas.push_back(m_HotbarArea);
			Areas.push_back(m_MainInvArea);
			DistributeStackToAreas(a_ItemStack, a_Player, Areas, a_ShouldApply, true);
		}
		else
		{
			Areas.push_back(m_ChestArea);
			DistributeStackToAreas(a_ItemStack, a_Player, Areas, a_ShouldApply, false);
		}
	}

private:
	cFuzzGridSlotArea * m_ChestArea;
	cFuzzOutputOnlySlotArea * m_OutputOnlyArea;
	cFuzzGridSlotArea * m_MainInvArea;
	cFuzzGridSlotArea * m_HotbarArea;
};

static const short kTestItemTypes[] = {
	E_BLOCK_STONE,
	E_BLOCK_PLANKS,
	E_ITEM_DYE,
	E_ITEM_EGG,
	E_ITEM_SNOWBALL,
	E_ITEM_BUCKET,
	E_ITEM_WATER_BUCKET,
	E_ITEM_DIAMOND_SWORD,
	E_ITEM_POTION,
};

static cItem MakeValidItem(FuzzedDataProvider & FDP)
{
	const short Type = kTestItemTypes[FDP.ConsumeIntegralInRange<size_t>(0, std::size(kTestItemTypes) - 1)];
	const short Damage = ((Type == E_ITEM_DYE) || (Type == E_BLOCK_PLANKS))
		? FDP.ConsumeIntegralInRange<short>(0, 3)
		: 0;
	const int MaxStack = std::max<int>(1, GetTestMaxStackSize(Type));
	const int Count = FDP.ConsumeIntegralInRange<int>(1, MaxStack);
	return cItem(Type, static_cast<char>(Count), Damage);
}

static void VerifyGridAndAccumulate(const cItemGrid & a_Grid, Ledger & a_Out)
{
	const int NumSlots = a_Grid.GetNumSlots();
	for (int i = 0; i < NumSlots; ++i)
	{
		const cItem & Slot = a_Grid.GetSlot(i);
		if (Slot.IsEmpty())
		{
			continue;
		}
		if ((Slot.m_ItemCount <= 0) || (Slot.m_ItemCount > Slot.GetMaxStackSize()))
		{
			std::fprintf(stderr, "INVARIANT VIOLATION: invalid slot count %d (max %d) for item %d\n",
				static_cast<int>(Slot.m_ItemCount), static_cast<int>(Slot.GetMaxStackSize()), Slot.m_ItemType
			);
			__builtin_trap();
		}
		AddToLedger(a_Out, Slot, 1);
	}
}

static void AssertConserved(
	const cItemGrid & a_Chest,
	const cItemGrid & a_MainInv,
	const cItemGrid & a_Hotbar,
	const cItem & a_Dragging,
	const Ledger & a_Tossed,
	const Ledger & a_Expected
)
{
	Ledger Actual = a_Tossed;
	VerifyGridAndAccumulate(a_Chest, Actual);
	VerifyGridAndAccumulate(a_MainInv, Actual);
	VerifyGridAndAccumulate(a_Hotbar, Actual);
	if (!a_Dragging.IsEmpty())
	{
		if ((a_Dragging.m_ItemCount <= 0) || (a_Dragging.m_ItemCount > a_Dragging.GetMaxStackSize()))
		{
			std::fprintf(stderr, "INVARIANT VIOLATION: invalid dragging count %d\n",
				static_cast<int>(a_Dragging.m_ItemCount)
			);
			__builtin_trap();
		}
		AddToLedger(Actual, a_Dragging, 1);
	}
	if (Actual != a_Expected)
	{
		std::fprintf(stderr, "ITEM CONSERVATION VIOLATION! Actual keys=%zu Expected keys=%zu\n",
			Actual.size(), a_Expected.size()
		);
		__builtin_trap();
	}
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * Data, size_t Size)
{
	if ((Size < 8) || (Size > 8192))
	{
		return 0;
	}

	FuzzProtocolEnv::EnsureInitialized();
	FuzzedDataProvider FDP(Data, Size);

	cItemGrid Chest(9, 1);
	cItemGrid MainInv(9, 3);
	cItemGrid Hotbar(9, 1);
	Ledger Tossed;
	Ledger Expected;
	g_ActiveTossedLedger = &Tossed;

	const int InitItems = FDP.ConsumeIntegralInRange<int>(1, 16);
	for (int i = 0; (i < InitItems) && (FDP.remaining_bytes() > 4); ++i)
	{
		cItem Item = MakeValidItem(FDP);
		const int Which = FDP.ConsumeIntegralInRange<int>(0, 2);
		cItemGrid & Dst = (Which == 0) ? Chest : ((Which == 1) ? MainInv : Hotbar);
		const int CanFit = Dst.HowManyCanFit(Item, true);
		const int Added = Dst.AddItem(Item, true);
		if (Added != std::min<int>(Item.m_ItemCount, CanFit))
		{
			std::fprintf(stderr, "HowManyCanFit (%d) != AddItem (%d) for count=%d\n",
				CanFit, Added, static_cast<int>(Item.m_ItemCount)
			);
			__builtin_trap();
		}
		if (Added > 0)
		{
			cItem AddedItem(Item);
			AddedItem.m_ItemCount = static_cast<char>(Added);
			AddToLedger(Expected, AddedItem, 1);
		}
	}

	cPlayer Player(nullptr);
	cFuzzChestWindow Window(Chest, MainInv, Hotbar);
	const int WinID = Window.GetWindowID();
	const int TotalSlots = Window.GetNumSlots();  // 9 + 1 + 27 + 9 = 46

	AssertConserved(Chest, MainInv, Hotbar, Player.GetDraggingItem(), Tossed, Expected);

	static const eClickAction kActions[] = {
		caLeftClick,
		caRightClick,
		caShiftLeftClick,
		caShiftRightClick,
		caDblClick,
		caDropKey,
		caCtrlDropKey,
		caNumber1,
		caNumber5,
		caNumber9,
		caLeftClickOutside,
		caRightClickOutside,
		caLeftPaintBegin,
		caLeftPaintProgress,
		caLeftPaintEnd,
		caRightPaintBegin,
		caRightPaintProgress,
		caRightPaintEnd,
	};

	const int NumOps = FDP.ConsumeIntegralInRange<int>(1, 64);
	for (int op = 0; (op < NumOps) && (FDP.remaining_bytes() > 3); ++op)
	{
		const eClickAction Action = kActions[FDP.ConsumeIntegralInRange<size_t>(0, std::size(kActions) - 1)];
		const short SlotNum = (FDP.ConsumeIntegralInRange<int>(0, 15) == 0)
			? FDP.ConsumeIntegralInRange<short>(-5, TotalSlots + 5)
			: FDP.ConsumeIntegralInRange<short>(0, static_cast<short>(TotalSlots - 1));

		cItem ClickedItem;
		if ((SlotNum >= 0) && (SlotNum < TotalSlots))
		{
			if (const cItem * Ptr = Window.GetSlot(Player, SlotNum); Ptr != nullptr)
			{
				ClickedItem = *Ptr;
			}
		}

		Window.Clicked(Player, WinID, SlotNum, Action, ClickedItem);
		AssertConserved(Chest, MainInv, Hotbar, Player.GetDraggingItem(), Tossed, Expected);
	}

	if (!Player.GetDraggingItem().IsEmpty())
	{
		Player.TossHeldItem(Player.GetDraggingItem().m_ItemCount);
	}
	Player.ClearInventoryPaintSlots();
	AssertConserved(Chest, MainInv, Hotbar, Player.GetDraggingItem(), Tossed, Expected);

	// Semantic oracle: Elytra must NOT accept general chestplate armor enchantments:
	{
		cItem Elytra(E_ITEM_ELYTRA, 1);
		if (
			Elytra.CanHaveEnchantment(cEnchantments::enchProtection) ||
			Elytra.CanHaveEnchantment(cEnchantments::enchFireProtection) ||
			Elytra.CanHaveEnchantment(cEnchantments::enchBlastProtection) ||
			Elytra.CanHaveEnchantment(cEnchantments::enchProjectileProtection) ||
			Elytra.CanHaveEnchantment(cEnchantments::enchThorns) ||
			!Elytra.CanHaveEnchantment(cEnchantments::enchUnbreaking)
		)
		{
			__builtin_trap();
		}
	}

	g_ActiveTossedLedger = nullptr;
	return 0;
}
