
// ItemLedgerWorldAudit.cpp

// Implements ItemLedger::VerifyWorldConservation(cWorld &), summing every live survival
// item custodian in a cWorld (players, dragging cursors, ender chests, pickups, item frames,
// chest minecarts, villagers, and all loaded cBlockEntityWithItems) and auditing the result
// against the global survival conservation ledger.

#include "Globals.h"
#include "ItemLedger.h"

#ifdef CUBERITE_ENABLE_ITEM_LEDGER

#include "World.h"
#include "ItemGrid.h"
#include "Inventory.h"
#include "BlockEntities/BlockEntityWithItems.h"
#include "Entities/Player.h"
#include "Entities/Pickup.h"
#include "Entities/ItemFrame.h"
#include "Entities/Minecart.h"
#include "Mobs/Monster.h"
#include "Mobs/Villager.h"





namespace ItemLedger
{
	namespace
	{
		void AccumulateItem(CustodianSnapshot & a_Snapshot, const cItem & a_Item)
		{
			if (a_Item.IsEmpty() || (a_Item.m_ItemCount <= 0))
			{
				return;
			}
			a_Snapshot[{ a_Item.m_ItemType, a_Item.m_ItemDamage }] += static_cast<int64_t>(a_Item.m_ItemCount);
		}





		void AccumulateGrid(CustodianSnapshot & a_Snapshot, const cItemGrid & a_Grid)
		{
			const int NumSlots = a_Grid.GetNumSlots();
			for (int i = 0; i < NumSlots; ++i)
			{
				AccumulateItem(a_Snapshot, a_Grid.GetSlot(i));
			}
		}
	}  // namespace





	bool VerifyWorldConservation(cWorld & a_World, const char * a_Context)
	{
		CustodianSnapshot Snapshot;

		// 1. All players (full inventory, dragging cursor, ender chest):
		a_World.ForEachPlayer([&Snapshot](cPlayer & a_Player)
		{
			const cInventory & Inv = a_Player.GetInventory();
			for (int i = 0; i < cInventory::invNumSlots; ++i)
			{
				AccumulateItem(Snapshot, Inv.GetSlot(i));
			}
			AccumulateItem(Snapshot, a_Player.GetDraggingItem());
			AccumulateGrid(Snapshot, a_Player.GetEnderChestContents());
			return false;
		});

		// 2. All item-carrying entities (uncollected pickups, item frames, chest minecarts, villagers):
		a_World.ForEachEntity([&Snapshot](cEntity & a_Entity)
		{
			if (!a_Entity.IsTicking())
			{
				return false;
			}
			if (a_Entity.IsPickup())
			{
				const auto & Pickup = static_cast<const cPickup &>(a_Entity);
				if (!Pickup.IsCollected())
				{
					AccumulateItem(Snapshot, Pickup.GetItem());
				}
			}
			else if (a_Entity.IsItemFrame())
			{
				const auto & Frame = static_cast<const cItemFrame &>(a_Entity);
				AccumulateItem(Snapshot, Frame.GetItem());
			}
			else if (a_Entity.IsMinecart())
			{
				const auto * ChestCart = dynamic_cast<const cMinecartWithChest *>(&a_Entity);
				if (ChestCart != nullptr)
				{
					const int NumSlots = cMinecartWithChest::ContentsWidth * cMinecartWithChest::ContentsHeight;
					for (int i = 0; i < NumSlots; ++i)
					{
						AccumulateItem(Snapshot, ChestCart->GetSlot(i));
					}
				}
			}
			else if (a_Entity.IsMob())
			{
				const auto & Mob = static_cast<const cMonster &>(a_Entity);
				if (Mob.GetMobType() == mtVillager)
				{
					const auto & Villager = static_cast<const cVillager &>(Mob);
					AccumulateGrid(Snapshot, Villager.GetInventory());
				}
			}
			return false;
		});

		// 3. All loaded item-holding block entities (chests, furnaces, hoppers, dispensers, droppers, brewingstands, beacons):
		a_World.ForEachLoadedChunk([&a_World, &Snapshot](int a_ChunkX, int a_ChunkZ)
		{
			a_World.ForEachBlockEntityInChunk(a_ChunkX, a_ChunkZ, [&Snapshot](cBlockEntity & a_BlockEntity)
			{
				const auto * WithItems = dynamic_cast<const cBlockEntityWithItems *>(&a_BlockEntity);
				if (WithItems != nullptr)
				{
					AccumulateGrid(Snapshot, WithItems->GetContents());
				}
				return false;
			});
			return false;
		});

		return VerifyCustodianSnapshot(Snapshot, a_Context);
	}
}  // namespace ItemLedger

#endif  // CUBERITE_ENABLE_ITEM_LEDGER
