// FlowerPotEntity.h

// Declares the cFlowerPotEntity class representing a single sign in the world





#pragma once

#include "BlockEntity.h"
#include "../Item.h"
#include "../OwnedItem.h"





// tolua_begin
class cFlowerPotEntity :
	public cBlockEntity
{
	// tolua_end

	using Super = cBlockEntity;

public:  // tolua_export

	/** Creates a new flowerpot entity at the specified block coords. a_World may be nullptr */
	cFlowerPotEntity(BLOCKTYPE a_BlockType, NIBBLETYPE a_BlockMeta, Vector3i a_Pos, cWorld * a_World);
	virtual ~cFlowerPotEntity(void) override;


	// tolua_begin

	/** Is a flower in the pot? */
	bool IsItemInPot(void) { return !m_Item.IsEmpty(); }

	/** Get the item in the flower pot (legacy plugin compatibility). */
	cItem GetItem(void) const { return m_Item.GetLegacyReadOnly(); }

	/** Returns a strictly read-only, non-depositable view of the item in the flower pot. */
	cItemView GetItemView(void) const { return m_Item.View(); }

	/** Set the item in the flower pot (legacy plugin compatibility). */
	void SetItem(const cItem & a_Item)
	{
		m_Item.ClearAfterLegacyTransfer();
		m_Item = cOwnedItem::AdoptFromLegacyCopy(a_Item);
	}

	// tolua_end

	// cBlockEntity overrides:
	virtual cItems ConvertToPickups() const override;
	virtual bool HasStoredItemsToDrop(void) const override { return true; }
	virtual cItems DrainToPickups(void) override;
	virtual void CopyFrom(const cBlockEntity & a_Src) override;
	virtual bool UsedBy(cPlayer * a_Player) override;
	virtual void SendTo(cClientHandle & a_Client) override;

	static bool IsFlower(short m_ItemType, short m_ItemData);

private:

	cOwnedItem m_Item;
} ;  // tolua_export
