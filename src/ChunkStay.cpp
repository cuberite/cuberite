
// ChunkStay.cpp

// Implements the cChunkStay class representing a base for classes that keep chunks loaded

#include "Globals.h"
#include "ChunkStay.h"
#include "ChunkMap.h"





cChunkStay::cChunkStay(void) :
	m_ChunkMap(nullptr),
	m_ActiveCallbacks(0),
	m_ActiveChunkCallbacks(0)
{
}





cChunkStay::~cChunkStay()
{
	Clear();
}





void cChunkStay::Clear(void)
{
	ASSERT(m_ChunkMap == nullptr);
	m_Chunks.clear();
}





void cChunkStay::Add(int a_ChunkX, int a_ChunkZ)
{
	ASSERT(m_ChunkMap == nullptr);

	for (cChunkCoordsVector::const_iterator itr = m_Chunks.begin(); itr != m_Chunks.end(); ++itr)
	{
		if ((itr->m_ChunkX == a_ChunkX) && (itr->m_ChunkZ == a_ChunkZ))
		{
			// Already present
			return;
		}
	}  // for itr - Chunks[]
	m_Chunks.emplace_back(a_ChunkX, a_ChunkZ);
}





void cChunkStay::Remove(int a_ChunkX, int a_ChunkZ)
{
	ASSERT(m_ChunkMap == nullptr);

	for (cChunkCoordsVector::iterator itr = m_Chunks.begin(); itr != m_Chunks.end(); ++itr)
	{
		if ((itr->m_ChunkX == a_ChunkX) && (itr->m_ChunkZ == a_ChunkZ))
		{
			// Found, un-"stay"
			m_Chunks.erase(itr);
			return;
		}
	}  // for itr - m_Chunks[]
}





void cChunkStay::Enable(cChunkMap & a_ChunkMap)
{
	{
		std::lock_guard<std::mutex> Lock(m_LifeMutex);
		ASSERT(m_ChunkMap == nullptr);
		m_OutstandingChunks = m_Chunks;
		m_ChunkMap = &a_ChunkMap;
	}
	a_ChunkMap.AddChunkStay(*this);
}





void cChunkStay::Disable(void)
{
	cChunkMap * ChunkMap = DetachChunkMap();
	if (ChunkMap != nullptr)
	{
		ChunkMap->DelChunkStay(*this);
	}
}





cChunkMap * cChunkStay::DetachChunkMap(void)
{
	std::lock_guard<std::mutex> Lock(m_LifeMutex);
	cChunkMap * ChunkMap = m_ChunkMap;
	m_ChunkMap = nullptr;
	return ChunkMap;
}





void cChunkStay::BeginCallback(void)
{
	std::lock_guard<std::mutex> Lock(m_LifeMutex);
	++m_ActiveCallbacks;
	++m_ActiveChunkCallbacks;
}





void cChunkStay::EndChunkCallback(void)
{
	std::unique_lock<std::mutex> Lock(m_LifeMutex);
	ASSERT(m_ActiveChunkCallbacks > 0);
	--m_ActiveChunkCallbacks;
	if (m_ActiveChunkCallbacks == 0)
	{
		Lock.unlock();
		m_LifeCV.notify_all();
	}
}





void cChunkStay::WaitForChunkCallbacks(void)
{
	std::unique_lock<std::mutex> Lock(m_LifeMutex);
	m_LifeCV.wait(Lock, [this](void) { return (m_ActiveChunkCallbacks == 0); });
}





void cChunkStay::EndCallback(void)
{
	std::unique_lock<std::mutex> Lock(m_LifeMutex);
	ASSERT(m_ActiveCallbacks > 0);
	--m_ActiveCallbacks;
	if (m_ActiveCallbacks == 0)
	{
		Lock.unlock();
		m_LifeCV.notify_all();
	}
}





void cChunkStay::EndCallbackAndWaitForOthers(void)
{
	std::unique_lock<std::mutex> Lock(m_LifeMutex);
	ASSERT(m_ActiveCallbacks > 0);
	--m_ActiveCallbacks;
	if (m_ActiveCallbacks == 0)
	{
		Lock.unlock();
		m_LifeCV.notify_all();
		return;
	}
	m_LifeCV.wait(Lock, [this](void) { return (m_ActiveCallbacks == 0); });
}





void cChunkStay::WaitForActiveCallbacks(void)
{
	std::unique_lock<std::mutex> Lock(m_LifeMutex);
	m_LifeCV.wait(Lock, [this](void) { return (m_ActiveCallbacks == 0); });
}





cChunkStay::eChunkAvailResult cChunkStay::MarkChunkAvailable(int a_ChunkX, int a_ChunkZ)
{
	// Check if this is a chunk that we want:
	bool IsMine = false;
	for (cChunkCoordsVector::iterator itr = m_OutstandingChunks.begin(), end = m_OutstandingChunks.end(); itr != end; ++itr)
	{
		if ((itr->m_ChunkX == a_ChunkX) && (itr->m_ChunkZ == a_ChunkZ))
		{
			m_OutstandingChunks.erase(itr);
			IsMine = true;
			break;
		}
	}  // for itr - m_OutstandingChunks[]
	if (!IsMine)
	{
		return eChunkAvailResult::NotMine;
	}

	return m_OutstandingChunks.empty() ? eChunkAvailResult::AllAvailable : eChunkAvailResult::Available;
}




