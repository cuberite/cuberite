macro (add_flags_lnk FLAGS)
	set(CMAKE_EXE_LINKER_FLAGS             "${CMAKE_EXE_LINKER_FLAGS}             ${FLAGS}")
	set(CMAKE_EXE_LINKER_FLAGS_DEBUG       "${CMAKE_EXE_LINKER_FLAGS_DEBUG}       ${FLAGS}")
	set(CMAKE_EXE_LINKER_FLAGS_COVERAGE    "${CMAKE_EXE_LINKER_FLAGS_COVERAGE}    ${FLAGS}")
	set(CMAKE_EXE_LINKER_FLAGS_RELEASE     "${CMAKE_EXE_LINKER_FLAGS_RELEASE}     ${FLAGS}")
	set(CMAKE_SHARED_LINKER_FLAGS          "${CMAKE_SHARED_LINKER_FLAGS}          ${FLAGS}")
	set(CMAKE_SHARED_LINKER_FLAGS_DEBUG    "${CMAKE_SHARED_LINKER_FLAGS_DEBUG}    ${FLAGS}")
	set(CMAKE_SHARED_LINKER_FLAGS_COVERAGE "${CMAKE_SHARED_LINKER_FLAGS_COVERAGE} ${FLAGS}")
	set(CMAKE_SHARED_LINKER_FLAGS_RELEASE  "${CMAKE_SHARED_LINKER_FLAGS_RELEASE}  ${FLAGS}")
	set(CMAKE_MODULE_LINKER_FLAGS          "${CMAKE_MODULE_LINKER_FLAGS}          ${FLAGS}")
	set(CMAKE_MODULE_LINKER_FLAGS_DEBUG    "${CMAKE_MODULE_LINKER_FLAGS_DEBUG}    ${FLAGS}")
	set(CMAKE_MODULE_LINKER_FLAGS_COVERAGE "${CMAKE_MODULE_LINKER_FLAGS_COVERAGE} ${FLAGS}")
	set(CMAKE_MODULE_LINKER_FLAGS_RELEASE  "${CMAKE_MODULE_LINKER_FLAGS_RELEASE}  ${FLAGS}")
endmacro()

macro(add_flags_cxx FLAGS)
	set(CMAKE_CXX_FLAGS          "${CMAKE_CXX_FLAGS} ${FLAGS}")
	set(CMAKE_C_FLAGS            "${CMAKE_C_FLAGS}   ${FLAGS}")
endmacro()

macro(enable_profile)
	# Declare the flags used for profiling builds:
	if (MSVC)
		set (CXX_PROFILING "/Zi")
		set (LNK_PROFILING "/PROFILE /DEBUG")
	else()
		set (CXX_PROFILING "-pg")
		set (LNK_PROFILING "-pg")
	endif()


	# Declare the profiling configurations:
	SET(CMAKE_CXX_FLAGS_DEBUGPROFILE
		"${CMAKE_CXX_FLAGS_DEBUG} ${CXX_PROFILING}"
		CACHE STRING "Flags used by the C++ compiler during profile builds."
		FORCE )
	SET(CMAKE_C_FLAGS_DEBUGPROFILE
		"${CMAKE_C_FLAGS_DEBUG} ${CXX_PROFILING}"
		CACHE STRING "Flags used by the C compiler during profile builds."
		FORCE )
	SET(CMAKE_EXE_LINKER_FLAGS_DEBUGPROFILE
		"${CMAKE_EXE_LINKER_FLAGS_DEBUG} ${LNK_PROFILING}"
		CACHE STRING "Flags used for linking binaries during profile builds."
		FORCE )
	SET(CMAKE_SHARED_LINKER_FLAGS_DEBUGPROFILE
		"${CMAKE_SHARED_LINKER_FLAGS_DEBUG} ${LNK_PROFILING}"
		CACHE STRING "Flags used by the shared libraries linker during profile builds."
		FORCE )
	MARK_AS_ADVANCED(
		CMAKE_CXX_FLAGS_DEBUGPROFILE
		CMAKE_C_FLAGS_DEBUGPROFILE
		CMAKE_EXE_LINKER_FLAGS_DEBUGPROFILE
		CMAKE_SHARED_LINKER_FLAGS_DEBUGPROFILE )

	SET(CMAKE_CXX_FLAGS_RELEASEPROFILE
		"${CMAKE_CXX_FLAGS_RELEASE} ${CXX_PROFILING}"
		CACHE STRING "Flags used by the C++ compiler during profile builds."
		FORCE )
	SET(CMAKE_C_FLAGS_RELEASEPROFILE
		"${CMAKE_C_FLAGS_RELEASE} ${CXX_PROFILING}"
		CACHE STRING "Flags used by the C compiler during profile builds."
		FORCE )
	SET(CMAKE_EXE_LINKER_FLAGS_RELEASEPROFILE
		"${CMAKE_EXE_LINKER_FLAGS_RELEASE} ${LNK_PROFILING}"
		CACHE STRING "Flags used for linking binaries during profile builds."
		FORCE )
	SET(CMAKE_SHARED_LINKER_FLAGS_RELEASEPROFILE
		"${CMAKE_SHARED_LINKER_FLAGS_RELEASE} ${LNK_PROFILING}"
		CACHE STRING "Flags used by the shared libraries linker during profile builds."
		FORCE )
	MARK_AS_ADVANCED(
		CMAKE_CXX_FLAGS_RELEASEPROFILE
		CMAKE_C_FLAGS_RELEASEPROFILE
		CMAKE_EXE_LINKER_FLAGS_RELEASEPROFILE
		CMAKE_SHARED_LINKER_FLAGS_RELEASEPROFILE )
	# The configuration types need to be set after their respective c/cxx/linker flags and before the project directive
	if(MSVC)
		set(CMAKE_CONFIGURATION_TYPES "Debug;Release;DebugProfile;ReleaseProfile" CACHE STRING "" FORCE)
	else()
		set(CMAKE_CONFIGURATION_TYPES "Debug;Release;DebugProfile;ReleaseProfile;Coverage" CACHE STRING "" FORCE)
	endif()
endmacro()

function(set_global_flags)
	if(MSVC)
		# Make build use multiple threads under MSVC:
		add_compile_options(/MP)

		# Make build use Unicode:
		add_compile_definitions(UNICODE _UNICODE)

		# Turn off CRT warnings:
		add_compile_definitions(_CRT_SECURE_NO_WARNINGS)

		return ()
	endif()

	# Enable 64-bit off_t (fseeko/ftello) on 32-bit POSIX platforms:
	if (UNIX)
		add_compile_definitions(_FILE_OFFSET_BITS=64)
	endif()

	# Allow for a forced 32-bit build under 64-bit OS:
	if (FORCE_32)
		add_compile_options(-m32)
		add_link_options(-m32)
	endif()

	# https://en.wikipedia.org/wiki/Uname
	# https://gcc.gnu.org/onlinedocs/gcc/index.html
	# Have the compiler generate code specifically targeted at the current machine on Linux:
	if(NOT NO_NATIVE_OPTIMIZATION AND NOT CMAKE_CROSSCOMPILING)
		string(TOLOWER ${CMAKE_SYSTEM_PROCESSOR} SYSTEM_PROCESSOR)
		if (SYSTEM_PROCESSOR MATCHES "^(i386|i686|x86|amd64|mips)")
			set(_use_march_native TRUE)
			# Clang 18+ on VMs that expose an AVX-512 CPU model (e.g. znver4 / sapphirerapids) with
			# AVX-512 masked out in CPUID leaves +evex512 enabled without __EVEX512__, causing Clang's
			# own <avx512vlbwintrin.h> to fail on runtime-dispatched AVX-512 functions (e.g. libdeflate).
			# Real AVX-512 CPUs pass this probe and keep full -march=native including AVX-512.
			if (CMAKE_C_COMPILER_ID STREQUAL "Clang"
				AND CMAKE_C_COMPILER_VERSION VERSION_GREATER_EQUAL 18
				AND SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64)$")
				include(CheckCSourceCompiles)
				set(CMAKE_REQUIRED_FLAGS "-O2 -march=native")
				check_c_source_compiles("
					#include <immintrin.h>
					__attribute__((target(\"avx512bw,avx512vl\")))
					__m256i probe(const void * p) { return _mm256_maskz_loadu_epi8(1, p); }
					int main(void) { return 0; }
				" CLANG_MARCH_NATIVE_AVX512_COMPATIBLE)
				if (NOT CLANG_MARCH_NATIVE_AVX512_COMPATIBLE)
					set(_use_march_native FALSE)
					check_c_source_compiles("
						#ifndef __AVX2__
						#error no avx2
						#endif
						int main(void) { return 0; }
					" CLANG_MARCH_NATIVE_HAS_AVX2)
				endif()
				unset(CMAKE_REQUIRED_FLAGS)
			endif()
			if (_use_march_native)
				message(STATUS "Optimising for this machine (march=native)")
				add_compile_options(-march=native)
			elseif (CLANG_MARCH_NATIVE_HAS_AVX2)
				message(STATUS "Clang -march=native hit masked-AVX512 evex512 bug; falling back to -march=x86-64-v3")
				add_compile_options(-march=x86-64-v3)
			else()
				message(STATUS "Clang -march=native hit masked-AVX512 evex512 bug; skipping -march=native")
			endif()
		elseif (SYSTEM_PROCESSOR MATCHES "^(arm|aarch|powerpc|ppc|sparc|alpha)")
			message(STATUS "Optimising for this machine (mcpu=native)")
			add_compile_options(-mcpu=native)
		endif()
	endif()
endfunction()

# Shared fast-math flags consumed by both production executables (set_exe_flags) and
# ByteBuffer-exe (TestFiniteMathSafety), so removing -fno-finite-math-only breaks ByteBuffer-test:
if (NOT MSVC)
	set(CUBERITE_FAST_MATH_FLAGS -ffast-math -fno-finite-math-only)
endif()

function(set_exe_flags TARGET)
	if (MSVC)
		# TODO: Warnings as errors
		target_compile_options(
			${TARGET} PRIVATE

			# Warnings level 4:
			/W4

			# Excessive amount of logspam (Unreferenced formal parameter), disable for now:
			/wd4100

			# Release security hardening (avoid /guard:cf in Debug where it conflicts with /ZI incremental edit-and-continue):
			/GS
			$<$<NOT:$<CONFIG:Debug>>:/guard:cf>
		)
		target_link_options(${TARGET} PRIVATE $<$<NOT:$<CONFIG:Debug>>:/GUARD:CF>)
		return ()
	endif()

	# Release & runtime build hardening (low-overhead defense-in-depth):
	# - Hardened C++ standard library assertions (libstdc++ & libc++)
	# - Zero-initialize uninitialized automatic stack variables in Release/RelWithDebInfo
	# - Stack protector and RELRO/BIND_NOW where supported
	include(CheckCXXCompilerFlag)
	include(CheckCXXSourceCompiles)
	check_cxx_compiler_flag(-ftrivial-auto-var-init=zero COMPILER_SUPPORTS_TRIVIAL_AUTO_VAR_INIT_ZERO)
	check_cxx_compiler_flag(-fstack-protector-strong COMPILER_SUPPORTS_STACK_PROTECTOR_STRONG)

	# Detect if the toolchain already predefines _FORTIFY_SOURCE >= 2 (e.g. distros defaulting to _FORTIFY_SOURCE=3)
	# so we never downgrade existing distro hardening:
	set(CMAKE_REQUIRED_FLAGS "-O2")
	check_cxx_source_compiles("
		#if defined(_FORTIFY_SOURCE) && (_FORTIFY_SOURCE >= 2)
		int main() { return 0; }
		#else
		#error no fortify
		#endif
	" COMPILER_PREDEFINES_FORTIFY_SOURCE)
	unset(CMAKE_REQUIRED_FLAGS)

	# On 32-bit architectures (ARMv6/v7, i386, MIPS), 64-bit std::atomic<double> may require libatomic:
	check_cxx_source_compiles("
		#include <atomic>
		int main() { std::atomic<double> a{0.0}; a.store(1.0); return static_cast<int>(a.load()); }
	" COMPILER_SUPPORTS_ATOMIC_DOUBLE_WITHOUT_LIBATOMIC)
	if (NOT COMPILER_SUPPORTS_ATOMIC_DOUBLE_WITHOUT_LIBATOMIC)
		target_link_libraries(${TARGET} PRIVATE atomic)
	endif()

	target_compile_definitions(
		${TARGET} PRIVATE
		_GLIBCXX_ASSERTIONS=1
		_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_FAST
	)

	target_compile_options(
		${TARGET} PRIVATE

		# We use a signed char (fixes #640 on RasPi)
		# TODO: specify this in code, not a compile flag:
		-fsigned-char

		# We support non-IEEE 754 FPUs so can make no guarantees about error,
		# but keep -fno-finite-math-only so compilers do not attach nofpclass(nan inf)
		# and optimize away NaN/Inf security validation on untrusted network inputs:
		${CUBERITE_FAST_MATH_FLAGS}

		# All warnings:
		-Wall -Wextra

		# Excessive amount of logspam, disable for now:
		-Wno-unused-parameter
	)

	if (NOT COMPILER_PREDEFINES_FORTIFY_SOURCE)
		target_compile_options(
			${TARGET} PRIVATE
			$<$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>,$<CONFIG:MinSizeRel>,$<CONFIG:ReleaseProfile>>:-D_FORTIFY_SOURCE=2>
		)
	endif()

	if(COMPILER_SUPPORTS_TRIVIAL_AUTO_VAR_INIT_ZERO)
		# Restrict to optimized Release/RelWithDebInfo/MinSizeRel/ReleaseProfile builds so Debug/Coverage/sanitizer runs still detect uninitialized reads:
		target_compile_options(${TARGET} PRIVATE $<$<OR:$<CONFIG:Release>,$<CONFIG:RelWithDebInfo>,$<CONFIG:MinSizeRel>,$<CONFIG:ReleaseProfile>>:-ftrivial-auto-var-init=zero>)
	endif()

	if(COMPILER_SUPPORTS_STACK_PROTECTOR_STRONG)
		target_compile_options(${TARGET} PRIVATE -fstack-protector-strong)
	endif()

	if(UNIX AND NOT APPLE AND NOT CYGWIN AND NOT MSYS)
		target_link_options(${TARGET} PRIVATE -Wl,-z,relro,-z,now)
	endif()

	if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
		target_compile_options(
			${TARGET} PRIVATE

			# TODO: actually fix the warnings instead of disabling them
			# or at least disable on a file-level basis:
			-Wno-missing-noreturn -Wno-padded -Wno-implicit-fallthrough
			-Wno-double-promotion

			# This is a pretty useless warning, we've already got -Wswitch which is what we need:
			-Wno-switch-enum

			# Weverything with Clang exceptions:
			-Weverything -Wno-exit-time-destructors -Wno-error=disabled-macro-expansion -Wno-weak-vtables
			-Wno-string-conversion -Wno-c++98-compat-pedantic -Wno-c++2a-compat-pedantic -Wno-documentation
			-Wno-documentation-unknown-command -Wno-reserved-id-macro -Wno-error=unused-command-line-argument

			# Enable Clang Thread Safety Analysis globally; treat as error in Debug/RelWithDebInfo CI builds
			# without breaking downstream Release/MinSizeRel packagers on future Clang versions:
			-Wthread-safety-analysis
			-Wno-thread-safety-negative
			$<$<OR:$<CONFIG:Debug>,$<CONFIG:RelWithDebInfo>>:-Werror=thread-safety-analysis>
		)

		# Werror only for debug builds
		if(CMAKE_BUILD_TYPE STREQUAL "Debug")
			target_compile_options(
				${TARGET} PRIVATE

				# Warnings-as-errors only on Clang for now:
				-Werror
			)
		endif()

		if(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 7 AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 13)
			target_compile_options(
				${TARGET} PRIVATE

				# We aren't using C++11:
				-Wno-return-std-move-in-c++11
			)
		endif()

		if(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 10)
			target_compile_options(
				${TARGET} PRIVATE

				# int to float conversions happen a lot, not worth fixing all warnings:
				-Wno-implicit-int-float-conversion
			)
		endif()

		if(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 13)
			target_compile_options(
				${TARGET} PRIVATE

				# TODO: fix
				-Wno-reserved-identifier
			)
		endif()
		if(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 16)
			target_compile_options(
				${TARGET} PRIVATE
				-Wno-unsafe-buffer-usage
			)
		endif()
		if(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 18)
			target_compile_options(
				${TARGET} PRIVATE
				-Wno-switch-default
				-Wno-deprecated-literal-operator
			)
		endif()
		if(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 20)
			target_compile_options(
				${TARGET} PRIVATE
				-Wno-unnecessary-virtual-specifier
			)
		endif()
		if(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 21)
			target_compile_options(
				${TARGET} PRIVATE
				-Wno-nrvo
			)
		endif()
	endif()
endfunction()
