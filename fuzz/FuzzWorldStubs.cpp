// FuzzWorldStubs.cpp
//
// Minimal stubs for cBlockHandler / cBlockEntity / cBoundingBox so cBlockArea,
// cChunkDesc, and cSchematicFileSerializer can be fuzzed without pulling in the full server.

#include "Globals.h"
#include "BlockInfo.h"
#include "Blocks/BlockHandler.h"
#include "BlockEntities/BlockEntity.h"


cBoundingBox::cBoundingBox(double, double, double, double, double, double) {}

cBoundingBox cBlockHandler::GetPlacementCollisionBox(
	BLOCKTYPE, BLOCKTYPE, BLOCKTYPE, BLOCKTYPE, BLOCKTYPE, BLOCKTYPE
) const
{
	return cBoundingBox(0, 0, 0, 0, 0, 0);
}

void cBlockHandler::OnUpdate(cChunkInterface &, cWorldInterface &, cBlockPluginInterface &, cChunk &, Vector3i) const {}
void cBlockHandler::OnNeighborChanged(cChunkInterface &, Vector3i, eBlockFace) const {}
void cBlockHandler::NeighborChanged(cChunkInterface &, Vector3i, eBlockFace) {}
cItems cBlockHandler::ConvertToPickups(NIBBLETYPE, const cItem *) const { return cItems(); }
bool cBlockHandler::CanBeAt(const cChunk &, Vector3i, NIBBLETYPE) const { return true; }
bool cBlockHandler::IsUseable() const { return false; }
bool cBlockHandler::DoesIgnoreBuildCollision(const cWorld &, const cItem &, Vector3i, NIBBLETYPE, eBlockFace, bool) const
{
	return m_BlockType == E_BLOCK_AIR;
}
void cBlockHandler::Check(cChunkInterface &, cBlockPluginInterface &, Vector3i, cChunk &) const {}
ColourID cBlockHandler::GetMapBaseColourID(NIBBLETYPE) const { return 0; }
bool cBlockHandler::IsInsideBlock(Vector3d, NIBBLETYPE) const { return true; }

const cBlockHandler & cBlockHandler::For(BLOCKTYPE)
{
	static cBlockHandler Handler(E_BLOCK_AIR);
	return Handler;
}

bool cBlockEntity::IsBlockEntityBlockType(BLOCKTYPE a_BlockType)
{
	switch (a_BlockType)
	{
		case E_BLOCK_BEACON:
		case E_BLOCK_BED:
		case E_BLOCK_BREWING_STAND:
		case E_BLOCK_CHEST:
		case E_BLOCK_COMMAND_BLOCK:
		case E_BLOCK_DISPENSER:
		case E_BLOCK_DROPPER:
		case E_BLOCK_ENDER_CHEST:
		case E_BLOCK_FLOWER_POT:
		case E_BLOCK_FURNACE:
		case E_BLOCK_HEAD:
		case E_BLOCK_HOPPER:
		case E_BLOCK_JUKEBOX:
		case E_BLOCK_LIT_FURNACE:
		case E_BLOCK_MOB_SPAWNER:
		case E_BLOCK_NOTE_BLOCK:
		case E_BLOCK_SIGN_POST:
		case E_BLOCK_TRAPPED_CHEST:
		case E_BLOCK_WALLSIGN:
			return true;
		default:
			return false;
	}
}
namespace
{
class cFuzzBlockEntity final : public cBlockEntity
{
public:
	cFuzzBlockEntity(BLOCKTYPE a_BlockType, NIBBLETYPE a_BlockMeta, Vector3i a_Pos, cWorld * a_World) :
		cBlockEntity(a_BlockType, a_BlockMeta, a_Pos, a_World)
	{
	}

	virtual void SendTo(cClientHandle &) override {}
	virtual bool UsedBy(cPlayer *) override { return false; }
};
}  // namespace

cBlockEntity::cBlockEntity(const BLOCKTYPE a_BlockType, const NIBBLETYPE a_BlockMeta, const Vector3i a_Pos, cWorld * const a_World) :
	m_Pos(a_Pos),
	m_RelX(a_Pos.x - cChunkDef::Width * FAST_FLOOR_DIV(a_Pos.x, cChunkDef::Width)),
	m_RelZ(a_Pos.z - cChunkDef::Width * FAST_FLOOR_DIV(a_Pos.z, cChunkDef::Width)),
	m_BlockType(a_BlockType),
	m_BlockMeta(a_BlockMeta),
	m_World(a_World)
{
}

cItems cBlockEntity::ConvertToPickups() const { return {}; }
cItems cBlockEntity::DrainToPickups(void) { return ConvertToPickups(); }
void cBlockEntity::CopyFrom(const cBlockEntity &) {}
void cBlockEntity::Destroy() {}
void cBlockEntity::OnAddToWorld(cWorld &, cChunk &) {}
void cBlockEntity::OnRemoveFromWorld() {}
bool cBlockEntity::Tick(std::chrono::milliseconds, cChunk &) { return false; }

void cBlockEntity::SetPos(Vector3i a_NewPos)
{
	m_Pos = a_NewPos;
	m_RelX = a_NewPos.x - cChunkDef::Width * FAST_FLOOR_DIV(a_NewPos.x, cChunkDef::Width);
	m_RelZ = a_NewPos.z - cChunkDef::Width * FAST_FLOOR_DIV(a_NewPos.z, cChunkDef::Width);
}

OwnedBlockEntity cBlockEntity::Clone(Vector3i a_Pos)
{
	return CreateByBlockType(m_BlockType, m_BlockMeta, a_Pos, m_World);
}

OwnedBlockEntity cBlockEntity::CreateByBlockType(BLOCKTYPE a_BlockType, NIBBLETYPE a_BlockMeta, Vector3i a_Pos, cWorld * a_World)
{
	if (!IsBlockEntityBlockType(a_BlockType))
	{
		return nullptr;
	}
	return std::make_unique<cFuzzBlockEntity>(a_BlockType, a_BlockMeta, a_Pos, a_World);
}
