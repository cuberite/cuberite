/*
 * threading_alt.h
 *
 * Alternate mbedTLS mutex representation for platforms without pthreads
 * (e.g. Windows / MSVC / MinGW). Included by mbedtls/threading.h from both
 * C and C++ translation units when MBEDTLS_THREADING_ALT is enabled.
 *
 * Backed by std::mutex in src/mbedTLS++/MbedTlsThreading.cpp.
 */
#ifndef CUBERITE_MBEDTLS_THREADING_ALT_H
#define CUBERITE_MBEDTLS_THREADING_ALT_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mbedtls_threading_mutex_t
{
	void * mutex;
	char is_valid;
} mbedtls_threading_mutex_t;

#ifdef __cplusplus
}
#endif

#endif /* CUBERITE_MBEDTLS_THREADING_ALT_H */
