
// ItemGrid.cpp

// Implements the cItemGrid class representing a storage for items in a XY grid (chests, dispensers, inventory etc.)

#include "Globals.h"
#include "ItemGrid.h"
#include "Items/ItemHandler.h"
#include "Noise/Noise.h"





cItemGrid::cItemGrid(int a_Width, int a_Height):
	m_Width(a_Width),
	m_Height(a_Height),
	m_Slots(a_Width * a_Height),
	m_IsInTriggerListeners(false)
{
}





cItemGrid::~cItemGrid(void)
{
	// Grids destroyed on chunk unload, disconnect, or shutdown are serialized beforehand:
	if (m_Slots.IsStorageAllocated())
	{
		for (int i = 0; i < m_Slots.size(); i++)
		{
			m_Slots[i].ClearAfterLegacyTransfer();
		}
	}
}





bool cItemGrid::IsValidSlotNum(int a_SlotNum) const
{
	return ((a_SlotNum >= 0) && (a_SlotNum < m_Slots.size()));
}





bool cItemGrid::IsValidSlotCoords(int a_X, int a_Y) const
{
	return (
		(a_X >= 0) && (a_X < m_Width) &&
		(a_Y >= 0) && (a_Y < m_Height)
	);
}





int cItemGrid::GetSlotNum(int a_X, int a_Y) const
{
	if (!IsValidSlotCoords(a_X, a_Y))
	{
		LOGWARNING("%s: coords out of range: (%d, %d) in grid of size (%d, %d)",
			__FUNCTION__, a_X, a_Y, m_Width, m_Height
		);
		return -1;
	}
	return a_X + m_Width * a_Y;
}





void cItemGrid::GetSlotCoords(int a_SlotNum, int & a_X, int & a_Y) const
{
	if (!IsValidSlotNum(a_SlotNum))
	{
		LOGWARNING("%s: SlotNum out of range: %d in grid of range %d",
			__FUNCTION__, a_SlotNum, m_Slots.size()
		);
		a_X = -1;
		a_Y = -1;
		return;
	}
	a_X = a_SlotNum % m_Width;
	a_Y = a_SlotNum / m_Width;
}





void cItemGrid::CopyFrom(const cItemGrid & a_Src)
{
	if (m_Slots.IsStorageAllocated())
	{
		for (int i = 0; i < m_Slots.size(); i++)
		{
			m_Slots[i].ClearAfterLegacyTransfer();
		}
	}
	m_Width = a_Src.m_Width;
	m_Height = a_Src.m_Height;
	m_Slots = cLazyArray<cOwnedItem>(a_Src.m_Slots.size());
	if (a_Src.m_Slots.IsStorageAllocated())
	{
		for (int i = 0; i < a_Src.m_Slots.size(); i++)
		{
			if (!a_Src.m_Slots.GetAt(i).IsEmpty())
			{
				m_Slots[i] = cOwnedItem::AdoptFromLegacyCopy(a_Src.m_Slots.GetAt(i).GetLegacyReadOnly());
			}
		}
	}

	// The listeners are not copied
}





const cItem & cItemGrid::GetSlot(int a_X, int a_Y) const
{
	return GetSlot(GetSlotNum(a_X, a_Y));
}





const cItem & cItemGrid::GetSlot(int a_SlotNum) const
{
	if (!IsValidSlotNum(a_SlotNum))
	{
		LOGWARNING("%s: Invalid slot number, %d out of %d slots",
			__FUNCTION__, a_SlotNum, m_Slots.size()
		);
		a_SlotNum = 0;
	}
	return m_Slots.GetAt(a_SlotNum).GetLegacyReadOnly();
}





void cItemGrid::SetSlot(int a_X, int a_Y, const cItem & a_Item)
{
	SetSlot(GetSlotNum(a_X, a_Y), a_Item);
}





void cItemGrid::SetSlot(int a_X, int a_Y, short a_ItemType, char a_ItemCount, short a_ItemDamage)
{
	SetSlot(GetSlotNum(a_X, a_Y), cItem(a_ItemType, a_ItemCount, a_ItemDamage));
}





void cItemGrid::SetSlot(int a_SlotNum, const cItem & a_Item)
{
	if (!IsValidSlotNum(a_SlotNum))
	{
		LOGWARNING("%s: Invalid slot number %d out of %d slots",
			__FUNCTION__, a_SlotNum, m_Slots.size()
		);
		return;
	}

	if (!a_Item.IsEmpty() || m_Slots.IsStorageAllocated())
	{
		m_Slots[a_SlotNum].ClearAfterLegacyTransfer();
		if (!a_Item.IsEmpty())
		{
			m_Slots[a_SlotNum] = cOwnedItem::AdoptFromLegacyCopy(a_Item);
		}
	}
	TriggerListeners(a_SlotNum);
}





void cItemGrid::SetSlot(int a_SlotNum, short a_ItemType, char a_ItemCount, short a_ItemDamage)
{
	SetSlot(a_SlotNum, cItem(a_ItemType, a_ItemCount, a_ItemDamage));
}





void cItemGrid::EmptySlot(int a_X, int a_Y)
{
	EmptySlot(GetSlotNum(a_X, a_Y));
}





void cItemGrid::EmptySlot(int a_SlotNum)
{
	if (!IsValidSlotNum(a_SlotNum))
	{
		LOGWARNING("%s: Invalid slot number %d out of %d slots",
			__FUNCTION__, a_SlotNum, m_Slots.size()
		);
		return;
	}

	// Check if already empty:
	if (m_Slots.GetAt(a_SlotNum).IsEmpty())
	{
		return;
	}

	// Empty and notify
	m_Slots[a_SlotNum].ClearAfterLegacyTransfer();
	TriggerListeners(a_SlotNum);
}





bool cItemGrid::IsSlotEmpty(int a_SlotNum) const
{
	if (!IsValidSlotNum(a_SlotNum))
	{
		LOGWARNING("%s: Invalid slot number %d out of %d slots",
			__FUNCTION__, a_SlotNum, m_Slots.size()
		);
		return true;
	}
	return m_Slots.GetAt(a_SlotNum).IsEmpty();
}





bool cItemGrid::IsSlotEmpty(int a_X, int a_Y) const
{
	return IsSlotEmpty(GetSlotNum(a_X, a_Y));
}





void cItemGrid::Clear(void)
{
	if (!m_Slots.IsStorageAllocated())
	{
		return;  // Already clear
	}

	for (int i = 0; i < m_Slots.size(); i++)
	{
		m_Slots[i].ClearAfterLegacyTransfer();
		TriggerListeners(i);
	}
}





int cItemGrid::HowManyCanFit(const cItem & a_ItemStack, bool a_AllowNewStacks)
{
	int NumLeft = a_ItemStack.m_ItemCount;
	int MaxStack = a_ItemStack.GetMaxStackSize();

	if (!m_Slots.IsStorageAllocated())
	{
		// Grid is empty, all slots are available
		return a_AllowNewStacks ? std::min(NumLeft, m_Slots.size() * MaxStack) : 0;
	}

	for (const auto & OwnedSlot : m_Slots)
	{
		const cItem & Slot = OwnedSlot.GetLegacyReadOnly();
		if (Slot.IsEmpty())
		{
			if (a_AllowNewStacks)
			{
				NumLeft -= MaxStack;
			}
		}
		else if (Slot.IsEqual(a_ItemStack))
		{
			NumLeft -= MaxStack - Slot.m_ItemCount;
		}
		if (NumLeft <= 0)
		{
			// All items fit
			return a_ItemStack.m_ItemCount;
		}
	}  // for OwnedSlot - m_Slots[]
	return a_ItemStack.m_ItemCount - NumLeft;
}





char cItemGrid::AddItemToSlot(const cItem & a_ItemStack, int a_Slot, int a_Num, int a_MaxStack)
{
	if (!IsValidSlotNum(a_Slot))
	{
		LOGWARNING("%s: Invalid slot number %d out of %d slots",
			__FUNCTION__, a_Slot, m_Slots.size()
		);
		return 0;
	}

	const int32_t PrevCount = m_Slots[a_Slot].GetCount();
	const int32_t NewCount = std::min(a_MaxStack, static_cast<int>(PrevCount) + a_Num);
	const int32_t Added = (NewCount > PrevCount) ? (NewCount - PrevCount) : 0;
	if (Added > 0)
	{
		cItem Temp(a_ItemStack.CopyOne());
		Temp.m_ItemCount = static_cast<char>(Added);
		cOwnedItem Incoming = cOwnedItem::AdoptFromLegacy(Temp);
		(void)ItemTransferKernels::TransferMove(Incoming, m_Slots[a_Slot], Added);
		Incoming.ClearAfterLegacyTransfer();
	}
	TriggerListeners(a_Slot);
	return static_cast<char>(Added);
}





char cItemGrid::AddItem(cItem & a_ItemStack, bool a_AllowNewStacks, int a_PrioritySlot)
{
	char NumLeft = a_ItemStack.m_ItemCount;
	char MaxStack = a_ItemStack.GetMaxStackSize();

	if ((a_PrioritySlot != -1) && !IsValidSlotNum(a_PrioritySlot))
	{
		LOGWARNING("%s: Invalid slot number %d out of %d slots",
			__FUNCTION__, a_PrioritySlot, m_Slots.size()
		);
		a_PrioritySlot = -1;
	}

	if (!a_AllowNewStacks && !m_Slots.IsStorageAllocated())
	{
		return 0;  // No existing stacks to add to
	}

	// Try prioritySlot first:
	if (
		(a_PrioritySlot != -1) &&
		(
			m_Slots[a_PrioritySlot].IsEmpty() ||
			m_Slots[a_PrioritySlot].GetLegacyReadOnly().IsEqual(a_ItemStack)
		)
	)
	{
		NumLeft -= AddItemToSlot(a_ItemStack, a_PrioritySlot, NumLeft, MaxStack);
	}

	// Scan existing stacks:
	for (int i = 0; i < m_Slots.size(); i++)
	{
		if (m_Slots[i].GetLegacyReadOnly().IsEqual(a_ItemStack))
		{
			NumLeft -= AddItemToSlot(a_ItemStack, i, NumLeft, MaxStack);
		}
		if (NumLeft <= 0)
		{
			// All items fit
			return a_ItemStack.m_ItemCount;
		}
	}  // for i - m_Slots[]

	if (!a_AllowNewStacks)
	{
		return (a_ItemStack.m_ItemCount - NumLeft);
	}

	for (int i = 0; i < m_Slots.size(); i++)
	{
		if (m_Slots[i].IsEmpty())
		{
			NumLeft -= AddItemToSlot(a_ItemStack, i, NumLeft, MaxStack);
		}
		if (NumLeft <= 0)
		{
			// All items fit
			return a_ItemStack.m_ItemCount;
		}
	}  // for i - m_Slots[]
	return (a_ItemStack.m_ItemCount - NumLeft);
}





char cItemGrid::AddItems(cItems & a_ItemStackList, bool a_AllowNewStacks, int a_PrioritySlot)
{
	char TotalAdded = 0;
	for (cItems::iterator itr = a_ItemStackList.begin(); itr != a_ItemStackList.end();)
	{
		char NumAdded = AddItem(*itr, a_AllowNewStacks, a_PrioritySlot);
		if (itr->m_ItemCount == NumAdded)
		{
			itr = a_ItemStackList.erase(itr);
		}
		else
		{
			itr->m_ItemCount -= NumAdded;
			++itr;
		}
		TotalAdded += NumAdded;
	}
	return TotalAdded;
}





char cItemGrid::RemoveItem(const cItem & a_ItemStack)
{
	char NumLeft = a_ItemStack.m_ItemCount;

	if (!m_Slots.IsStorageAllocated())
	{
		return 0;  // No items to remove
	}

	for (int i = 0; i < m_Slots.size(); i++)
	{
		if (NumLeft <= 0)
		{
			break;
		}

		if (m_Slots[i].GetLegacyReadOnly().IsEqual(a_ItemStack))
		{
			const int32_t Removed = m_Slots[i].DeductForAdapter(static_cast<int32_t>(NumLeft));
			NumLeft = static_cast<char>(static_cast<int32_t>(NumLeft) - Removed);
			TriggerListeners(i);
		}
	}

	return (a_ItemStack.m_ItemCount - NumLeft);
}





cItem * cItemGrid::FindItem(const cItem & a_RecipeItem)
{
	if (!m_Slots.IsStorageAllocated())
	{
		return nullptr;
	}

	for (int i = 0; i < m_Slots.size(); i++)
	{
		// Items are equal if none is greater than the other
		auto compare = cItem::sItemCompare{};
		const cItem & Slot = m_Slots[i].GetLegacyReadOnly();
		if (!compare(a_RecipeItem, Slot) &&
			!compare(Slot, a_RecipeItem))
		{
			return &(m_Slots[i].UnsafeLegacyMutableAccess());
		}
	}

	return nullptr;
}





char cItemGrid::ChangeSlotCount(int a_SlotNum, char a_AddToCount)
{
	if (!IsValidSlotNum(a_SlotNum))
	{
		LOGWARNING("%s: Invalid slot number %d out of %d slots, ignoring the call, returning -1",
			__FUNCTION__, a_SlotNum, m_Slots.size()
		);
		return -1;
	}

	if (m_Slots.GetAt(a_SlotNum).IsEmpty())
	{
		// The item is empty, it's not gonna change
		return 0;
	}

	if (a_AddToCount < 0)
	{
		(void)m_Slots[a_SlotNum].DeductForAdapter(static_cast<int32_t>(-a_AddToCount));
		TriggerListeners(a_SlotNum);
		return static_cast<char>(m_Slots[a_SlotNum].GetCount());
	}

	if (a_AddToCount > 0)
	{
		const int32_t Cur = m_Slots[a_SlotNum].GetCount();
		const int32_t Max = m_Slots[a_SlotNum].GetMaxStack();
		const int32_t Space = (Max > Cur) ? (Max - Cur) : 0;
		const int32_t ToAdd = (static_cast<int32_t>(a_AddToCount) < Space) ? static_cast<int32_t>(a_AddToCount) : Space;
		if (ToAdd > 0)
		{
			cItem Temp(m_Slots[a_SlotNum].GetLegacyReadOnly().CopyOne());
			Temp.m_ItemCount = static_cast<char>(ToAdd);
			cOwnedItem Incoming = cOwnedItem::AdoptFromLegacy(Temp);
			(void)ItemTransferKernels::TransferMove(Incoming, m_Slots[a_SlotNum], ToAdd);
			Incoming.ClearAfterLegacyTransfer();
		}
	}

	TriggerListeners(a_SlotNum);
	return static_cast<char>(m_Slots[a_SlotNum].GetCount());
}





char cItemGrid::ChangeSlotCount(int a_X, int a_Y, char a_AddToCount)
{
	return ChangeSlotCount(GetSlotNum(a_X, a_Y), a_AddToCount);
}





cItem cItemGrid::RemoveOneItem(int a_SlotNum)
{
	if (!IsValidSlotNum(a_SlotNum))
	{
		LOGWARNING("%s: Invalid slot number %d out of %d slots, ignoring the call, returning empty item",
			__FUNCTION__, a_SlotNum, m_Slots.size()
		);
		return cItem();
	}

	// If the slot is empty, return an empty item
	if (m_Slots.GetAt(a_SlotNum).IsEmpty())
	{
		return cItem();
	}

	// Conserving linear split of 1 item out of the owned slot:
	cOwnedItem One = m_Slots[a_SlotNum].Split(1);

	// Notify everyone of the change
	TriggerListeners(a_SlotNum);

	// Return the stored one item
	return cOwnedItem::ReleaseToLegacy(std::move(One));
}





cItem cItemGrid::RemoveOneItem(int a_X, int a_Y)
{
	return RemoveOneItem(GetSlotNum(a_X, a_Y));
}





int cItemGrid::HowManyItems(const cItem & a_Item)
{
	if (!m_Slots.IsStorageAllocated())
	{
		return 0;
	}

	int res = 0;
	for (auto & OwnedSlot : m_Slots)
	{
		if (OwnedSlot.GetLegacyReadOnly().IsEqual(a_Item))
		{
			res += OwnedSlot.GetCount();
		}
	}
	return res;
}





bool cItemGrid::HasItems(const cItem & a_ItemStack)
{
	int CurrentlyHave = HowManyItems(a_ItemStack);
	return (CurrentlyHave >= a_ItemStack.m_ItemCount);
}





int cItemGrid::GetFirstEmptySlot(void) const
{
	return GetNextEmptySlot(-1);
}





int cItemGrid::GetFirstUsedSlot(void) const
{
	return GetNextUsedSlot(-1);
}





int cItemGrid::GetLastEmptySlot(void) const
{
	for (int i = m_Slots.size() - 1; i >= 0; i--)
	{
		if (m_Slots.GetAt(i).IsEmpty())
		{
			return i;
		}
	}
	return -1;
}





int cItemGrid::GetLastUsedSlot(void) const
{
	if (!m_Slots.IsStorageAllocated())
	{
		return -1;  // No slots are used
	}

	for (int i = m_Slots.size() - 1; i >= 0; i--)
	{
		if (!m_Slots.GetAt(i).IsEmpty())
		{
			return i;
		}
	}
	return -1;
}





int cItemGrid::GetNextEmptySlot(int a_StartFrom) const
{
	if ((a_StartFrom != -1) && !IsValidSlotNum(a_StartFrom))
	{
		LOGWARNING("%s: Invalid slot number %d out of %d slots",
			__FUNCTION__, a_StartFrom, m_Slots.size()
		);
		a_StartFrom = -1;
	}

	for (int i = a_StartFrom + 1; i < m_Slots.size(); i++)
	{
		if (m_Slots.GetAt(i).IsEmpty())
		{
			return i;
		}
	}
	return -1;
}





int cItemGrid::GetNextUsedSlot(int a_StartFrom) const
{
	if ((a_StartFrom != -1) && !IsValidSlotNum(a_StartFrom))
	{
		LOGWARNING("%s: Invalid slot number %d out of %d slots",
			__FUNCTION__, a_StartFrom, m_Slots.size()
		);
		a_StartFrom = -1;
	}

	if (!m_Slots.IsStorageAllocated())
	{
		return -1;  // No slots are used
	}

	for (int i = a_StartFrom + 1; i < m_Slots.size(); i++)
	{
		if (!m_Slots.GetAt(i).IsEmpty())
		{
			return i;
		}
	}
	return -1;
}





void cItemGrid::CopyToItems(cItems & a_Items) const
{
	if (!m_Slots.IsStorageAllocated())
	{
		return;  // Nothing to copy
	}

	for (const auto & OwnedSlot : m_Slots)
	{
		if (!OwnedSlot.IsEmpty())
		{
			a_Items.push_back(OwnedSlot.GetLegacyReadOnly());
		}
	}  // for OwnedSlot - m_Slots[]
}





bool cItemGrid::DamageItem(int a_SlotNum, short a_Amount)
{
	if (!IsValidSlotNum(a_SlotNum))
	{
		LOGWARNING("%s: invalid slot number %d out of %d slots, ignoring.", __FUNCTION__, a_SlotNum, m_Slots.size());
		return false;
	}

	if (!m_Slots.IsStorageAllocated())
	{
		return false;  // Nothing to damage
	}

	return m_Slots[a_SlotNum].DamageItem(a_Amount);
}





bool cItemGrid::DamageItem(int a_X, int a_Y, short a_Amount)
{
	return DamageItem(GetSlotNum(a_X, a_Y), a_Amount);
}





void cItemGrid::GenerateRandomLootWithBooks(const cLootProbab * a_LootProbabs, size_t a_CountLootProbabs, int a_NumSlots, int a_Seed)
{
	// Calculate the total weight:
	int TotalProbab = 1;
	for (size_t i = 0; i < a_CountLootProbabs; i++)
	{
		TotalProbab += a_LootProbabs[i].m_Weight;
	}

	// Pick the loot items:
	cNoise Noise(a_Seed);
	for (int i = 0; i < a_NumSlots; i++)
	{
		int Rnd = (Noise.IntNoise1DInt(i) / 7);
		int LootRnd = Rnd % TotalProbab;
		Rnd >>= 8;
		cItem CurrentLoot = cItem(E_ITEM_ENCHANTED_BOOK, 1, 0);

		// Choose the enchantments
		cWeightedEnchantments Enchantments;
		cEnchantments::AddItemEnchantmentWeights(Enchantments, E_ITEM_BOOK, static_cast<unsigned>(24 + Noise.IntNoise2DInt(a_Seed, TotalProbab) % 7));
		int NumEnchantments = Noise.IntNoise3DInt(TotalProbab, Rnd, a_Seed) % 5;  // The number of enchantments this book wil get.

		for (int j = 0; j <= NumEnchantments; j++)
		{
			cEnchantments Enchantment = cEnchantments::SelectEnchantmentFromVector(Enchantments, Noise.IntNoise2DInt(NumEnchantments, i));
			CurrentLoot.m_Enchantments.Add(Enchantment);
			cEnchantments::RemoveEnchantmentWeightFromVector(Enchantments, Enchantment);
			cEnchantments::CheckEnchantmentConflictsFromVector(Enchantments, Enchantment);
		}

		for (size_t j = 0; j < a_CountLootProbabs; j++)
		{
			LootRnd -= a_LootProbabs[j].m_Weight;
			if (LootRnd < 0)
			{
				CurrentLoot = a_LootProbabs[j].m_Item;
				if ((a_LootProbabs[j].m_MaxAmount - a_LootProbabs[j].m_MinAmount) > 0)
				{
					CurrentLoot.m_ItemCount = static_cast<char>(a_LootProbabs[j].m_MinAmount + (Rnd % (a_LootProbabs[j].m_MaxAmount - a_LootProbabs[j].m_MinAmount)));
				}
				else
				{
					CurrentLoot.m_ItemCount = static_cast<char>(a_LootProbabs[j].m_MinAmount);
				}
				Rnd >>= 8;
				break;
			}
		}  // for j - a_LootProbabs[]
		SetSlot(Rnd % m_Slots.size(), CurrentLoot);
	}  // for i - NumSlots
}





void cItemGrid::AddListener(cListener & a_Listener)
{
	cCSLock Lock(m_CSListeners);
	ASSERT(!m_IsInTriggerListeners);  // Must not call this while in TriggerListeners()
	m_Listeners.push_back(&a_Listener);
}





cItemView cItemGrid::GetSlotView(int a_SlotNum) const
{
	if (!IsValidSlotNum(a_SlotNum))
	{
		return cItemView();
	}
	return m_Slots.GetAt(a_SlotNum).View();
}





cItemView cItemGrid::GetSlotView(int a_X, int a_Y) const
{
	return GetSlotView(GetSlotNum(a_X, a_Y));
}





int cItemGrid::TransferSlotTo(int a_SrcSlotNum, cItemGrid & a_DstGrid, int a_DstSlotNum, int a_MaxMove)
{
	if (!IsValidSlotNum(a_SrcSlotNum) || !a_DstGrid.IsValidSlotNum(a_DstSlotNum) || (a_MaxMove <= 0))
	{
		return 0;
	}
	if ((this == &a_DstGrid) && (a_SrcSlotNum == a_DstSlotNum))
	{
		return 0;
	}
	if (!m_Slots.IsStorageAllocated() || m_Slots.GetAt(a_SrcSlotNum).IsEmpty())
	{
		return 0;
	}
	const int32_t Moved = ItemTransferKernels::TransferMove(m_Slots[a_SrcSlotNum], a_DstGrid.m_Slots[a_DstSlotNum], a_MaxMove);
	if (Moved > 0)
	{
		TriggerListeners(a_SrcSlotNum);
		a_DstGrid.TriggerListeners(a_DstSlotNum);
	}
	return Moved;
}





bool cItemGrid::SwapSlots(int a_SlotNum, cItemGrid & a_OtherGrid, int a_OtherSlotNum)
{
	if (!IsValidSlotNum(a_SlotNum) || !a_OtherGrid.IsValidSlotNum(a_OtherSlotNum))
	{
		return false;
	}
	if ((this == &a_OtherGrid) && (a_SlotNum == a_OtherSlotNum))
	{
		return false;
	}
	const bool Swapped = ItemTransferKernels::TransferSwap(m_Slots[a_SlotNum], a_OtherGrid.m_Slots[a_OtherSlotNum]);
	if (Swapped)
	{
		TriggerListeners(a_SlotNum);
		a_OtherGrid.TriggerListeners(a_OtherSlotNum);
	}
	return Swapped;
}





bool cItemGrid::MintSlot(int a_SlotNum, const cItem & a_Blueprint, const AString & a_Reason)
{
	if (!IsValidSlotNum(a_SlotNum) || a_Blueprint.IsEmpty() || !m_Slots.GetAt(a_SlotNum).IsEmpty())
	{
		return false;
	}
	m_Slots[a_SlotNum] = cOwnedItem::Mint(a_Blueprint, a_Reason.c_str());
	TriggerListeners(a_SlotNum);
	return true;
}





int cItemGrid::BurnSlot(int a_SlotNum, const AString & a_Reason)
{
	if (!IsValidSlotNum(a_SlotNum) || !m_Slots.IsStorageAllocated() || m_Slots.GetAt(a_SlotNum).IsEmpty())
	{
		return 0;
	}
	const int Count = m_Slots[a_SlotNum].GetCount();
	cOwnedItem::Burn(m_Slots[a_SlotNum].Take(), a_Reason.c_str());
	TriggerListeners(a_SlotNum);
	return Count;
}





cOwnedItem & cItemGrid::GetOwnedSlot(int a_SlotNum)
{
	if (!IsValidSlotNum(a_SlotNum))
	{
		LOGWARNING("%s: Invalid slot number %d out of %d slots", __FUNCTION__, a_SlotNum, m_Slots.size());
		a_SlotNum = 0;
	}
	return m_Slots[a_SlotNum];
}





const cOwnedItem & cItemGrid::GetOwnedSlot(int a_SlotNum) const
{
	if (!IsValidSlotNum(a_SlotNum))
	{
		LOGWARNING("%s: Invalid slot number %d out of %d slots", __FUNCTION__, a_SlotNum, m_Slots.size());
		a_SlotNum = 0;
	}
	return m_Slots.GetAt(a_SlotNum);
}





cOwnedItem cItemGrid::TakeOwnedSlot(int a_SlotNum)
{
	if (!IsValidSlotNum(a_SlotNum) || !m_Slots.IsStorageAllocated())
	{
		return cOwnedItem();
	}
	if (m_Slots.GetAt(a_SlotNum).IsEmpty())
	{
		return cOwnedItem();
	}
	cOwnedItem Taken = m_Slots[a_SlotNum].Take();
	TriggerListeners(a_SlotNum);
	return Taken;
}





cOwnedItem cItemGrid::PutOwnedSlot(int a_SlotNum, cOwnedItem && a_Item)
{
	if (!IsValidSlotNum(a_SlotNum) || a_Item.IsEmpty())
	{
		return std::move(a_Item);
	}
	const int32_t Moved = ItemTransferKernels::TransferMove(a_Item, m_Slots[a_SlotNum], a_Item.GetCount());
	if (Moved > 0)
	{
		TriggerListeners(a_SlotNum);
	}
	return std::move(a_Item);
}





void cItemGrid::DrainToOwnedItems(cOwnedItems & a_Out)
{
	if (!m_Slots.IsStorageAllocated())
	{
		return;
	}
	for (int i = 0; i < m_Slots.size(); i++)
	{
		if (!m_Slots.GetAt(i).IsEmpty())
		{
			a_Out.Push(TakeOwnedSlot(i));
		}
	}
}





void cItemGrid::RemoveListener(cListener & a_Listener)
{
	cCSLock Lock(m_CSListeners);
	ASSERT(!m_IsInTriggerListeners);  // Must not call this while in TriggerListeners()
	for (cListeners::iterator itr = m_Listeners.begin(), end = m_Listeners.end(); itr != end; ++itr)
	{
		if (*itr == &a_Listener)
		{
			m_Listeners.erase(itr);
			return;
		}
	}  // for itr - m_Listeners[]
}





void cItemGrid::TriggerListeners(int a_SlotNum)
{
	cListeners Listeners;
	{
		cCSLock Lock(m_CSListeners);
		m_IsInTriggerListeners = true;
		Listeners = m_Listeners;
	}
	for (cListeners::iterator itr = Listeners.begin(), end = Listeners.end(); itr != end; ++itr)
	{
		(*itr)->OnSlotChanged(this, a_SlotNum);
	}  // for itr - m_Listeners[]
	m_IsInTriggerListeners = false;
}
