#!/usr/bin/env bash
# Generate source-based line/function/branch coverage reports for Cuberite fuzzers
# using llvm-profdata and llvm-cov by replaying saved corpora.
#
# Usage:
#   ./fuzz/run_coverage.sh [CORPUS_ROOT] [BUILD_DIR] [OUT_DIR]
# Example:
#   ./fuzz/run_coverage.sh /tmp/cuberite-fuzz-30m build-fuzz-cov /tmp/cuberite-fuzz-cov-report

set -euo pipefail

CORPUS_ROOT="${1:-/tmp/cuberite-fuzz-30m}"
BUILD_DIR="${2:-build-fuzz-cov}"
OUT_DIR="${3:-/tmp/cuberite-fuzz-cov-report}"
REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"

mkdir -p "$OUT_DIR/profraw" "$OUT_DIR/html"

TARGETS=(
	"FuzzProtocolPackets:proto_pkt"
	"FuzzProtocolRecognizer:proto_rec"
	"FuzzHTTP:http"
	"FuzzRCON:rcon"
	"FuzzForgeHandshake:forge"
	"FuzzCompositeChat:chat"
	"FuzzFastNBT:nbt"
	"FuzzCompression:comp"
	"FuzzByteBuffer:bb"
	"FuzzItemMetadata:item_meta"
	"FuzzPluginMessages:plugin_msg"
	"FuzzStringUtils:str_utils"
	"FuzzBlockAreaAndHelpers:block_area"
	"FuzzWorldParsers:world_parsers"
	"FuzzMbedTLSWrappers:mbedtls"
	"FuzzRecipesAndGeometry:recipes"
	"FuzzChunkSerializerAndStats:chunk_stats"
	"FuzzSslHTTPServerConnection:ssl_http"
	"FuzzLuaBindings:lua_bindings"
	"FuzzUrlClient:url_client"
	"FuzzGeneratingAndPrefabs:gen_prefabs"
	"FuzzCubesetAndGenerators:cubeset_gen"
	"FuzzRoundTrip:round_trip"
	"FuzzInventoryConservation:inv_conservation"
	"FuzzHTTPDiff:http_diff"
	"FuzzProtocolDifferential:proto_diff"
	"FuzzChunkAndPaletteDiff:chunk_diff"
	"FuzzToLuaBindings:tolua_bindings"
)

OBJ_ARGS=()
PROFRAW_FILES=()

for spec in "${TARGETS[@]}"; do
	IFS=: read -r bin dir <<< "$spec"
	BIN_PATH="$BUILD_DIR/bin/$bin"
	if [[ ! -x "$BIN_PATH" && -x "$BUILD_DIR/fuzz/$bin" ]]; then
		BIN_PATH="$BUILD_DIR/fuzz/$bin"
	fi
	CORPUS_DIR="$CORPUS_ROOT/$dir/corpus"
	if [[ ! -d "$CORPUS_DIR" && -d "$CORPUS_ROOT/$dir" ]]; then
		CORPUS_DIR="$CORPUS_ROOT/$dir"
	fi
	if [[ ! -x "$BIN_PATH" ]]; then
		echo "Skipping $bin (not built at $BIN_PATH)"
		continue
	fi
	if [[ ! -d "$CORPUS_DIR" ]]; then
		echo "Skipping $bin (no corpus directory at $CORPUS_DIR)"
		continue
	fi

	PROFRAW="$OUT_DIR/profraw/$bin.profraw"
	echo "Replaying $bin corpus ($CORPUS_DIR)..."
	LLVM_PROFILE_FILE="$PROFRAW" \
	ASAN_OPTIONS=quarantine_size_mb=64:detect_leaks=0 \
	UBSAN_OPTIONS=halt_on_error=0 \
		"$BIN_PATH" -runs=0 "$CORPUS_DIR" >/dev/null 2>&1 || true

	if [[ -f "$PROFRAW" ]]; then
		PROFRAW_FILES+=("$PROFRAW")
		if [[ ${#OBJ_ARGS[@]} -eq 0 ]]; then
			OBJ_ARGS+=("$BIN_PATH")
		else
			OBJ_ARGS+=(-object "$BIN_PATH")
		fi
	fi
done

if [[ ${#PROFRAW_FILES[@]} -eq 0 ]]; then
	echo "Error: no .profraw files generated." >&2
	exit 1
fi

PROFDATA="$OUT_DIR/merged.profdata"
echo "Merging ${#PROFRAW_FILES[@]} profile files..."
llvm-profdata merge -sparse "${PROFRAW_FILES[@]}" -o "$PROFDATA"

echo ""
echo "=== Combined Cuberite src/ Coverage Summary ==="
llvm-cov report \
	"${OBJ_ARGS[@]}" \
	-instr-profile="$PROFDATA" \
	-ignore-filename-regex='(/usr/|/lib/|/fuzz/|Palettes/|BlockStates\.cpp)' \
	"$REPO_ROOT/src"

echo ""
echo "=== Zero-Coverage Linked File Audit ==="
llvm-cov export \
	"${OBJ_ARGS[@]}" \
	-instr-profile="$PROFDATA" \
	-ignore-filename-regex='(/usr/|/lib/|/fuzz/|Palettes/|BlockStates\.cpp)' \
	-summary-only \
	"$REPO_ROOT/src" > "$OUT_DIR/summary.json"

FAIL_ON_ZERO_COV="${FAIL_ON_ZERO_COV:-0}"
python3 - "$OUT_DIR/summary.json" "$FAIL_ON_ZERO_COV" << 'PYEOF'
import json, sys
data = json.load(open(sys.argv[1]))
fail_on_zero = sys.argv[2] == "1"
zero_files = []
for f in data["data"][0]["files"]:
    fn = f["filename"]
    s = f["summary"]
    lines = s["lines"]
    funcs = s["functions"]
    if lines["count"] > 0 and lines["covered"] == 0:
        zero_files.append((fn, lines["count"], funcs["count"]))
if zero_files:
    print(f"WARNING: {len(zero_files)} linked src/ files had 0% line coverage (possible dead harness/stub):")
    for fn, lc, fc in sorted(zero_files):
        print(f"  0% ({lc} lines, {fc} funcs): {fn}")
    if fail_on_zero:
        sys.exit(1)
else:
    print("OK: Every linked src/ file has >0% line coverage.")
PYEOF

echo ""
echo "Generating HTML report in $OUT_DIR/html/index.html ..."
llvm-cov show \
	"${OBJ_ARGS[@]}" \
	-instr-profile="$PROFDATA" \
	-ignore-filename-regex='(/usr/|/lib/|/fuzz/|Palettes/|BlockStates\.cpp)' \
	-format=html \
	-output-dir="$OUT_DIR/html" \
	-show-line-counts-or-regions \
	"$REPO_ROOT/src"

echo "Done! Open $OUT_DIR/html/index.html to inspect line-by-line coverage."
