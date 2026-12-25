# Cuberite Formal Verification Suite

This directory contains lightweight formal verification models targeting Cuberite's two highest-impact bug classes:

1. **Cross-thread lifecycle, teardown, and lock-ordering bugs (`formal/tla/`)** — exhaustively model-checked with **TLA+ / TLC**.
2. **Pure parsing and arithmetic edge-case bugs (`formal/bmc/`)** — SMT-verified over full bit-vector and IEEE-754 floating-point domains with **ESBMC**. Shared pure helpers live in [`src/FormalKernels.h`](../src/FormalKernels.h) (directly called by `Cuboid.cpp`, `ProbabDistrib.cpp`, `Packetizer.cpp`, `EnvelopeParser.cpp`, `TransferEncodingParser.cpp`, and `WSSAnvil.cpp`), while stateful loops in `bmc_varint.cpp` and `bmc_http_lengths.cpp` mirror `ByteBuffer.cpp` and `TransferEncodingParser.cpp`.

---

## TLA+ Models (`formal/tla/`)

Each model ships with two configurations:
- `*_buggy.cfg` (`MODEL_FIXED = FALSE`): reproduces the pre-fix Cuberite bug with a concrete counterexample trace.
- `*_fixed.cfg` (`MODEL_FIXED = TRUE`): exhaustively verifies all safety invariants across every reachable interleaving.

| Model | Scope | Key Invariants |
|---|---|---|
| `GlobalLockOrder.tla` | Global lock-order graph across 15 mutexes and 6 concurrent roles (`ServerTick`, `WorldTick`, `WebAdmin`, `LibEvent`, `RCON`, `ServerShutdown`) | General transitive-closure deadlock freedom (`NoDeadlockCycle`, cycles of any length `2..N`) |
| `ClientHandleLifecycle.tla` | Full `csConnected` -> `ProtocolRecognizer` -> `SetUsername` -> `Authenticate` -> `cForgeHandshake` -> `FinishAuthenticate` -> `cWorld` handoff & teardown | `NoDisconnectWithoutJoin`, `NoDoublePlayerDestroyed`, `NoConcurrentUsernameRace`, `TerminalCleanup`, `NoJoinAfterEarlyDestroy`, `CHECK_DEADLOCK TRUE` |
| `AsyncIOTeardown.tla` | `cTCPLinkImpl` (`m_CS`, `m_CSTls`, `Shutdown`/`Close`, `WriteCallback` drain) + `cUDPEndpointImpl` (`m_CS`, `weak_ptr` vs raw FD async DNS lookup) | `NoConcurrentTlsContextRace`, `NoConcurrentSelfPtrRace`, `NoLostShutdown`, `NoUdpFdUseAfterClose`, `NoHandshakeDuringTeardown` |
| `EntityOwnershipTeardown.tla` | `cWorld` / `cChunkMap` entity & block-entity ownership (`Destroy` -> `OnRemoveFromWorld` -> `Free`) and cross-entity pointers (`m_Attachee`, `m_Spectating`, `m_LovePartner`, `m_OpenedBy`) | `NoDoubleDestroyQueue`, `NoDanglingCrossPointer`, `NoUseAfterRemoveInTick`, `CleanTerminalState`, `CHECK_DEADLOCK TRUE` |

---

## Bounded Model Checking (`formal/bmc/`)

Harnesses include [`src/FormalKernels.h`](../src/FormalKernels.h) directly and run under ESBMC with `--overflow-check` (and `--floatbv` for floating-point kernels):

| Harness | Production Kernels Verified |
|---|---|
| `bmc_varint.cpp` | `cByteBuffer` VarInt32 / VarInt64 exact round-trip, 5/10-byte caps, and shift-UB freedom |
| `bmc_http_lengths.cpp` | `cChunkedTEParser` chunk-size / RFC 9112 chunk-ext (`FormalKernels::IsHttpChunkExtChar`) & decimal `Content-Length` |
| `bmc_anvil_nbt_math.cpp` | `FormalKernels::ComputeAnvilLocalIndex`, `ComputeAnvilSaveSectors` (full `size_t` domain incl. `SIZE_MAX`), `CheckNbtArrayBounds` (`TAG_ByteArray` / `TAG_IntArray`) |
| `bmc_blockarea_math.cpp` | `FormalKernels::CheckBlockAreaDimensions`, `Crop`, `Expand`, and stride indexing over full 32-bit signed `int` domains |
| `bmc_geometry_math.cpp` | `FormalKernels::FastFloorDiv`, `ComputeCuboidVolume`, `InterpolateProbab`, `ToFixedPointInt` (`--floatbv`), and `cLineBlockTracer` coordinate bounds |

---

## Running Locally

Using the `cuberite-formal` Docker image (or local `tla2tools.jar` + `esbmc`):

```bash
./formal/run_formal.sh
```

Inside a container with `tla2tools.jar` and `esbmc` installed:

```bash
docker run --rm -v "$PWD:/src" cuberite-formal /src/formal/run_formal.sh
```
