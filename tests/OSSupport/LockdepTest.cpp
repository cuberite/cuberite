
// LockdepTest.cpp

// Verifies the opt-in runtime lock-order cycle detector (CUBERITE_ENABLE_LOCKDEP) in cCriticalSection.

#include "Globals.h"
#include "OSSupport/CriticalSection.h"
#include "../TestHelpers.h"

#include <atomic>
#include <memory>
#include <thread>





namespace
{

std::atomic<int> g_ViolationCount{ 0 };

void OnLockdepViolation(const cCriticalSection *, const cCriticalSection *)
{
	g_ViolationCount.fetch_add(1, std::memory_order_relaxed);
}

}  // namespace





static void TestConsistentOrder(void)
{
	Lockdep::ResetGraph();
	g_ViolationCount.store(0);

	cCriticalSection A;
	cCriticalSection B;
	cCriticalSection C;

	// Consistent order A -> B -> C across two threads must report zero violations:
	auto Worker = [&]()
	{
		for (int i = 0; i < 16; ++i)
		{
			cCSLock LockA(A);
			cCSLock LockB(B);
			cCSLock LockC(C);
		}
	};
	std::thread T1(Worker);
	std::thread T2(Worker);
	T1.join();
	T2.join();

	TEST_EQUAL(g_ViolationCount.load(), 0);
}





static void TestRecursiveReacquireAllowed(void)
{
	Lockdep::ResetGraph();
	g_ViolationCount.store(0);

	cCriticalSection A;
	cCriticalSection B;

	{
		cCSLock LockA1(A);
		cCSLock LockB(B);
		// Re-acquiring already-held recursive mutex A is valid and must NOT report a cycle:
		cCSLock LockA2(A);
	}

	TEST_EQUAL(g_ViolationCount.load(), 0);
}





static void TestDirectABBAInversionDetected(void)
{
	Lockdep::ResetGraph();
	g_ViolationCount.store(0);

	cCriticalSection A;
	cCriticalSection B;

	{
		cCSLock LockA(A);
		cCSLock LockB(B);
	}
	TEST_EQUAL(g_ViolationCount.load(), 0);

	{
		cCSLock LockB(B);
		cCSLock LockA(A);
	}
	TEST_EQUAL(g_ViolationCount.load(), 1);
}





static void TestTransitive3CycleDetected(void)
{
	Lockdep::ResetGraph();
	g_ViolationCount.store(0);

	cCriticalSection A;
	cCriticalSection B;
	cCriticalSection C;

	{
		cCSLock LockA(A);
		cCSLock LockB(B);
	}
	{
		cCSLock LockB(B);
		cCSLock LockC(C);
	}
	TEST_EQUAL(g_ViolationCount.load(), 0);

	{
		cCSLock LockC(C);
		cCSLock LockA(A);
	}
	TEST_EQUAL(g_ViolationCount.load(), 1);
}





static void TestDestructionClearsStaleEdges(void)
{
	Lockdep::ResetGraph();
	g_ViolationCount.store(0);

	auto B = std::make_unique<cCriticalSection>();
	{
		cCriticalSection A;
		cCSLock LockA(A);
		cCSLock LockB(*B);
	}
	// Destroy B and reallocate a fresh mutex; reversing order with a fresh mutex must NOT report a false positive:
	B.reset();
	auto B2 = std::make_unique<cCriticalSection>();
	cCriticalSection A2;
	{
		cCSLock LockB2(*B2);
		cCSLock LockA2(A2);
	}
	TEST_EQUAL(g_ViolationCount.load(), 0);
}





IMPLEMENT_TEST_MAIN("LockdepTest",
	Lockdep::SetViolationCallback(&OnLockdepViolation);
	TestConsistentOrder();
	TestRecursiveReacquireAllowed();
	TestDirectABBAInversionDetected();
	TestTransitive3CycleDetected();
	TestDestructionClearsStaleEdges();
	Lockdep::SetViolationCallback(nullptr);
)
