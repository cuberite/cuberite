
// ItemLedger.h

// Opt-in runtime survival item conservation ledger (CUBERITE_ENABLE_ITEM_LEDGER).
// Tracks authorized mints and burns and validates that every guarded transfer transaction
// preserves survival item non-duplication (exact multiset equality for pure moves, or
// delta <= 0 for non-minting transfers). Compiles to zero-overhead no-ops when disabled.

#pragma once

#include <cstdint>
#include <map>
#include <utility>
#include <vector>





class cWorld;





namespace ItemLedger
{
	/** Canonical item identity key used for multiset conservation accounting. */
	struct ItemKey
	{
		int32_t ItemType;
		int32_t ItemDamage;

		bool operator <(const ItemKey & a_Other) const
		{
			if (ItemType != a_Other.ItemType)
			{
				return ItemType < a_Other.ItemType;
			}
			return ItemDamage < a_Other.ItemDamage;
		}

		bool operator ==(const ItemKey & a_Other) const
		{
			return (ItemType == a_Other.ItemType) && (ItemDamage == a_Other.ItemDamage);
		}
	};

	enum class eViolationKind
	{
		UnauthorizedMint,
		SilentLoss,
		NegativeLedgerBalance,
		InvalidStackCount,
	};

	using CustodianSnapshot = std::map<ItemKey, int64_t>;
	using ItemBatch = std::vector<std::pair<ItemKey, int64_t>>;

	using ViolationCallback = void (*)(
		eViolationKind a_Kind,
		const char * a_Operation,
		const ItemKey & a_Key,
		int64_t a_Delta
	);

#ifdef CUBERITE_ENABLE_ITEM_LEDGER

	/** Installs a custom callback invoked on a conservation violation (nullptr restores default abort). */
	void SetViolationCallback(ViolationCallback a_Callback);

	/** Reports an item conservation violation directly (used by cOwnedItem destructor drop-trap and audits). */
	void ReportViolation(
		eViolationKind a_Kind,
		const char * a_Operation,
		const ItemKey & a_Key,
		int64_t a_Delta
	);

	/** Resets all ledger counters and thread-local transaction state (intended for unit tests). */
	void Reset(void);

	/** Records an authorized creation of a_Count survival items (e.g. block drop, mob loot, creative, recipe output). */
	void RecordMint(const ItemKey & a_Key, int64_t a_Count, const char * a_Reason);

	/** Records an authorized destruction or consumption of a_Count survival items (e.g. despawn, lava, recipe input). */
	void RecordBurn(const ItemKey & a_Key, int64_t a_Count, const char * a_Reason);

	/** Atomically records an authorized item transformation (e.g. crafting, smelting, brewing, enchanting, anvil):
	burns all a_Inputs and mints all a_Outputs under the ledger lock. */
	void RecordTransform(const ItemBatch & a_Inputs, const ItemBatch & a_Outputs, const char * a_Reason);

	/** Verifies that the summed live custodian multiset equals the global ledger balance (total minted - burned).
	Reports UnauthorizedMint if Live > Expected, or SilentLoss if Live < Expected. Returns true iff exact equality holds. */
	bool VerifyCustodianSnapshot(const CustodianSnapshot & a_LiveSnapshot, const char * a_Context);

	/** Audits every live item custodian in a_World against the global conservation ledger.
	Implemented in ItemLedgerWorldAudit.cpp for the main server binary. */
	bool VerifyWorldConservation(cWorld & a_World, const char * a_Context = "WorldTick");

	/** Records an item delta during an active transfer transaction (negative = removed from source, positive = added to dest). */
	void RecordTransferDelta(const ItemKey & a_Key, int64_t a_Delta);

	/** Returns the net global survival ledger balance (total minted - total burned) for a_Key. */
	int64_t GetBalance(const ItemKey & a_Key);

	/** Returns the sum of all positive balances across all item keys. */
	int64_t GetTotalBalance(void);

	/** RAII scope asserting conservation across a multi-step item transfer.
	When a_RequireExactConservation is true (pure move, swap, paint, pickup), every touched ItemKey must sum to 0.
	When false (non-minting transfer allowing controlled drops or burns), every touched ItemKey must sum to <= 0. */
	class cScopedTransaction
	{
	public:
		cScopedTransaction(const char * a_OpName, bool a_RequireExactConservation = true);
		~cScopedTransaction();

		cScopedTransaction(const cScopedTransaction &) = delete;
		cScopedTransaction & operator =(const cScopedTransaction &) = delete;

	private:
		const char * m_OpName;
		bool m_RequireExactConservation;
	};

#else

	inline void SetViolationCallback(ViolationCallback) {}
	inline void ReportViolation(eViolationKind, const char *, const ItemKey &, int64_t) {}
	inline void Reset(void) {}
	inline void RecordMint(const ItemKey &, int64_t, const char *) {}
	inline void RecordBurn(const ItemKey &, int64_t, const char *) {}
	inline void RecordTransform(const ItemBatch &, const ItemBatch &, const char *) {}
	inline bool VerifyCustodianSnapshot(const CustodianSnapshot &, const char *) { return true; }
	inline bool VerifyWorldConservation(cWorld &, const char * = "WorldTick") { return true; }
	inline void RecordTransferDelta(const ItemKey &, int64_t) {}
	inline int64_t GetBalance(const ItemKey &) { return 0; }
	inline int64_t GetTotalBalance(void) { return 0; }

	class cScopedTransaction
	{
	public:
		explicit cScopedTransaction(const char *, bool = true) {}
		~cScopedTransaction() = default;

		cScopedTransaction(const cScopedTransaction &) = delete;
		cScopedTransaction & operator =(const cScopedTransaction &) = delete;
	};

#endif
}  // namespace ItemLedger
