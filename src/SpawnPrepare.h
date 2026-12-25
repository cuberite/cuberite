
#pragma once

#include "ChunkDef.h"
#include "OSSupport/CriticalSection.h"

class cWorld;



/** Generates and lights the spawn area of the world. Runs as a separate thread. */
class cSpawnPrepare:
	public std::enable_shared_from_this<cSpawnPrepare>
{
	/** Private tag allows public constructors that can only be used with private access. */
	struct sMakeSharedTag {};
public:

	cSpawnPrepare(cWorld & a_World, int a_SpawnChunkX, int a_SpawnChunkZ, int a_PrepareDistance, int a_FirstIdx, sMakeSharedTag);

	static void PrepareChunks(cWorld & a_World, int a_SpawnChunkX, int a_SpawnChunkZ, int a_PrepareDistance);

	static void PrepareChunks(cWorld & a_World, cChunkCoords a_SpawnChunk, int a_PrepareDistance)
	{
		PrepareChunks(a_World, a_SpawnChunk.m_ChunkX, a_SpawnChunk.m_ChunkZ, a_PrepareDistance);
	}

protected:
	cWorld & m_World;
	int m_SpawnChunkX;
	int m_SpawnChunkZ;
	int m_PrepareDistance;

	/** Protects m_NextIdx, m_LastReportTime, and m_LastReportChunkCount across main and lighting threads. */
	cCriticalSection m_CS;

	/** The index of the next chunk to be queued in the lighting thread. */
	int m_NextIdx TSA_GUARDED_BY(m_CS);

	/** The maximum index of the prepared chunks. Queueing stops when m_NextIdx reaches this number. */
	int m_MaxIdx;

	/** Total number of chunks already finished preparing. Preparation finishes when this number reaches m_MaxIdx. */
	std::atomic<int> m_NumPrepared;

	/** Event used to signal that the preparation is finished. */
	cEvent m_EvtFinished;

	/** The timestamp of the last progress report emitted. */
	std::chrono::steady_clock::time_point m_LastReportTime TSA_GUARDED_BY(m_CS);

	/** Number of chunks prepared when the last progress report was emitted. */
	int m_LastReportChunkCount TSA_GUARDED_BY(m_CS);

	void PreparedChunkCallback(int a_ChunkX, int a_ChunkZ);

	/** Decodes the index into chunk coords. Provides the specific chunk ordering. */
	void DecodeChunkCoords(int a_Idx, int & a_ChunkX, int & a_ChunkZ);

	friend class cSpawnPrepareCallback;

};

