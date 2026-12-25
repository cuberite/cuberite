
#include "Globals.h"  // NOTE: MSVC stupidness requires this to be the same across all modules
#include "CriticalSection.h"

#ifdef CUBERITE_ENABLE_LOCKDEP
	#include <cstdlib>
	#include <unordered_map>
	#include <unordered_set>
	#include <vector>
#endif





#ifdef CUBERITE_ENABLE_LOCKDEP

namespace
{

struct sHeldLockStack
{
	static constexpr size_t MaxDepth = 64;
	const cCriticalSection * Items[MaxDepth];
	size_t Count;
};

thread_local sHeldLockStack t_HeldLocks = { {}, 0 };

struct sLockdepGraph
{
	std::mutex m_Mutex;
	std::unordered_map<const cCriticalSection *, std::unordered_set<const cCriticalSection *>> m_Edges;
	Lockdep::ViolationCallback m_Callback = nullptr;

	bool HasPathLocked(const cCriticalSection * a_From, const cCriticalSection * a_To) const
	{
		if (a_From == a_To)
		{
			return true;
		}
		std::unordered_set<const cCriticalSection *> Visited;
		std::vector<const cCriticalSection *> Queue;
		Queue.push_back(a_From);
		Visited.insert(a_From);
		for (size_t i = 0; i < Queue.size(); ++i)
		{
			const auto It = m_Edges.find(Queue[i]);
			if (It == m_Edges.end())
			{
				continue;
			}
			for (const cCriticalSection * Next : It->second)
			{
				if (Next == a_To)
				{
					return true;
				}
				if (Visited.insert(Next).second)
				{
					Queue.push_back(Next);
				}
			}
		}
		return false;
	}
};

sLockdepGraph & GetLockdepGraph(void)
{
	// Intentionally leaked so static cCriticalSection destructors never race with graph teardown:
	static auto * Graph = new sLockdepGraph();
	return *Graph;
}





bool IsHeldOnCurrentThread(const cCriticalSection * a_CS)
{
	for (size_t i = 0; i < t_HeldLocks.Count; ++i)
	{
		if (t_HeldLocks.Items[i] == a_CS)
		{
			return true;
		}
	}
	return false;
}





void LockdepBeforeAcquire(const cCriticalSection * a_CS)
{
	if ((t_HeldLocks.Count == 0) || IsHeldOnCurrentThread(a_CS))
	{
		return;
	}

	auto & Graph = GetLockdepGraph();
	const cCriticalSection * ViolatingHeld = nullptr;
	Lockdep::ViolationCallback Callback = nullptr;
	{
		std::lock_guard<std::mutex> Guard(Graph.m_Mutex);
		for (size_t i = 0; i < t_HeldLocks.Count; ++i)
		{
			const cCriticalSection * Held = t_HeldLocks.Items[i];
			if (Graph.HasPathLocked(a_CS, Held))
			{
				ViolatingHeld = Held;
				Callback = Graph.m_Callback;
				break;
			}
			Graph.m_Edges[Held].insert(a_CS);
		}
	}

	if (ViolatingHeld != nullptr)
	{
		if (Callback != nullptr)
		{
			Callback(ViolatingHeld, a_CS);
		}
		else
		{
			LOGERROR(
				"Lockdep: lock-order cycle detected (holding CS %p while acquiring CS %p)",
				static_cast<const void *>(ViolatingHeld),
				static_cast<const void *>(a_CS)
			);
			std::abort();
		}
	}
}





void LockdepAfterAcquire(const cCriticalSection * a_CS)
{
	if (!IsHeldOnCurrentThread(a_CS) && (t_HeldLocks.Count < sHeldLockStack::MaxDepth))
	{
		t_HeldLocks.Items[t_HeldLocks.Count++] = a_CS;
	}
}





void LockdepOnFinalRelease(const cCriticalSection * a_CS)
{
	for (size_t i = t_HeldLocks.Count; i > 0; --i)
	{
		if (t_HeldLocks.Items[i - 1] == a_CS)
		{
			for (size_t j = i; j < t_HeldLocks.Count; ++j)
			{
				t_HeldLocks.Items[j - 1] = t_HeldLocks.Items[j];
			}
			--t_HeldLocks.Count;
			return;
		}
	}
}





void LockdepOnDestroy(const cCriticalSection * a_CS)
{
	auto & Graph = GetLockdepGraph();
	std::lock_guard<std::mutex> Guard(Graph.m_Mutex);
	Graph.m_Edges.erase(a_CS);
	for (auto & Entry : Graph.m_Edges)
	{
		Entry.second.erase(a_CS);
	}
}

}  // namespace





void Lockdep::SetViolationCallback(ViolationCallback a_Callback)
{
	auto & Graph = GetLockdepGraph();
	std::lock_guard<std::mutex> Guard(Graph.m_Mutex);
	Graph.m_Callback = a_Callback;
}





void Lockdep::ResetGraph(void)
{
	auto & Graph = GetLockdepGraph();
	std::lock_guard<std::mutex> Guard(Graph.m_Mutex);
	Graph.m_Edges.clear();
}

#endif  // CUBERITE_ENABLE_LOCKDEP





////////////////////////////////////////////////////////////////////////////////
// cCriticalSection:

cCriticalSection::cCriticalSection():
	m_RecursionCount(0)
{
}





cCriticalSection::~cCriticalSection()
{
#ifdef CUBERITE_ENABLE_LOCKDEP
	LockdepOnDestroy(this);
#endif
}





void cCriticalSection::Lock()
{
#ifdef CUBERITE_ENABLE_LOCKDEP
	LockdepBeforeAcquire(this);
#endif

	m_Mutex.lock();

	// m_Mutex already serializes writers; relaxed store and load avoids LOCK XADD overhead on every lock:
	m_OwningThreadID.store(std::this_thread::get_id(), std::memory_order_relaxed);
	m_RecursionCount.store(m_RecursionCount.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);

#ifdef CUBERITE_ENABLE_LOCKDEP
	LockdepAfterAcquire(this);
#endif
}





void cCriticalSection::Unlock()
{
	ASSERT(IsLockedByCurrentThread());
	const int PrevCount = m_RecursionCount.load(std::memory_order_relaxed);
	m_RecursionCount.store(PrevCount - 1, std::memory_order_relaxed);
#ifdef CUBERITE_ENABLE_LOCKDEP
	if (PrevCount == 1)
	{
		LockdepOnFinalRelease(this);
	}
#endif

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




