# Cuberite Formal Verification Suite

This directory contains lightweight formal verification models targeting Cuberite's two highest-impact bug classes:

1. **Cross-thread lifecycle, teardown, and lock-ordering bugs (`formal/tla/`)** — exhaustively model-checked with **TLA+ / TLC**.
2. **Pure parsing and arithmetic edge-case bugs (`formal/bmc/`)** — SMT-verified over full bit-vector and IEEE-754 floating-point domains with **ESBMC**. Shared pure kernels live in [`src/FormalKernels.h`](../src/FormalKernels.h) and are directly called by production `src/` (`BlockArea.cpp`, `ByteBuffer.cpp`, `Cuboid.cpp`, `ProbabDistrib.cpp`, `Protocol/ChunkDataSerializer.cpp`, `Protocol/Packetizer.cpp`, `Protocol/Protocol_1_8.cpp`, `HTTP/EnvelopeParser.cpp`, `HTTP/TransferEncodingParser.cpp`, `WorldStorage/FastNBT.cpp`, and `WorldStorage/WSSAnvil.cpp`).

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
| `ProtocolStateMachine.tla` | Minecraft handshake/login/encryption/compression/Forge FML\|HS/Play state machine & `cPacketizer` overflow framing | `NoPreAuthPlayPacket`, `ForgePhaseOrderInvariant`, `StrictCryptoBarrier`, `StrictCompressionBarrier`, `NoPartialPacketDesync`, `PlayRequiresAuthAndPlayer`, `CHECK_DEADLOCK TRUE` |
| `ItemNonDuplication.tla` | Strict in-memory survival item conservation outside explicit Sources (`mintedItems`) and Sinks (`burnedItems`) across players, shared breakable/explodable chests, horse/minecart death + open window, competing hoppers, world pickups, enchanting tables, crafting output paint/double-click, player disconnect, and Lua hooks (`HOOK_HOPPER_PULLING_ITEM`, `HOOK_HOPPER_PUSHING_ITEM`) | `NoNegativeCounts`, `NoItemDuplication`, `ExactConservation`, `NoStaleEnchantOption`, `NoWriteToReadOnlyOutput`, `CHECK_DEADLOCK TRUE` |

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
| `bmc_position64.cpp` | `FormalKernels::PackPosition64_1_8`/`UnpackPosition64_1_8` & `PackPosition64_1_14`/`UnpackPosition64_1_14` exact bijections over full 26/12/26-bit domains |
| `bmc_chunk_bitpack.cpp` | `FormalKernels::ChunkSectionLongCount`, `PackChunkSectionStep`, `UnpackChunkSectionEntry` across 64-bit word boundaries (`BitsPerEntry` 4..14) |
| `bmc_protocol_framing.cpp` | `FormalKernels::CheckCompressedPacketBounds` (`PacketLen`, `NumBytesRead`, `UncompressedSize <= 2 MiB`) |
| `bmc_byte_angle.cpp` | `FormalKernels::ToByteAngle` (`--floatbv`) UB-freedom for all IEEE-754 doubles (including `NaN`, `+/-Inf`, extremes) |
| `bmc_item_conservation.cpp` | Zero-copy templated `ItemTransferKernels` directly instantiated by production (`SlotArea`, `Window`, `HopperEntity`, `Pickup`, `OwnedItem`) — 12 ESBMC proofs (`TransferMove`, `TransferSwap`, `TransferDistributePaint`, `TransferPickupClaim`, `ValidateEnchantTransaction`, `TransferShiftClick`, `TransferDoubleClick`, `TransferHopperPush`, `TransferTransform`, `TransferNumberSwap`, `TransferAnvilShiftClick`, `TransferRightClickHalf`) |

---

## Running Locally

Build the pinned Docker image from [`formal/Dockerfile`](Dockerfile) (or use local `tla2tools.jar` + `esbmc`):

```bash
docker build -t cuberite-formal -f formal/Dockerfile .
docker run --rm -v "$PWD:/src" cuberite-formal /src/formal/run_formal.sh
```

Or run directly on a host with `tla2tools.jar` and `esbmc` installed:

```bash
./formal/run_formal.sh
```
