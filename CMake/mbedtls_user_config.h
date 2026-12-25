#pragma once

/* Disable unused self-test and BSD socket net layer (Cuberite uses libevent): */
#undef MBEDTLS_SELF_TEST
#undef MBEDTLS_NET_C

/*
 * Mbed TLS 3.6 enables TLS 1.3 (and PSA crypto) by default, which requires
 * MBEDTLS_THREADING_C in multithreaded applications even when individual TLS
 * contexts are not shared between threads. Enable pthread locking on POSIX;
 * on platforms without pthreads (e.g. Windows/MSVC), disable TLS 1.3 until a
 * native mutex backend (MBEDTLS_THREADING_ALT) is wired up.
 */
#if defined(__unix__) || defined(__APPLE__)
	#define MBEDTLS_THREADING_C
	#define MBEDTLS_THREADING_PTHREAD
#else
	#undef MBEDTLS_SSL_PROTO_TLS1_3
#endif

/* MemorySanitizer cannot instrument hand-written assembly routines: */
#if defined(__has_feature)
	#if __has_feature(memory_sanitizer)
		#undef MBEDTLS_HAVE_ASM
	#endif
#endif
