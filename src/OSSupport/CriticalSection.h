
#pragma once

#if defined(__clang__) && (!defined(SWIG))
	#define TSA_ATTRIBUTE(x) __attribute__((x))
#else
	#define TSA_ATTRIBUTE(x)
#endif

#define TSA_CAPABILITY(x)             TSA_ATTRIBUTE(capability(x))
#define TSA_SCOPED_CAPABILITY         TSA_ATTRIBUTE(scoped_lockable)
#define TSA_GUARDED_BY(x)             TSA_ATTRIBUTE(guarded_by(x))
#define TSA_PT_GUARDED_BY(x)          TSA_ATTRIBUTE(pt_guarded_by(x))
#define TSA_REQUIRES(...)             TSA_ATTRIBUTE(requires_capability(__VA_ARGS__))
#define TSA_ACQUIRE(...)              TSA_ATTRIBUTE(acquire_capability(__VA_ARGS__))
#define TSA_RELEASE(...)              TSA_ATTRIBUTE(release_capability(__VA_ARGS__))
#define TSA_EXCLUDES(...)             TSA_ATTRIBUTE(locks_excluded(__VA_ARGS__))
#define TSA_ACQUIRED_BEFORE(...)      TSA_ATTRIBUTE(acquired_before(__VA_ARGS__))
#define TSA_ACQUIRED_AFTER(...)       TSA_ATTRIBUTE(acquired_after(__VA_ARGS__))
#define TSA_NO_THREAD_SAFETY_ANALYSIS TSA_ATTRIBUTE(no_thread_safety_analysis)





class TSA_CAPABILITY("mutex") cCriticalSection
{
	friend class cDeadlockDetect;  // Allow the DeadlockDetect to read the internals, so that it may output some statistics

public:
	void Lock(void) TSA_ACQUIRE();
	void Unlock(void) TSA_RELEASE();

	cCriticalSection(void);
	~cCriticalSection(void);

	/** Returns true if the CS is currently locked.
	Note that since it relies on the m_RecursionCount value, it is inherently thread-unsafe, prone to false positives.
	Also, due to multithreading, the state can change between this when function is evaluated and the returned value is used.
	To be used in ASSERT(IsLocked()) only. */
	bool IsLocked(void);

	/** Returns true if the CS is currently locked by the thread calling this function.
	Note that since it relies on the m_RecursionCount value, it is inherently thread-unsafe, prone to false positives.
	Also, due to multithreading, the state can change between this when function is evaluated and the returned value is used.
	To be used in ASSERT(IsLockedByCurrentThread()) only. */
	bool IsLockedByCurrentThread(void);

private:

	/** Number of times that this CS is currently locked (levels of recursion). Zero if not locked.
	Atomic with relaxed ordering so DeadlockDetect and IsLocked() can inspect it without data races. */
	std::atomic<int> m_RecursionCount;

	/** ID of the thread that is currently holding the CS.
	Atomic with relaxed ordering so DeadlockDetect and IsLockedByCurrentThread() can inspect it without data races. */
	std::atomic<std::thread::id> m_OwningThreadID;

	std::recursive_mutex m_Mutex;
};




/** RAII for cCriticalSection - locks the CS on creation, unlocks on destruction */
class TSA_SCOPED_CAPABILITY cCSLock
{
	cCriticalSection * m_CS;

	// Unlike a cCriticalSection, this object should be used from a single thread, therefore access to m_IsLocked is not threadsafe
	// In Windows, it is an error to call cCriticalSection::Unlock() multiple times if the lock is not held,
	// therefore we need to check this value whether we are locked or not.
	bool m_IsLocked;

public:
	cCSLock(cCriticalSection * a_CS) TSA_ACQUIRE(a_CS);
	cCSLock(cCriticalSection & a_CS) TSA_ACQUIRE(a_CS);
	~cCSLock() TSA_RELEASE();

	// Temporarily unlock or re-lock:
	void Lock(void) TSA_ACQUIRE();
	void Unlock(void) TSA_RELEASE();

private:
	DISALLOW_COPY_AND_ASSIGN(cCSLock);
} ;




#ifdef CUBERITE_ENABLE_LOCKDEP
namespace Lockdep
{
	using ViolationCallback = void (*)(const cCriticalSection * a_Held, const cCriticalSection * a_Acquiring);

	/** Installs a custom callback invoked when a lock-order cycle is detected (nullptr restores default abort). */
	void SetViolationCallback(ViolationCallback a_Callback);

	/** Clears all recorded lock-order edges (intended for unit tests). */
	void ResetGraph(void);
}
#endif
