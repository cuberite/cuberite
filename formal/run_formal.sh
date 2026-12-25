#!/usr/bin/env bash
# Runs all TLA+ (TLC) models and ESBMC bounded model checking harnesses.
# Works either directly on a host with java + tla2tools.jar + esbmc,
# or inside the cuberite-formal Docker container.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TLA_DIR="$REPO_ROOT/formal/tla"
BMC_DIR="$REPO_ROOT/formal/bmc"
TLA2TOOLS="${TLA2TOOLS:-/opt/tla/tla2tools.jar}"
WORK_TMP="$(mktemp -d)"
trap 'rm -rf "$WORK_TMP"' EXIT

echo "=== [1/2] TLA+ Model Checking (TLC) ==="
if [ -f "$TLA2TOOLS" ] && command -v java >/dev/null 2>&1; then
	for model in GlobalLockOrder ClientHandleLifecycle AsyncIOTeardown EntityOwnershipTeardown ProtocolStateMachine ItemNonDuplication; do
		echo "--- TLC: ${model}_buggy.cfg (expect violation) ---"
		if java -XX:+UseParallelGC -cp "$TLA2TOOLS" tlc2.TLC -noGenerateSpecTE -workers auto -metadir "$WORK_TMP/${model}_buggy" -config "$TLA_DIR/${model}_buggy.cfg" "$TLA_DIR/${model}.tla" >/dev/null 2>&1; then
			echo "ERROR: ${model}_buggy.cfg unexpectedly PASSED (failed to catch pre-fix bug!)"
			exit 1
		else
			echo "  OK: ${model}_buggy.cfg reproduced expected counterexample."
		fi

		echo "--- TLC: ${model}_fixed.cfg (expect 0 errors) ---"
		java -XX:+UseParallelGC -cp "$TLA2TOOLS" tlc2.TLC -noGenerateSpecTE -workers auto -metadir "$WORK_TMP/${model}_fixed" -config "$TLA_DIR/${model}_fixed.cfg" "$TLA_DIR/${model}.tla" | grep -E "Model checking completed|states generated|Error:"
	done
else
	echo "Skipping TLC (tla2tools.jar or java not found at $TLA2TOOLS)."
fi

echo "=== [2/2] Bounded Model Checking (ESBMC) ==="
if command -v esbmc >/dev/null 2>&1; then
	for harness in bmc_varint.cpp bmc_http_lengths.cpp bmc_anvil_nbt_math.cpp bmc_position64.cpp bmc_chunk_bitpack.cpp bmc_protocol_framing.cpp; do
		echo "--- ESBMC: $harness ---"
		esbmc "$BMC_DIR/$harness" --overflow-check --unwind 25 --timeout 60 | tail -n 5
	done
	echo "--- ESBMC: bmc_item_conservation.cpp (--z3 --ir) ---"
	esbmc "$BMC_DIR/bmc_item_conservation.cpp" --z3 --ir --overflow-check --unwind 25 --timeout 60 | tail -n 5
	echo "--- ESBMC: bmc_byte_angle.cpp (--floatbv) ---"
	esbmc "$BMC_DIR/bmc_byte_angle.cpp" --overflow-check --floatbv --unwind 12 --timeout 60 | tail -n 5
	echo "--- ESBMC: bmc_blockarea_math.cpp (verify_setsize_index, --z3 --ir) ---"
	esbmc "$BMC_DIR/bmc_blockarea_math.cpp" --function verify_setsize_index --z3 --ir --overflow-check --unwind 12 --timeout 60 | tail -n 5
	for fn in verify_crop verify_expand; do
		echo "--- ESBMC: bmc_blockarea_math.cpp ($fn, bit-vector) ---"
		esbmc "$BMC_DIR/bmc_blockarea_math.cpp" --function "$fn" --overflow-check --unwind 12 --timeout 60 | tail -n 5
	done
	for fn in verify_fast_floor_div verify_cuboid_volume verify_probab_interp; do
		echo "--- ESBMC: bmc_geometry_math.cpp ($fn, --z3 --ir) ---"
		esbmc "$BMC_DIR/bmc_geometry_math.cpp" --function "$fn" --z3 --ir --overflow-check --unwind 12 --timeout 60 | tail -n 5
	done
	for fn in verify_write_fp_int verify_line_tracer; do
		echo "--- ESBMC: bmc_geometry_math.cpp ($fn, --floatbv) ---"
		esbmc "$BMC_DIR/bmc_geometry_math.cpp" --function "$fn" --overflow-check --floatbv --unwind 12 --timeout 60 | tail -n 5
	done
else
	echo "Skipping ESBMC (esbmc binary not found)."
fi

echo "=== FORMAL VERIFICATION COMPLETE ==="
