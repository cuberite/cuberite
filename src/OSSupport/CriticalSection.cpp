
#include "Globals.h"  // NOTE: MSVC stupidness requires this to be the same across all modules
#include "CriticalSection.h"





////////////////////////////////////////////////////////////////////////////////
// cCriticalSection:

cCriticalSection::cCriticalSection():
	m_RecursionCount(0)
{
}





void cCriticalSection::Lock()
{
	m_Mutex.lock();

	// m_Mutex already serializes writers; relaxed store and load avoids LOCK XADD overhead on every lock:
	m_OwningThreadID.store(std::this_thread::get_id(), std::memory_order_relaxed);
	m_RecursionCount.store(m_RecursionCount.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
}





void cCriticalSection::Unlock()
{
	ASSERT(IsLockedByCurrentThread());
	m_RecursionCount.store(m_RecursionCount.load(std::memory_order_relaxed) - 1, std::memory_order_relaxed);

	m_Mutex.unlock();
}





bool cCriticalSection::IsLocked(void)
{
	return (m_RecursionCount.load(std::memory_order_relaxed) > 0);
}





bool cCriticalSection::IsLockedByCurrentThread(void)
{
	return ((m_RecursionCount.load(std::memory_order_relaxed) > 0) && (m_OwningThreadID.load(std::memory_order_relaxed) == std::this_thread::get_id()));
}





////////////////////////////////////////////////////////////////////////////////
// cCSLock

cCSLock::cCSLock(cCriticalSection * a_CS)
	: m_CS(a_CS)
	, m_IsLocked(false)
{
	Lock();
}





cCSLock::cCSLock(cCriticalSection & a_CS)
	: m_CS(&a_CS)
	, m_IsLocked(false)
{
	Lock();
}





cCSLock::~cCSLock()
{
	if (!m_IsLocked)
	{
		return;
	}
	Unlock();
}





void cCSLock::Lock(void)
{
	ASSERT(!m_IsLocked);
	m_IsLocked = true;
	m_CS->Lock();
}





void cCSLock::Unlock(void)
{
	ASSERT(m_IsLocked);
	m_IsLocked = false;
	m_CS->Unlock();
}




