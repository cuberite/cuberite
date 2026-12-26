
// ChunkStay.h

/* Declares the cChunkStay class representing a base for classes that want to wait for certain chunks to load,
then do some action on them. While the object is enabled, the chunks contained within are locked and will
not unload
*/





#pragma once

#include "ChunkDef.h"
#include <condition_variable>
#include <mutex>



// fwd
class cChunkMap;





/** Makes chunks stay loaded until this object is cleared or destroyed
Works by setting internal flags in the cChunk that it should not be unloaded.
To optimize for speed, cChunkStay has an Enabled flag, it will "stay" the chunks only when enabled
and it will refuse chunk-list manipulations when enabled.
The object itself is not made thread-safe, it's supposed to be used from a single thread only.
This class is abstract, the descendants are expected to provide the OnChunkAvailable() and
the OnAllChunksAvailable() callback implementations. Note that those are called from the contexts of
different threads' - the caller, the Loader or the Generator thread.
*/
class cChunkStay
{
public:
	cChunkStay(void);

	/** Deletes the object. Note that this calls Clear(), which means that the ChunkStay needs to be disabled. */
	virtual ~cChunkStay();

	/** Clears all the chunks that have been added.
	To be used only while the ChunkStay object is not enabled. */
	void Clear(void);

	/** Adds a chunk to be locked from unloading.
	To be used only while the ChunkStay object is not enabled. */
	void Add(int a_ChunkX, int a_ChunkZ);

	/** Releases the chunk so that it's no longer locked from unloading.
	To be used only while the ChunkStay object is not enabled. */
	void Remove(int a_ChunkX, int a_ChunkZ);

	/** Enables the ChunkStay on the specified chunkmap, causing it to load and generate chunks.
	All the contained chunks are queued for loading / generating. */
	void Enable (cChunkMap & a_ChunkMap);

	/** Disables the ChunkStay, the chunks are released and the ChunkStay object can be edited with Add() and Remove() again */
	virtual void Disable(void);

	/** Returns all the chunks that should be kept */
	const cChunkCoordsVector & GetChunks(void) const { return m_Chunks; }

	/** Called when a specific chunk become available. */
	virtual void OnChunkAvailable(int a_ChunkX, int a_ChunkZ) = 0;

	/** Called once all of the contained chunks are available.
	If returns true, the ChunkStay is automatically disabled by the ChunkMap; if it returns false, the ChunkStay is kept. */
	virtual bool OnAllChunksAvailable(void) = 0;

	/** Called by the ChunkMap when the ChunkStay is disabled. The object may choose to delete itself. */
	virtual void OnDisabled(void) = 0;

protected:

	friend class cChunkMap;

	enum class eChunkAvailResult
	{
		NotMine,
		Available,
		AllAvailable,
	};


	/** The chunkmap where the object is enabled.
	Valid only after call to Enable() and before Disable(). Guarded by m_LifeMutex. */
	cChunkMap * m_ChunkMap;

	/** The list of chunks to lock from unloading. */
	cChunkCoordsVector m_Chunks;

	/** The chunks that still need loading (guarded by m_ChunkMap->m_CSChunks while enabled). */
	cChunkCoordsVector m_OutstandingChunks;

	/** Leaf mutex and condition variable synchronizing in-flight external callbacks against OnAllChunksAvailable() and Disable() or OnDisabled(). */
	std::mutex m_LifeMutex;
	std::condition_variable m_LifeCV;
	size_t m_ActiveCallbacks;
	size_t m_ActiveChunkCallbacks;


	/** Records that a chunk has become available under m_CSChunks without invoking any virtual callbacks.
	Returns NotMine if the chunk is not awaited, Available if more chunks remain, or AllAvailable if this was the last chunk. */
	eChunkAvailResult MarkChunkAvailable(int a_ChunkX, int a_ChunkZ);

	/** Atomically clears and returns m_ChunkMap under m_LifeMutex. */
	cChunkMap * DetachChunkMap(void);

	/** Pins this cChunkStay against OnDisabled() or destruction and records an active OnChunkAvailable() phase. */
	void BeginCallback(void);

	/** Marks the caller's OnChunkAvailable() phase complete while keeping the overall callback pin held. */
	void EndChunkCallback(void);

	/** Blocks until all concurrent OnChunkAvailable() calls have finished before invoking OnAllChunksAvailable(). */
	void WaitForChunkCallbacks(void);

	/** Releases a callback pin acquired via BeginCallback(). */
	void EndCallback(void);

	/** Releases the caller's own callback pin and waits until all other concurrent callbacks have finished. */
	void EndCallbackAndWaitForOthers(void);

	/** Blocks until all in-flight callbacks have completed before invoking OnDisabled(). */
	void WaitForActiveCallbacks(void);
} ;





