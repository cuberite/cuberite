
// MbedTlsThreading.cpp

// Implements the MBEDTLS_THREADING_ALT mutex backend using std::mutex for platforms without pthreads (e.g. Windows)

#include <mutex>
#include <new>

#include "mbedtls/threading.h"





#if defined(MBEDTLS_THREADING_C) && defined(MBEDTLS_THREADING_ALT)

namespace
{
	void MbedTlsMutexInit(mbedtls_threading_mutex_t * a_Mutex)
	{
		if (a_Mutex == nullptr)
		{
			return;
		}
		a_Mutex->mutex = new (std::nothrow) std::mutex();
		a_Mutex->is_valid = (a_Mutex->mutex != nullptr) ? 1 : 0;
	}





	void MbedTlsMutexFree(mbedtls_threading_mutex_t * a_Mutex)
	{
		if ((a_Mutex == nullptr) || (a_Mutex->is_valid == 0))
		{
			return;
		}
		delete static_cast<std::mutex *>(a_Mutex->mutex);
		a_Mutex->mutex = nullptr;
		a_Mutex->is_valid = 0;
	}





	int MbedTlsMutexLock(mbedtls_threading_mutex_t * a_Mutex)
	{
		if (a_Mutex == nullptr)
		{
			return MBEDTLS_ERR_THREADING_BAD_INPUT_DATA;
		}
		if ((a_Mutex->is_valid == 0) || (a_Mutex->mutex == nullptr))
		{
			return MBEDTLS_ERR_THREADING_MUTEX_ERROR;
		}
		try
		{
			static_cast<std::mutex *>(a_Mutex->mutex)->lock();
			return 0;
		}
		catch (...)
		{
			return MBEDTLS_ERR_THREADING_MUTEX_ERROR;
		}
	}





	int MbedTlsMutexUnlock(mbedtls_threading_mutex_t * a_Mutex)
	{
		if (a_Mutex == nullptr)
		{
			return MBEDTLS_ERR_THREADING_BAD_INPUT_DATA;
		}
		if ((a_Mutex->is_valid == 0) || (a_Mutex->mutex == nullptr))
		{
			return MBEDTLS_ERR_THREADING_MUTEX_ERROR;
		}
		try
		{
			static_cast<std::mutex *>(a_Mutex->mutex)->unlock();
			return 0;
		}
		catch (...)
		{
			return MBEDTLS_ERR_THREADING_MUTEX_ERROR;
		}
	}
}  // namespace





extern "C" void CuberiteInitMbedTlsThreading(void)
{
	static std::once_flag s_InitFlag;
	std::call_once(s_InitFlag, []()
	{
		mbedtls_threading_set_alt(
			&MbedTlsMutexInit,
			&MbedTlsMutexFree,
			&MbedTlsMutexLock,
			&MbedTlsMutexUnlock
		);
	});
}





namespace
{
	struct sMbedTlsThreadingAutoInit
	{
		sMbedTlsThreadingAutoInit(void)
		{
			CuberiteInitMbedTlsThreading();
		}
	};

	const sMbedTlsThreadingAutoInit g_MbedTlsThreadingAutoInit;
}  // namespace

#endif  // defined(MBEDTLS_THREADING_C) && defined(MBEDTLS_THREADING_ALT)
