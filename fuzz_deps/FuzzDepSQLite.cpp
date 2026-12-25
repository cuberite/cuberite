// FuzzDepSQLite.cpp
// libFuzzer harness for vendored SQLiteCpp (3.4.0) + SQLite3 (3.53.4):
// Mode 0: In-memory SQLite SQL execution via SQLiteCpp (Statement, Transaction, Savepoint, Column)
//         with strict progress handler & resource limits.
// Mode 1: sqlite3_deserialize() on untrusted malformed SQLite DB images with strict limits.

#include <SQLiteCpp/SQLiteCpp.h>
#include <SQLiteCpp/Savepoint.h>
#include <sqlite3.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace
{

struct ProgressState
{
	int Calls = 0;
	int MaxCalls = 200;
};

int ProgressCallback(void * ud)
{
	auto * state = static_cast<ProgressState *>(ud);
	return (++state->Calls > state->MaxCalls) ? 1 : 0;
}

void ApplyStrictLimits(sqlite3 * handle, ProgressState & progress)
{
	sqlite3_limit(handle, SQLITE_LIMIT_LENGTH, 32768);
	sqlite3_limit(handle, SQLITE_LIMIT_SQL_LENGTH, 16384);
	sqlite3_limit(handle, SQLITE_LIMIT_COLUMN, 64);
	sqlite3_limit(handle, SQLITE_LIMIT_EXPR_DEPTH, 24);
	sqlite3_limit(handle, SQLITE_LIMIT_COMPOUND_SELECT, 8);
	sqlite3_limit(handle, SQLITE_LIMIT_VDBE_OP, 5000);
	sqlite3_limit(handle, SQLITE_LIMIT_FUNCTION_ARG, 16);
	sqlite3_limit(handle, SQLITE_LIMIT_ATTACHED, 0);
	sqlite3_limit(handle, SQLITE_LIMIT_LIKE_PATTERN_LENGTH, 64);
	sqlite3_limit(handle, SQLITE_LIMIT_VARIABLE_NUMBER, 64);
	sqlite3_limit(handle, SQLITE_LIMIT_TRIGGER_DEPTH, 4);
	sqlite3_progress_handler(handle, 50, ProgressCallback, &progress);
}

void FuzzSqlExecution(const uint8_t * Data, size_t Size)
{
	try
	{
		SQLite::Database db(":memory:", SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE);
		ProgressState progress{ 0, 150 };
		ApplyStrictLimits(db.getHandle(), progress);

		// Create a small seed table so SELECT/UPDATE/DELETE statements have a target:
		db.exec("CREATE TABLE t(id INTEGER PRIMARY KEY, a TEXT, b INT, c BLOB);");
		{
			SQLite::Savepoint sp(db, "sp1");
			SQLite::Statement ins(db, "INSERT INTO t(a, b, c) VALUES (?, ?, ?);");
			ins.bind(1, "hello");
			ins.bind(2, 42);
			ins.bind(3, Data, static_cast<int>(std::min<size_t>(Size, 32)));
			ins.exec();
			sp.release();
		}

		// Execute fuzzer SQL:
		std::string sql(reinterpret_cast<const char *>(Data), Size);
		// Truncate at first NUL so sqlite3 sees clean C-string SQL:
		size_t nulPos = sql.find('\0');
		if (nulPos != std::string::npos)
		{
			sql.resize(nulPos);
		}
		if (sql.empty())
		{
			return;
		}

		try
		{
			SQLite::Statement stmt(db, sql);
			int rows = 0;
			while (stmt.executeStep() && (rows++ < 16))
			{
				int cols = stmt.getColumnCount();
				for (int i = 0; i < cols; ++i)
				{
					SQLite::Column col = stmt.getColumn(i);
					(void)col.getType();
					(void)col.getText();
					(void)col.getInt64();
				}
			}
		}
		catch (const SQLite::Exception &)
		{
			// Expected on invalid SQL / interrupted queries
		}
	}
	catch (const SQLite::Exception &)
	{
	}
}

void FuzzDeserializedDb(const uint8_t * Data, size_t Size)
{
	if (Size == 0 || Size > 65536)
	{
		return;
	}

	try
	{
		SQLite::Database db(":memory:", SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE);
		sqlite3 * handle = db.getHandle();
		ProgressState progress{ 0, 150 };
		ApplyStrictLimits(handle, progress);

		// Allocate with sqlite3_malloc64 so SQLITE_DESERIALIZE_FREEONCLOSE frees with sqlite3_free:
		auto * buf = static_cast<unsigned char *>(sqlite3_malloc64(Size));
		if (buf == nullptr)
		{
			return;
		}
		std::memcpy(buf, Data, Size);

		int rc = sqlite3_deserialize(
			handle,
			"main",
			buf,
			static_cast<sqlite3_int64>(Size),
			static_cast<sqlite3_int64>(Size),
			SQLITE_DESERIALIZE_FREEONCLOSE | SQLITE_DESERIALIZE_READONLY
		);
		if (rc != SQLITE_OK)
		{
			// Note: on error, SQLITE_DESERIALIZE_FREEONCLOSE still frees buf in SQLite,
			// EXCEPT if sqlite3_deserialize returns SQLITE_NOMEM before taking ownership?
			// Actually SQLite docs state FREEONCLOSE always frees even on error.
			return;
		}

		// Probe the deserialized database structure safely:
		static const char * const kProbes[] = {
			"PRAGMA quick_check(1);",
			"SELECT type, name, tbl_name, sql FROM sqlite_master LIMIT 8;"
		};
		for (const char * q : kProbes)
		{
			try
			{
				SQLite::Statement st(db, q);
				int rows = 0;
				while (st.executeStep() && (rows++ < 8))
				{
					for (int i = 0; i < st.getColumnCount(); ++i)
					{
						(void)st.getColumn(i).getText();
					}
				}
			}
			catch (const SQLite::Exception &)
			{
			}
		}
	}
	catch (const SQLite::Exception &)
	{
	}
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * Data, size_t Size)
{
	if (Size < 2 || Size > 65536)
	{
		return 0;
	}

	if ((Data[0] & 0x01) == 0)
	{
		FuzzSqlExecution(Data + 1, Size - 1);
	}
	else
	{
		FuzzDeserializedDb(Data + 1, Size - 1);
	}
	return 0;
}
