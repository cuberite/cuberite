#pragma once

/* Disable unused self-test and BSD socket net layer (Cuberite uses libevent): */
#undef MBEDTLS_SELF_TEST
#undef MBEDTLS_NET_C

/*
 * Mbed TLS 3.6 enables TLS 1.3 (and PSA crypto) by default, which requires
 * MBEDTLS_THREADING_C in multithreaded applications even when individual TLS
 * contexts are not shared between threads. Enable pthread locking on POSIX and
 * the std::mutex-backed MBEDTLS_THREADING_ALT implementation on Windows
 * (CMake/threading_alt.h + src/mbedTLS++/MbedTlsThreading.cpp).
 */
#if defined(__unix__) || defined(__APPLE__)
	#define MBEDTLS_THREADING_C
	#define MBEDTLS_THREADING_PTHREAD
#elif defined(_WIN32)
	#define MBEDTLS_THREADING_C
	#define MBEDTLS_THREADING_ALT
#else
	#undef MBEDTLS_SSL_PROTO_TLS1_3
#endif

/* MemorySanitizer cannot instrument hand-written assembly routines: */
#if defined(__has_feature)
	#if __has_feature(memory_sanitizer)
		#undef MBEDTLS_HAVE_ASM
	#endif
#endif
