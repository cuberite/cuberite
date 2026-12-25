#!/usr/bin/env bash
# Unified local pre-push verification for Cuberite:
#   1. Style check (CheckBasicStyle.lua + CheckBindingsDependencies.lua)
#   2. Semgrep security guardrails (--severity=ERROR, if semgrep is installed)
#   3. Unit tests (if build-test exists)
#   4. Fuzz smoke tests (if build-fuzz exists)
#
# Usage:
#   ./scripts/verify_ci.sh [--build-dir build-test] [--fuzz-dir build-fuzz] [--lua lua]

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="$REPO_ROOT/build-test"
FUZZ_DIR="$REPO_ROOT/build-fuzz"
LUA_BIN="${LUA_BIN:-}"

while [[ $# -gt 0 ]]; do
	case "$1" in
		--build-dir) BUILD_DIR="$2"; shift 2 ;;
		--fuzz-dir)  FUZZ_DIR="$2"; shift 2 ;;
		--lua)       LUA_BIN="$2"; shift 2 ;;
		*) echo "Unknown arg: $1" >&2; exit 2 ;;
	esac
done

if [[ -z "$LUA_BIN" ]]; then
	if command -v lua5.1 >/dev/null 2>&1; then
		LUA_BIN="lua5.1"
	elif command -v lua >/dev/null 2>&1; then
		LUA_BIN="lua"
	elif [[ -x "$BUILD_DIR/Server/lua" ]]; then
		LUA_BIN="$BUILD_DIR/Server/lua"
	elif [[ -x /tmp/lua51 ]]; then
		LUA_BIN="/tmp/lua51"
	else
		echo "ERROR: No Lua 5.1 binary found (set --lua or install lua5.1)." >&2
		exit 1
	fi
fi

cleanup() {
	rm -f "$REPO_ROOT/src/AllFiles.lst"
}
trap cleanup EXIT

echo "=== [1/4] Style & Bindings Dependencies Check ($LUA_BIN) ==="
(
	cd "$REPO_ROOT/src"
	find . -name "*.cpp" -or -name "*.h" > AllFiles.lst
	rc=0
	"$LUA_BIN" CheckBasicStyle.lua || rc=$?
	rm -f AllFiles.lst
	exit $rc
)
(
	cd "$REPO_ROOT/src/Bindings"
	"$LUA_BIN" CheckBindingsDependencies.lua
)

echo "=== [2/4] Semgrep Security Guardrails ==="
if command -v semgrep >/dev/null 2>&1; then
	semgrep scan \
		--config "$REPO_ROOT/.github/semgrep/cuberite-security.yml" \
		--severity=ERROR \
		--error \
		"$REPO_ROOT/src" "$REPO_ROOT/Tools" "$REPO_ROOT/CMake" \
		"$REPO_ROOT/CMakeLists.txt" "$REPO_ROOT/SetFlags.cmake" \
		"$REPO_ROOT/fuzz/CMakeLists.txt" "$REPO_ROOT/fuzz_deps/CMakeLists.txt"
else
	echo "Skipping Semgrep (semgrep binary not installed locally)."
fi

echo "=== [3/4] Unit Tests ==="
if [[ -d "$BUILD_DIR" ]]; then
	ctest --test-dir "$BUILD_DIR" --output-on-failure -E 'UrlClient-test|Google-test'
else
	echo "Skipping ctest ($BUILD_DIR not found)."
fi

echo "=== [4/4] Fuzz Target Smoke Sweep ==="
FUZZ_BIN_DIR=""
if [[ -d "$FUZZ_DIR/fuzz" ]] && compgen -G "$FUZZ_DIR/fuzz/Fuzz*" >/dev/null; then
	FUZZ_BIN_DIR="$FUZZ_DIR/fuzz"
elif [[ -d "$FUZZ_DIR/bin" ]] && compgen -G "$FUZZ_DIR/bin/Fuzz*" >/dev/null; then
	FUZZ_BIN_DIR="$FUZZ_DIR/bin"
fi

if [[ -n "$FUZZ_BIN_DIR" ]]; then
	mkdir -p /tmp/fuzz-verify-ci
	SUPP_FILE="/tmp/fuzz-verify-ci/ubsan.supp"
	printf 'unsigned-integer-overflow:random.tcc\nunsigned-integer-overflow:uniform_int_dist.h\nunsigned-integer-overflow:fmt/format.h\nunsigned-integer-overflow:FuzzedDataProvider.h\nunsigned-integer-overflow:stl_uninitialized.h\n' > "$SUPP_FILE"
	UBSAN_OPTS="print_stacktrace=1:halt_on_error=1:suppressions=${SUPP_FILE}"
	ran=0
	for bin in "$FUZZ_BIN_DIR"/Fuzz*; do
		if [[ -x "$bin" && ! -d "$bin" ]]; then
			ran=$((ran + 1))
			name="$(basename "$bin")"
			log="/tmp/fuzz-verify-ci/${name}.log"
			echo "  Smoke: $name (3s)"
			if ! ASAN_OPTIONS=quarantine_size_mb=64:detect_leaks=0 \
				UBSAN_OPTIONS="$UBSAN_OPTS" \
				"$bin" -artifact_prefix=/tmp/fuzz-verify-ci/ -max_total_time=3 -rss_limit_mb=512 -timeout=2 >"$log" 2>&1; then
				echo "ERROR: $name failed! Full output:"
				cat "$log"
				exit 1
			fi
		fi
	done
	if [[ "$ran" -eq 0 ]]; then
		echo "ERROR: No executable Fuzz* binaries found in $FUZZ_BIN_DIR"
		exit 1
	fi
else
	echo "Skipping fuzz smoke sweep (no Fuzz* binaries found in $FUZZ_DIR/fuzz or $FUZZ_DIR/bin)."
fi

FUZZ_DEPS_DIR="$REPO_ROOT/build-fuzz-deps"
if [[ -d "$FUZZ_DEPS_DIR" ]] && compgen -G "$FUZZ_DEPS_DIR/FuzzDep*" >/dev/null; then
	echo "=== [4b/4] Dependency Fuzz Target Smoke Sweep ==="
	mkdir -p /tmp/fuzz-verify-ci
	for bin in "$FUZZ_DEPS_DIR"/FuzzDep*; do
		if [[ -x "$bin" && ! -d "$bin" ]]; then
			name="$(basename "$bin")"
			log="/tmp/fuzz-verify-ci/${name}.log"
			echo "  Smoke: $name (3s)"
			if ! ASAN_OPTIONS=quarantine_size_mb=64:detect_leaks=0 \
				UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
				"$bin" -artifact_prefix=/tmp/fuzz-verify-ci/ -max_total_time=3 -rss_limit_mb=512 -timeout=2 >"$log" 2>&1; then
				echo "ERROR: $name failed! Full output:"
				cat "$log"
				exit 1
			fi
		fi
	done
fi

echo "=== ALL LOCAL VERIFICATION CHECKS PASSED ==="
