
// SlotArea.h

// Interfaces to the cSlotArea class representing a contiguous area of slots in a UI window




#pragma once

#include "../Inventory.h"
#include "../ItemSlotAdapters.h"
#include "../OwnedItem.h"





class cHorse;
class cWindow;
class cPlayer;
class cBeaconEntity;
class cBrewingstandEntity;
class cChestEntity;
class cEnderChestEntity;
class cFurnaceEntity;
class cMinecartWithChest;
class cCraftingRecipe;
class cWorld;





class cSlotArea
{
public:
	cSlotArea(int a_NumSlots, cWindow & a_ParentWindow);
	virtual ~cSlotArea() {}  // force a virtual destructor in all subclasses

	int GetNumSlots(void) const { return m_NumSlots; }

	/** Called to retrieve an item in the specified slot for the specified player. Must return a valid cItem. */
	virtual const cItem * GetSlot(int a_SlotNum, cPlayer & a_Player) const = 0;

	/** Returns true if a player may place or drag-paint items directly into the given slot.
	Output-only slots (e.g. crafting and anvil result slots) override this to return false. */
	virtual bool CanAcceptPlayerPlacement(int a_SlotNum) const { UNUSED(a_SlotNum); return true; }

	/** Returns true if the specified slot is a virtual or read-only output slot (crafting slot 0,
	anvil slot 2, furnace slot 2) that must never absorb items or be drained by double-click. */
	virtual bool IsSlotReadOnly(int a_SlotNum) const { UNUSED(a_SlotNum); return false; }

	/** Returns true if a_Item (or an empty item) is permitted in a_SlotNum (enforces typed armor,
	beacon, enchanting, furnace fuel, and horse slots across clicks, number-key swaps, and paints). */
	virtual bool CanAcceptItem(int a_SlotNum, const cItem & a_Item) const { UNUSED(a_SlotNum); UNUSED(a_Item); return true; }

	/** Called to set an item in the specified slot for the specified player */
	virtual void SetSlot(int a_SlotNum, cPlayer & a_Player, const cItem & a_Item) = 0;

	/** Called when a player clicks in the window. Parameters taken from the click packet. */
	virtual void Clicked(cPlayer & a_Player, int a_SlotNum, eClickAction a_ClickAction, const cItem & a_ClickedItem);

	/** Called from Clicked when the action is a shiftclick (left or right) */
	virtual void ShiftClicked(cPlayer & a_Player, int a_SlotNum, const cItem & a_ClickedItem);

	/** Called from Clicked when the action is a caDblClick */
	virtual void DblClicked(cPlayer & a_Player, int a_SlotNum);

	/** Called from Clicked when the action is a middleclick */
	virtual void MiddleClicked(cPlayer & a_Player, int a_SlotNum);

	/** Called from Clicked when the action is a drop click. */
	virtual void DropClicked(cPlayer & a_Player, int a_SlotNum, bool a_DropStack);

	/** Called from Clicked when the action is a number click. */
	virtual void NumberClicked(cPlayer & a_Player, int a_SlotNum, eClickAction a_ClickAction);

	/** Called when a new player opens the same parent window. The window already tracks the player. CS-locked. */
	virtual void OnPlayerAdded(cPlayer & a_Player);

	/** Called when one of the players closes the parent window. The window already doesn't track the player. CS-locked. */
	virtual void OnPlayerRemoved(cPlayer & a_Player);

	/** Called to store as much of a_ItemStack in the area as possible. a_ItemStack is modified to reflect the change.
	The default implementation searches each slot for available space and distributes the stack there.
	if a_ShouldApply is true, the changes are written into the slots;
	if a_ShouldApply is false, only a_ItemStack is modified to reflect the number of fits (for fit-testing purposes)
	If a_KeepEmptySlots is true, empty slots will be skipped and won't be filled */
	virtual void DistributeStack(cItem & a_ItemStack, cPlayer & a_Player, bool a_ShouldApply, bool a_KeepEmptySlots, bool a_BackFill);

	/** Called on DblClicking to collect all stackable items into hand.
	The items are accumulated in a_Dragging and removed from the slots immediately.
	If a_CollectFullStacks is false, slots with full stacks are skipped while collecting.
	Returns true if full stack has been collected in a_Dragging, false if there's space remaining to fill. */
	virtual bool CollectItemsToHand(cItem & a_Dragging, cPlayer & a_Player, bool a_CollectFullStacks);

protected:
	int       m_NumSlots;
	cWindow & m_ParentWindow;
} ;





/** Handles any part of the inventory, using parameters in constructor to distinguish between the parts */
class cSlotAreaInventoryBase:
	public cSlotArea
{
	using Super = cSlotArea;

public:

	cSlotAreaInventoryBase(int a_NumSlots, int a_SlotOffset, cWindow & a_ParentWindow);

	// Creative inventory's click handling is somewhat different from survival inventory's, handle that here:
	virtual void Clicked(cPlayer & a_Player, int a_SlotNum, eClickAction a_ClickAction, const cItem & a_ClickedItem) override;

	virtual const cItem * GetSlot(int a_SlotNum, cPlayer & a_Player) const override;
	virtual void          SetSlot(int a_SlotNum, cPlayer & a_Player, const cItem & a_Item) override;

protected:
	int m_SlotOffset;  // Index that this area's slot 0 has in the underlying cInventory
} ;





/** Handles the main inventory of each player, excluding the armor and hotbar */
class cSlotAreaInventory:
	public cSlotAreaInventoryBase
{
	using Super = cSlotAreaInventoryBase;

public:

	cSlotAreaInventory(cWindow & a_ParentWindow):
		Super(cInventory::invInventoryCount, cInventory::invInventoryOffset, a_ParentWindow)
	{
	}
} ;





/** Handles the hotbar of each player */
class cSlotAreaHotBar:
	public cSlotAreaInventoryBase
{
	using Super = cSlotAreaInventoryBase;

public:
	cSlotAreaHotBar(cWindow & a_ParentWindow):
		Super(cInventory::invHotbarCount, cInventory::invHotbarOffset, a_ParentWindow)
	{
	}
} ;





/** Handles the shield of each player */
class cSlotAreaShield:
	public cSlotAreaInventoryBase
{
	using Super = cSlotAreaInventoryBase;

public:

	cSlotAreaShield(cWindow & a_ParentWindow):
		Super(cInventory::invShieldCount, cInventory::invShieldOffset, a_ParentWindow)
	{
	}
};





/** Handles the armor area of the player's inventory */
class cSlotAreaArmor:
	public cSlotAreaInventoryBase
{
	using Super = cSlotAreaInventoryBase;

public:

	cSlotAreaArmor(cWindow & a_ParentWindow):
		Super(cInventory::invArmorCount, cInventory::invArmorOffset, a_ParentWindow)
	{
	}

	/** Distributing the stack is allowed only for compatible items (helmets into helmet slot etc.) */
	virtual bool CanAcceptPlayerPlacement(int a_SlotNum) const override { UNUSED(a_SlotNum); return false; }
	virtual bool CanAcceptItem(int a_SlotNum, const cItem & a_Item) const override { return a_Item.IsEmpty() || CanPlaceArmorInSlot(a_SlotNum, a_Item); }
	virtual void DistributeStack(cItem & a_ItemStack, cPlayer & a_Player, bool a_ShouldApply, bool a_KeepEmptySlots, bool a_BackFill) override;

	/** Called when a player clicks in the window. Parameters taken from the click packet. */
	virtual void Clicked(cPlayer & a_Player, int a_SlotNum, eClickAction a_ClickAction, const cItem & a_ClickedItem) override;

	static bool CanPlaceArmorInSlot(int a_SlotNum, const cItem & a_Item);
} ;





/** Handles any slot area that is representing a cItemGrid; same items for all the players */
class cSlotAreaItemGrid:
	public cSlotArea,
	public cItemGrid::cListener
{
	using Super = cSlotArea;

public:

	cSlotAreaItemGrid(cItemGrid & a_ItemGrid, cWindow & a_ParentWindow);

	virtual ~cSlotAreaItemGrid() override;

	virtual const cItem * GetSlot(int a_SlotNum, cPlayer & a_Player) const override;
	virtual void          SetSlot(int a_SlotNum, cPlayer & a_Player, const cItem & a_Item) override;

protected:
	cItemGrid & m_ItemGrid;

	// cItemGrid::cListener overrides:
	virtual void OnSlotChanged(cItemGrid * a_ItemGrid, int a_SlotNum) override;
} ;





/** A cSlotArea with items layout that is private to each player and is temporary, such as
a crafting grid or an enchantment table.
This common ancestor stores the items in a per-player map. It also implements tossing items from the map. */
class cSlotAreaTemporary:
	public cSlotArea
{
	using Super = cSlotArea;

public:

	cSlotAreaTemporary(int a_NumSlots, cWindow & a_ParentWindow);

	// cSlotArea overrides:
	virtual const cItem * GetSlot        (int a_SlotNum, cPlayer & a_Player) const override;
	virtual void          SetSlot        (int a_SlotNum, cPlayer & a_Player, const cItem & a_Item) override;
	virtual void          OnPlayerAdded  (cPlayer & a_Player) override;
	virtual void          OnPlayerRemoved(cPlayer & a_Player) override;

	/** Tosses the player's items in slots [a_Begin, a_End) (ie. incl. a_Begin, but excl. a_End) */
	void TossItems(cPlayer & a_Player, int a_Begin, int a_End);

protected:
	using cItemMap = std::map<UInt32, std::vector<cItem> >;  // Maps EntityID -> items

	cItemMap m_Items;

	/** Returns the pointer to the slot array for the player specified. */
	cItem * GetPlayerSlots(cPlayer & a_Player);
} ;





class cSlotAreaCrafting:
	public cSlotAreaTemporary
{
	using Super = cSlotAreaTemporary;

public:

	/** a_GridSize is allowed to be only 2 or 3 */
	cSlotAreaCrafting(int a_GridSize, cWindow & a_ParentWindow);

	// cSlotAreaTemporary overrides:
	virtual bool CanAcceptPlayerPlacement(int a_SlotNum) const override { return (a_SlotNum != 0); }
	virtual bool IsSlotReadOnly(int a_SlotNum) const override { return (a_SlotNum == 0); }
	virtual void Clicked        (cPlayer & a_Player, int a_SlotNum, eClickAction a_ClickAction, const cItem & a_ClickedItem) override;
	virtual void DblClicked     (cPlayer & a_Player, int a_SlotNum) override;
	virtual void OnPlayerRemoved(cPlayer & a_Player) override;
	virtual void SetSlot        (int a_SlotNum, cPlayer & a_Player, const cItem & a_Item) override;

	// Distributing items into this area is completely disabled
	virtual void DistributeStack(cItem & a_ItemStack, cPlayer & a_Player, bool a_ShouldApply, bool a_KeepEmptySlots, bool a_BackFill) override;

	/** Clear the crafting grid */
	void ClearCraftingGrid(cPlayer & a_Player);

	/** Loads the given Recipe into the crafting grid */
	void LoadRecipe(cPlayer & a_Player, UInt32 a_RecipeId);

protected:
	/** Maps player's EntityID -> current recipe.
	Not a std::map because cCraftingGrid needs proper constructor params. */
	typedef std::list<std::pair<UInt32, cCraftingRecipe> > cRecipeMap;

	int        m_GridSize;
	cRecipeMap m_Recipes;

	/** Handles a click in the result slot.
	Crafts using the current recipe, if possible. */
	void ClickedResult(cPlayer & a_Player);

	/** Handles a shift-click in the result slot.
	Crafts using the current recipe until it changes or no more space for result. */
	void ShiftClickedResult(cPlayer & a_Player);

	/** Handles a drop-click in the result slot. */
	void DropClickedResult(cPlayer & a_Player);

	/** Updates the current recipe and result slot based on the ingredients currently in the crafting grid of the specified player. */
	void UpdateRecipe(cPlayer & a_Player);

	/** Retrieves the recipe for the specified player from the map, or creates one if not found. */
	cCraftingRecipe & GetRecipeForPlayer(cPlayer & a_Player);

	/** Called after an item has been crafted to handle statistics e.t.c. */
	void HandleCraftItem(const cItem & a_Result, cPlayer & a_Player);
} ;





class cSlotAreaAnvil:
	public cSlotAreaTemporary
{
	using Super = cSlotAreaTemporary;

public:

	cSlotAreaAnvil(cWindow & a_ParentWindow);

	// cSlotArea overrides:
	virtual bool CanAcceptPlayerPlacement(int a_SlotNum) const override { return (a_SlotNum != 2); }
	virtual bool IsSlotReadOnly(int a_SlotNum) const override { return (a_SlotNum == 2); }
	virtual void Clicked(cPlayer & a_Player, int a_SlotNum, eClickAction a_ClickAction, const cItem & a_ClickedItem) override;
	virtual void ShiftClicked(cPlayer & a_Player, int a_SlotNum, const cItem & a_ClickedItem) override;
	virtual void DistributeStack(cItem & a_ItemStack, cPlayer & a_Player, bool a_ShouldApply, bool a_KeepEmptySlots, bool a_BackFill) override;

	// cSlotAreaTemporary overrides:
	virtual void OnPlayerRemoved(cPlayer & a_Player) override;

	/** Can the player take the item from the slot? */
	bool CanTakeResultItem(cPlayer & a_Player);

	/** Called when the player takes the item from the result slot.
	Returns true if the anvil broke and closed (destroying the parent window). */
	bool OnTakeResult(cPlayer & a_Player);

	/** Handles a click in the item slot. */
	void UpdateResult(cPlayer & a_Player);

protected:
	/** The maximum cost of repairing / renaming in the anvil. */
	int m_MaximumCost;

	/** The stack size of the second item where was used for repair */
	char m_StackSizeToBeUsedInRepair;
} ;





class cSlotAreaBeacon:
	public cSlotArea,
	public cItemGrid::cListener
{
	using Super = cSlotArea;

public:

	cSlotAreaBeacon(cBeaconEntity * a_Beacon, cWindow & a_ParentWindow);
	virtual ~cSlotAreaBeacon() override;

	static bool IsPlaceableItem(short a_ItemType);

	virtual bool          CanAcceptPlayerPlacement(int a_SlotNum) const override { UNUSED(a_SlotNum); return false; }
	virtual bool          CanAcceptItem(int a_SlotNum, const cItem & a_Item) const override { UNUSED(a_SlotNum); return a_Item.IsEmpty() || IsPlaceableItem(a_Item.m_ItemType); }
	virtual void          Clicked(cPlayer & a_Player, int a_SlotNum, eClickAction a_ClickAction, const cItem & a_ClickedItem) override;
	virtual void          DistributeStack(cItem & a_ItemStack, cPlayer & a_Player, bool a_ShouldApply, bool a_KeepEmptySlots, bool a_BackFill) override;
	virtual const cItem * GetSlot(int a_SlotNum, cPlayer & a_Player) const override;
	virtual void          SetSlot(int a_SlotNum, cPlayer & a_Player, const cItem & a_Item) override;

protected:
	cBeaconEntity * m_Beacon;

	// cItemGrid::cListener overrides:
	virtual void OnSlotChanged(cItemGrid * a_ItemGrid, int a_SlotNum) override;
} ;





class cSlotAreaEnchanting final :
	public cSlotAreaTemporary
{
	using Super = cSlotAreaTemporary;

public:

	cSlotAreaEnchanting(cWindow & a_ParentWindow, Vector3i a_BlockPos);

	// cSlotArea overrides:
	virtual bool CanAcceptPlayerPlacement(int a_SlotNum) const override { UNUSED(a_SlotNum); return false; }
	virtual bool CanAcceptItem(int a_SlotNum, const cItem & a_Item) const override;
	virtual void Clicked(cPlayer & a_Player, int a_SlotNum, eClickAction a_ClickAction, const cItem & a_ClickedItem) override;
	virtual void DistributeStack(cItem & a_ItemStack, cPlayer & a_Player, bool a_ShouldApply, bool a_KeepEmptySlots, bool a_BackFill) override;
	virtual void SetSlot(int a_SlotNum, cPlayer & a_Player, const cItem & a_Item) override;

	// cSlotAreaTemporary overrides:
	virtual void OnPlayerAdded  (cPlayer & a_Player) override;
	virtual void OnPlayerRemoved(cPlayer & a_Player) override;

	/* Get the number of bookshelves which are near the enchanting table */
	unsigned GetBookshelvesCount(cWorld & a_World);

	/* Return the read-only enchantment preview matching the chosen option (0, 1, 2).
	Cannot materialize an item stack on its own; must be applied to an owned item in slot 0. */
	cEnchantOptionPreview GetEnchantedOptionPreview(size_t a_EnchantOption) const;

	/** Returns true iff a_EnchantOption currently holds a valid enchantment preview. */
	bool HasEnchantedOption(size_t a_EnchantOption) const;

	/** Clears all cached enchantment options and resets window properties to prevent stale-option duplication. */
	void ClearEnchantmentOptions(void);

protected:

	/** Handles a click in the item slot. */
	void UpdateResult(cPlayer & a_Player);

	Vector3i m_BlockPos;
	std::array<cEnchantOptionPreview, 3> m_EnchantedItemOptions;
};





class cSlotAreaChest :
	public cSlotArea
{
public:
	cSlotAreaChest(cChestEntity * a_Chest, cWindow & a_ParentWindow);

	virtual const cItem * GetSlot(int a_SlotNum, cPlayer & a_Player) const override;
	virtual void          SetSlot(int a_SlotNum, cPlayer & a_Player, const cItem & a_Item) override;

protected:
	cChestEntity * m_Chest;
} ;





class cSlotAreaDoubleChest :
	public cSlotArea
{
public:
	cSlotAreaDoubleChest(cChestEntity * a_TopChest, cChestEntity * a_BottomChest, cWindow & a_ParentWindow);

	virtual const cItem * GetSlot(int a_SlotNum, cPlayer & a_Player) const override;
	virtual void          SetSlot(int a_SlotNum, cPlayer & a_Player, const cItem & a_Item) override;

protected:
	cChestEntity * m_TopChest;
	cChestEntity * m_BottomChest;
} ;





class cSlotAreaEnderChest :
	public cSlotArea
{
public:
	cSlotAreaEnderChest(cEnderChestEntity * a_EnderChest, cWindow & a_ParentWindow);

	virtual const cItem * GetSlot(int a_SlotNum, cPlayer & a_Player) const override;
	virtual void          SetSlot(int a_SlotNum, cPlayer & a_Player, const cItem & a_Item) override;

protected:
	cEnderChestEntity * m_EnderChest;
};





class cSlotAreaFurnace:
	public cSlotArea,
	public cItemGrid::cListener
{
	using Super = cSlotArea;

public:

	cSlotAreaFurnace(cFurnaceEntity * a_Furnace, cWindow & a_ParentWindow);

	virtual ~cSlotAreaFurnace() override;

	virtual bool          CanAcceptPlayerPlacement(int a_SlotNum) const override { return (a_SlotNum == 0); }
	virtual bool          IsSlotReadOnly(int a_SlotNum) const override { return (a_SlotNum == 2); }
	virtual bool          CanAcceptItem(int a_SlotNum, const cItem & a_Item) const override;
	virtual void          Clicked(cPlayer & a_Player, int a_SlotNum, eClickAction a_ClickAction, const cItem & a_ClickedItem) override;
	virtual void          DistributeStack(cItem & a_ItemStack, cPlayer & a_Player, bool a_ShouldApply, bool a_KeepEmptySlots, bool a_BackFill) override;
	virtual const cItem * GetSlot(int a_SlotNum, cPlayer & a_Player) const override;
	virtual void          SetSlot(int a_SlotNum, cPlayer & a_Player, const cItem & a_Item) override;

protected:
	cFurnaceEntity * m_Furnace;

	// cItemGrid::cListener overrides:
	virtual void OnSlotChanged(cItemGrid * a_ItemGrid, int a_SlotNum) override;

	/** Called after an item has been smelted to handle statistics etc. */
	void HandleSmeltItem(const cItem & a_Result, cPlayer & a_Player);
} ;





class cSlotAreaBrewingstand:
	public cSlotArea,
	public cItemGrid::cListener
{
	using Super = cSlotArea;

public:

	cSlotAreaBrewingstand(cBrewingstandEntity * a_Brewingstand, cWindow & a_ParentWindow);

	virtual ~cSlotAreaBrewingstand() override;

	virtual bool          CanAcceptPlayerPlacement(int a_SlotNum) const override { UNUSED(a_SlotNum); return false; }
	virtual void          Clicked(cPlayer & a_Player, int a_SlotNum, eClickAction a_ClickAction, const cItem & a_ClickedItem) override;
	virtual void          DistributeStack(cItem & a_ItemStack, cPlayer & a_Player, bool a_ShouldApply, bool a_KeepEmptySlots, bool a_BackFill) override;
	virtual const cItem * GetSlot(int a_SlotNum, cPlayer & a_Player) const override;
	virtual void          SetSlot(int a_SlotNum, cPlayer & a_Player, const cItem & a_Item) override;
protected:
	cBrewingstandEntity * m_Brewingstand;

	// cItemGrid::cListener overrides:
	virtual void OnSlotChanged(cItemGrid * a_ItemGrid, int a_SlotNum) override;

	/** Called after an item has been brewed to handle statistics etc. */
	void HandleBrewedItem(cPlayer & a_Player, const cItem & a_ClickedItem);
} ;





class cSlotAreaMinecartWithChest :
	public cSlotArea
{
public:
	cSlotAreaMinecartWithChest(cMinecartWithChest * a_ChestCart, cWindow & a_ParentWindow);

	virtual const cItem * GetSlot(int a_SlotNum, cPlayer & a_Player) const override;
	virtual void          SetSlot(int a_SlotNum, cPlayer & a_Player, const cItem & a_Item) override;

protected:
	cMinecartWithChest * m_Chest;
};





/** Slot area holding horse saddle and armor. */
class cSlotAreaHorse:
	public cSlotArea
{
public:
	enum
	{
		SaddleSlot,
		ArmorSlot
	};

	cSlotAreaHorse(cHorse & a_Horse, cWindow & a_ParentWindow);
	virtual void Clicked(cPlayer & a_Player, int a_SlotNum, eClickAction a_ClickAction, const cItem & a_ClickedItem) override;
	virtual const cItem * GetSlot(int a_SlotNum, cPlayer & a_Player) const override;
	virtual void SetSlot(int a_SlotNum, cPlayer & a_Player, const cItem & a_Item) override;
	virtual void DistributeStack(cItem & a_ItemStack, cPlayer & a_Player, bool a_ShouldApply, bool a_KeepEmptySlots, bool a_BackFill) override;
	virtual bool CanAcceptPlayerPlacement(int a_SlotNum) const override { UNUSED(a_SlotNum); return false; }
	virtual bool CanAcceptItem(int a_SlotNum, const cItem & a_Item) const override;
private:
	cHorse & m_Horse;
};





namespace ItemSlotAdapters
{
	/** Adapts a single cSlotArea slot to ItemTransferKernels::SlotConcept with read-only,
	type-acceptance, post-write read-back verification, and ItemLedger accounting. */
	class cSlotAreaSlot
	{
	public:
		cSlotAreaSlot(cSlotArea & a_Area, int a_SlotNum, cPlayer & a_Player) :
			m_Area(&a_Area),
			m_SlotNum(a_SlotNum),
			m_Player(&a_Player)
		{
		}

		const cItem & GetLegacyReadOnly(void) const
		{
			static const cItem s_Empty;
			const cItem * Ptr = m_Area->GetSlot(m_SlotNum, *m_Player);
			return (Ptr != nullptr) ? *Ptr : s_Empty;
		}

		bool IsValid(void) const
		{
			const cItem * Ptr = m_Area->GetSlot(m_SlotNum, *m_Player);
			if (Ptr == nullptr)
			{
				return false;
			}
			if (Ptr->IsEmpty())
			{
				return true;
			}
			const int32_t Max = static_cast<int32_t>(Ptr->GetMaxStackSize());
			const int32_t Cnt = static_cast<int32_t>(Ptr->m_ItemCount);
			return (Max >= 1) && (Max <= ItemTransferKernels::MAX_VANILLA_STACK_SIZE) && (Cnt >= 0) && (Cnt <= Max);
		}

		bool IsEmpty(void) const
		{
			const cItem * Ptr = m_Area->GetSlot(m_SlotNum, *m_Player);
			return (Ptr == nullptr) || Ptr->IsEmpty();
		}

		bool IsReadOnly(void) const
		{
			return m_Area->IsSlotReadOnly(m_SlotNum) || (m_Area->GetSlot(m_SlotNum, *m_Player) == nullptr);
		}

		int32_t GetCount(void) const
		{
			const cItem * Ptr = m_Area->GetSlot(m_SlotNum, *m_Player);
			return ((Ptr == nullptr) || Ptr->IsEmpty()) ? 0 : static_cast<int32_t>(Ptr->m_ItemCount);
		}

		int32_t GetMaxStack(void) const
		{
			const cItem * Ptr = m_Area->GetSlot(m_SlotNum, *m_Player);
			if ((Ptr == nullptr) || Ptr->IsEmpty())
			{
				return ItemTransferKernels::MAX_VANILLA_STACK_SIZE;
			}
			return static_cast<int32_t>(Ptr->GetMaxStackSize());
		}

		template <typename OtherSlotT>
		bool CanStackWith(const OtherSlotT & a_Other) const
		{
			return !IsEmpty() && !a_Other.IsEmpty() && GetLegacyReadOnly().IsEqual(a_Other.GetLegacyReadOnly());
		}

		template <typename OtherSlotT>
		bool CanAcceptFrom(const OtherSlotT & a_Src) const
		{
			return !IsReadOnly() && m_Area->CanAcceptItem(m_SlotNum, a_Src.GetLegacyReadOnly());
		}

		int32_t DeductForAdapter(int32_t a_Amount)
		{
			if (IsReadOnly() || (a_Amount <= 0) || IsEmpty())
			{
				return 0;
			}
			cItem Updated(GetLegacyReadOnly());
			const int32_t Before = static_cast<int32_t>(Updated.m_ItemCount);
			const int32_t ToDeduct = (a_Amount < Before) ? a_Amount : Before;
			Updated.m_ItemCount = static_cast<char>(Before - ToDeduct);
			if (Updated.m_ItemCount <= 0)
			{
				Updated.Empty();
			}
			m_Area->SetSlot(m_SlotNum, *m_Player, Updated);
			const int32_t After = GetCount();
			return (Before > After) ? (Before - After) : 0;
		}

		void SetForAdapter(const cItem & a_NewItem)
		{
			m_Area->SetSlot(m_SlotNum, *m_Player, a_NewItem);
		}

		template <typename SrcSlotT>
		int32_t ReceiveFrom(SrcSlotT & a_Src, int32_t a_Amount)
		{
			if (IsReadOnly() || (a_Amount <= 0) || a_Src.IsEmpty() || !CanAcceptFrom(a_Src))
			{
				return 0;
			}
			const cItem SrcSnap(a_Src.GetLegacyReadOnly());
			const int32_t Before = GetCount();
			cItem NewSlot(SrcSnap.CopyOne());
			NewSlot.m_ItemCount = static_cast<char>(Before + a_Amount);
			m_Area->SetSlot(m_SlotNum, *m_Player, NewSlot);

			// Read back actual written count so restricted slot setters never cause silent item loss:
			const int32_t After = GetCount();
			const int32_t ActualAdded = (After > Before) ? (After - Before) : 0;
			if (ActualAdded <= 0)
			{
				return 0;
			}
			ItemLedger::cScopedTransaction Tx("cSlotAreaSlot::ReceiveFrom", true);
			const ItemLedger::ItemKey Key{ SrcSnap.m_ItemType, SrcSnap.m_ItemDamage };
			ItemLedger::RecordTransferDelta(Key, ActualAdded);
			const int32_t ActualRemoved = a_Src.DeductForAdapter(ActualAdded);
			ItemLedger::RecordTransferDelta(Key, -ActualRemoved);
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
			ItemLedger::cScopedTransaction Tx("cSlotAreaSlot::SwapWith", true);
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
		cSlotArea * m_Area;
		int m_SlotNum;
		cPlayer * m_Player;
	};
}  // namespace ItemSlotAdapters
