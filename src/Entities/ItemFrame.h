
#pragma once

#include "HangingEntity.h"
#include "../OwnedItem.h"





// tolua_begin
class cItemFrame :
	public cHangingEntity
{
	// tolua_end

	using Super = cHangingEntity;

public:  // tolua_export

	CLASS_PROTODEF(cItemFrame)

	cItemFrame(eBlockFace a_BlockFace, Vector3d a_Pos);
	virtual ~cItemFrame(void) override;

	// tolua_begin

	/** Returns the item in the frame */
	const cItem & GetItem(void) const { return m_Item.GetLegacyReadOnly(); }

	/** Returns a strictly read-only, non-depositable view of the item in the frame. */
	cItemView GetItemView(void) const { return m_Item.View(); }

	/** Set the item in the frame (legacy plugin compatibility). */
	void SetItem(cItem & a_Item)
	{
		m_Item.ClearAfterLegacyTransfer();
		m_Item = cOwnedItem::AdoptFromLegacyCopy(a_Item);
	}

	/** Returns the rotation from the item in the frame */
	Byte GetItemRotation(void) const { return m_ItemRotation; }

	/** Set the rotation from the item in the frame */
	void SetItemRotation(Byte a_ItemRotation) { m_ItemRotation = a_ItemRotation; }

	// tolua_end

private:

	virtual bool DoTakeDamage(TakeDamageInfo & a_TDI) override;
	virtual void GetDrops(cItems & a_Items, cEntity * a_Killer) override;
	virtual void OnRightClicked(cPlayer & a_Player) override;
	virtual void SpawnOn(cClientHandle & a_ClientHandle) override;

	cOwnedItem m_Item;
	Byte m_ItemRotation;

};  // tolua_export
