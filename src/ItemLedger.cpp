
// ItemLedger.cpp

// Implements the opt-in runtime survival item conservation ledger (CUBERITE_ENABLE_ITEM_LEDGER).

#include "Globals.h"
#include "ItemLedger.h"

#ifdef CUBERITE_ENABLE_ITEM_LEDGER

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <vector>





namespace ItemLedger
{
	namespace
	{
		struct TransactionFrame
		{
			const char * OpName;
			bool RequireExactConservation;
			std::map<ItemKey, int64_t> Deltas;
		};

		std::mutex g_LedgerMutex;
		std::map<ItemKey, int64_t> g_GlobalBalances;
		std::atomic<ViolationCallback> g_ViolationCallback{ nullptr };

		thread_local std::vector<TransactionFrame> g_TxStack;
	}  // namespace





	void ReportViolation(eViolationKind a_Kind, const char * a_OpName, const ItemKey & a_Key, int64_t a_Delta)
	{
		auto Callback = g_ViolationCallback.load(std::memory_order_acquire);
		if (Callback != nullptr)
		{
			Callback(a_Kind, a_OpName, a_Key, a_Delta);
			return;
		}
		std::fprintf(
			stderr,
			"ITEM_LEDGER VIOLATION (kind=%d) in %s for item (%d:%d): delta=%lld\n",
			static_cast<int>(a_Kind),
			(a_OpName != nullptr) ? a_OpName : "<unknown>",
			a_Key.ItemType,
			a_Key.ItemDamage,
			static_cast<long long>(a_Delta)
		);
		std::abort();
	}





	void SetViolationCallback(ViolationCallback a_Callback)
	{
		g_ViolationCallback.store(a_Callback, std::memory_order_release);
	}





	void Reset(void)
	{
		std::lock_guard<std::mutex> Lock(g_LedgerMutex);
		g_GlobalBalances.clear();
		g_TxStack.clear();
	}





	void RecordMint(const ItemKey & a_Key, int64_t a_Count, const char * a_Reason)
	{
		if ((a_Key.ItemType <= 0) || (a_Count == 0))
		{
			return;
		}
		if (a_Count < 0)
		{
			ReportViolation(eViolationKind::InvalidStackCount, a_Reason, a_Key, a_Count);
			return;
		}
		std::lock_guard<std::mutex> Lock(g_LedgerMutex);
		g_GlobalBalances[a_Key] += a_Count;
	}





	void RecordBurn(const ItemKey & a_Key, int64_t a_Count, const char * a_Reason)
	{
		if ((a_Key.ItemType <= 0) || (a_Count == 0))
		{
			return;
		}
		if (a_Count < 0)
		{
			ReportViolation(eViolationKind::InvalidStackCount, a_Reason, a_Key, a_Count);
			return;
		}
		std::lock_guard<std::mutex> Lock(g_LedgerMutex);
		int64_t & Bal = g_GlobalBalances[a_Key];
		Bal -= a_Count;
		if (Bal < 0)
		{
			const int64_t Underflow = Bal;
			Bal = 0;
			ReportViolation(eViolationKind::NegativeLedgerBalance, a_Reason, a_Key, Underflow);
		}
	}





	void RecordTransform(const ItemBatch & a_Inputs, const ItemBatch & a_Outputs, const char * a_Reason)
	{
		std::lock_guard<std::mutex> Lock(g_LedgerMutex);
		for (const auto & In : a_Inputs)
		{
			if ((In.first.ItemType <= 0) || (In.second == 0))
			{
				continue;
			}
			if (In.second < 0)
			{
				ReportViolation(eViolationKind::InvalidStackCount, a_Reason, In.first, In.second);
				return;
			}
			int64_t & Bal = g_GlobalBalances[In.first];
			Bal -= In.second;
			if (Bal < 0)
			{
				const int64_t Underflow = Bal;
				Bal = 0;
				ReportViolation(eViolationKind::NegativeLedgerBalance, a_Reason, In.first, Underflow);
			}
		}
		for (const auto & Out : a_Outputs)
		{
			if ((Out.first.ItemType <= 0) || (Out.second == 0))
			{
				continue;
			}
			if (Out.second < 0)
			{
				ReportViolation(eViolationKind::InvalidStackCount, a_Reason, Out.first, Out.second);
				return;
			}
			g_GlobalBalances[Out.first] += Out.second;
		}
	}





	bool VerifyCustodianSnapshot(const CustodianSnapshot & a_LiveSnapshot, const char * a_Context)
	{
		std::lock_guard<std::mutex> Lock(g_LedgerMutex);
		bool Balanced = true;

		// Check every key present in the live world snapshot against expected ledger balance:
		for (const auto & Entry : a_LiveSnapshot)
		{
			if ((Entry.first.ItemType <= 0) || (Entry.second == 0))
			{
				continue;
			}
			const auto It = g_GlobalBalances.find(Entry.first);
			const int64_t Expected = (It != g_GlobalBalances.end()) ? It->second : 0;
			const int64_t Delta = Entry.second - Expected;
			if (Delta > 0)
			{
				Balanced = false;
				ReportViolation(eViolationKind::UnauthorizedMint, a_Context, Entry.first, Delta);
			}
			else if (Delta < 0)
			{
				Balanced = false;
				ReportViolation(eViolationKind::SilentLoss, a_Context, Entry.first, Delta);
			}
		}

		// Check any key expected in the ledger that completely vanished from live custodians:
		for (const auto & Entry : g_GlobalBalances)
		{
			if ((Entry.first.ItemType <= 0) || (Entry.second <= 0))
			{
				continue;
			}
			if (a_LiveSnapshot.find(Entry.first) == a_LiveSnapshot.end())
			{
				Balanced = false;
				ReportViolation(eViolationKind::SilentLoss, a_Context, Entry.first, -Entry.second);
			}
		}

		return Balanced;
	}





	void RecordTransferDelta(const ItemKey & a_Key, int64_t a_Delta)
	{
		if ((a_Key.ItemType <= 0) || (a_Delta == 0))
		{
			return;
		}
		if (g_TxStack.empty())
		{
			if (a_Delta > 0)
			{
				ReportViolation(eViolationKind::UnauthorizedMint, "UntrackedTransfer", a_Key, a_Delta);
			}
			return;
		}
		g_TxStack.back().Deltas[a_Key] += a_Delta;
	}





	int64_t GetBalance(const ItemKey & a_Key)
	{
		std::lock_guard<std::mutex> Lock(g_LedgerMutex);
		const auto It = g_GlobalBalances.find(a_Key);
		return (It != g_GlobalBalances.end()) ? It->second : 0;
	}





	int64_t GetTotalBalance(void)
	{
		std::lock_guard<std::mutex> Lock(g_LedgerMutex);
		int64_t Total = 0;
		for (const auto & Entry : g_GlobalBalances)
		{
			if (Entry.second > 0)
			{
				Total += Entry.second;
			}
		}
		return Total;
	}





	cScopedTransaction::cScopedTransaction(const char * a_OpName, bool a_RequireExactConservation) :
		m_OpName(a_OpName),
		m_RequireExactConservation(a_RequireExactConservation)
	{
		g_TxStack.push_back(TransactionFrame{ a_OpName, a_RequireExactConservation, {} });
	}





	cScopedTransaction::~cScopedTransaction()
	{
		if (g_TxStack.empty())
		{
			return;
		}
		TransactionFrame Frame = std::move(g_TxStack.back());
		g_TxStack.pop_back();

		if (!g_TxStack.empty())
		{
			// Fold child transaction deltas into the enclosing transaction so compound operations validate atomically:
			auto & Parent = g_TxStack.back();
			for (const auto & Entry : Frame.Deltas)
			{
				Parent.Deltas[Entry.first] += Entry.second;
			}
			return;
		}

		for (const auto & Entry : Frame.Deltas)
		{
			const int64_t Delta = Entry.second;
			if (Delta > 0)
			{
				ReportViolation(eViolationKind::UnauthorizedMint, m_OpName, Entry.first, Delta);
			}
			else if ((Delta < 0) && m_RequireExactConservation)
			{
				ReportViolation(eViolationKind::SilentLoss, m_OpName, Entry.first, Delta);
			}
		}
	}
}  // namespace ItemLedger

#endif  // CUBERITE_ENABLE_ITEM_LEDGER
