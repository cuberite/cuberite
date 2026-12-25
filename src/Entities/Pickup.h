
#pragma once

#include "Entity.h"
#include "../Item.h"
#include "../OwnedItem.h"





class cItemGrid;
class cPlayer;





// tolua_begin
class cPickup :
	public cEntity
{
	// tolua_end

	using Super = cEntity;

public:  // tolua_export

	CLASS_PROTODEF(cPickup)

	cPickup(Vector3d a_Pos, const cItem & a_Item, bool IsPlayerCreated, Vector3f a_Speed = Vector3f(), int a_LifetimeTicks = 6000, bool a_CanCombine = true);
	virtual ~cPickup(void) override;

	/** Legacy mutable access for backward compatibility with existing Lua plugins.
	New C++ code must use GetOwnedItem() and new Lua plugins should use GetItemView() or TransferToGrid(). */
	cItem &       GetItem(void)       { return m_Item.UnsafeLegacyMutableAccess(); }  // tolua_export
	const cItem & GetItem(void) const { return m_Item.GetLegacyReadOnly(); }

	/** New conservation-safe plugin API: returns a strictly read-only, non-depositable item view. */
	cItemView GetItemView(void) const { return m_Item.View(); }  // tolua_export

	/** New conservation-safe plugin API: atomically transfers this pickup into a_DstGrid[a_DstSlotNum]
	using the ESBMC-verified TransferPickupClaim kernel, marking and destroying the pickup if emptied. */
	int TransferToGrid(cItemGrid & a_DstGrid, int a_DstSlotNum);  // tolua_export

	/** Direct move-only owned item access for verified TCB transfers (Hopper, Pickup combine). */
	cOwnedItem &       GetOwnedItem(void)       { return m_Item; }
	const cOwnedItem & GetOwnedItem(void) const { return m_Item; }

	virtual void SpawnOn(cClientHandle & a_ClientHandle) override;

	bool CollectedBy(cEntity & a_Dest);  // tolua_export

	virtual void Tick(std::chrono::milliseconds a_Dt, cChunk & a_Chunk) override;

	virtual bool DoTakeDamage(TakeDamageInfo & a_TDI) override;

	virtual bool DoesPreventBlockPlacement(void) const override { return false; }

	/** Returns whether this pickup is allowed to combine with other similar pickups */
	bool CanCombine(void) const { return m_bCanCombine; }  // tolua_export

	/** Sets whether this pickup is allowed to combine with other similar pickups */
	void SetCanCombine(bool a_CanCombine) { m_bCanCombine = a_CanCombine; }  // tolua_export

	/** Returns the number of ticks that this entity has existed */
	int GetAge(void) const { return std::chrono::duration_cast<cTickTime>(m_Timer).count(); }     // tolua_export

	/** Set the number of ticks that this entity has existed */
	void SetAge(int a_Age) { m_Timer = cTickTime(a_Age); }  // tolua_export

	/** Returns the number of ticks that this pickup should live for */
	int GetLifetime(void) const { return std::chrono::duration_cast<cTickTime>(m_Lifetime).count(); }  // tolua_export

	/** Set the number of ticks that this pickup should live for */
	void SetLifetime(int a_Lifetime) { m_Lifetime = cTickTime(a_Lifetime); }  // tolua_export

	/** Returns true if the pickup has already been collected */
	bool IsCollected(void) const { return m_bCollected; }  // tolua_export

	/** Atomically marks this pickup as collected and clears its item payload so no second
	claimant (e.g. another hopper, player, or combining pickup in the same tick) can duplicate it. */
	void MarkCollected(void)
	{
		m_bCollected = true;
		m_Item.ClearAfterLegacyTransfer();
	}

	/** Explicitly burns any remaining item payload (fire, lava, cactus, lifetime despawn, or plugin sink). */
	void BurnPayload(const AString & a_Reason)  // tolua_export
	{
		m_bCollected = true;
		cOwnedItem::Burn(std::move(m_Item), a_Reason.c_str());
	}

	/** Returns true if created by player (i.e. vomiting), used for determining picking-up delay time */
	bool IsPlayerCreated(void) const { return m_bIsPlayerCreated; }  // tolua_export

private:

	/** The number of ticks that the entity has existed / timer between collect and destroy; in msec */
	std::chrono::milliseconds m_Timer;

	cOwnedItem m_Item;

	bool m_bCollected;

	bool m_bIsPlayerCreated;

	bool m_bCanCombine;

	std::chrono::milliseconds m_Lifetime;
};  // tolua_export
