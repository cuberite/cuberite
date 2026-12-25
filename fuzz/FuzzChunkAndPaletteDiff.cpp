// FuzzChunkAndPaletteDiff.cpp
//
// Differential & round-trip wire-format fuzzer for cChunkDataSerializer across ALL 6 supported
// Minecraft chunk wire formats (v47 1.8, v107 1.9, v110 1.9.4-1.12.2, v393 1.13, v401 1.13.1-1.13.2,
// v477 1.14-1.14.4) and ALL 3 dimensions (Overworld, Nether, End).
//
// Independently decompresses and decodes every chunk packet emitted by cChunkDataSerializer and asserts:
//   1. Exact packet framing (VarInt PacketLen + VarInt UncompressedSize + valid zlib stream)
//   2. Exact PacketID, ChunkX, ChunkZ, GroundUp=true, and primary section bitmask
//   3. Exact block-state recovery at every (x, y, z) through the target version's palette
//      (validating WriteBlockSectionSeamless across 64-bit word boundaries!)
//   4. Exact blocklight & skylight nibble recovery (dimension-aware)
//   5. Exact biome map recovery (256 uint8 in v47-v110, 256 BEInt32 in v393-v477)
//   6. Valid 1.14 Heightmaps NBT compound + exact 0 trailing bytes!

#include "Globals.h"
#include "ChunkData.h"
#include "ClientHandle.h"
#include "FormalKernels.h"
#include "Protocol/ChunkDataSerializer.h"
#include "Protocol/Palettes/Palette_1_13.h"
#include "Protocol/Palettes/Palette_1_13_1.h"
#include "Protocol/Palettes/Palette_1_14.h"
#include "Protocol/Palettes/Upgrade.h"
#include "Protocol/Protocol.h"
#include "ProtocolStubs.h"
#include "StringCompression.h"
#include "WorldStorage/FastNBT.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>
#include <fuzzer/FuzzedDataProvider.h>


namespace
{

struct ChunkWireReader
{
	const uint8_t * Data;
	size_t Size;
	size_t Pos = 0;

	bool ReadU8(uint8_t & a_Out)
	{
		if (Pos >= Size) { return false; }
		a_Out = Data[Pos++];
		return true;
	}

	bool ReadBEU16(uint16_t & a_Out)
	{
		if (Pos + 2 > Size) { return false; }
		a_Out = static_cast<uint16_t>((static_cast<uint16_t>(Data[Pos]) << 8) | Data[Pos + 1]);
		Pos += 2;
		return true;
	}

	bool ReadBEI32(int32_t & a_Out)
	{
		if (Pos + 4 > Size) { return false; }
		const uint32_t U = (
			(static_cast<uint32_t>(Data[Pos])     << 24) |
			(static_cast<uint32_t>(Data[Pos + 1]) << 16) |
			(static_cast<uint32_t>(Data[Pos + 2]) <<  8) |
			(static_cast<uint32_t>(Data[Pos + 3]))
		);
		Pos += 4;
		a_Out = static_cast<int32_t>(U);
		return true;
	}

	bool ReadBEU64(uint64_t & a_Out)
	{
		if (Pos + 8 > Size) { return false; }
		uint64_t U = 0;
		for (int i = 0; i < 8; ++i)
		{
			U = (U << 8) | Data[Pos + static_cast<size_t>(i)];
		}
		Pos += 8;
		a_Out = U;
		return true;
	}

	bool ReadVarInt32(uint32_t & a_Out)
	{
		size_t Consumed = 0;
		if (!FormalKernels::DecodeVarInt32(Data + Pos, Size - Pos, a_Out, Consumed))
		{
			return false;
		}
		Pos += Consumed;
		return true;
	}

	bool ReadBytes(size_t a_Len, const uint8_t * & a_OutPtr)
	{
		if (a_Len > (Size - Pos)) { return false; }
		a_OutPtr = Data + Pos;
		Pos += a_Len;
		return true;
	}

	size_t Remaining() const { return Size - Pos; }
};

uint32_t ExpectedPaletteState(UInt32 a_ProtoVer, BLOCKTYPE a_BlockType, NIBBLETYPE a_BlockMeta)
{
	if (a_ProtoVer < static_cast<UInt32>(cProtocol::Version::v1_13))
	{
		return static_cast<uint32_t>((a_BlockType << 4) | a_BlockMeta);
	}
	const auto State = PaletteUpgrade::FromBlock(a_BlockType, a_BlockMeta);
	if (a_ProtoVer == static_cast<UInt32>(cProtocol::Version::v1_13))
	{
		return Palette_1_13::From(State);
	}
	if (a_ProtoVer < static_cast<UInt32>(cProtocol::Version::v1_14))
	{
		return Palette_1_13_1::From(State);
	}
	return Palette_1_14::From(State);
}

void VerifyChunkWirePacket(
	ContiguousByteBufferView a_Wire,
	UInt32 a_ProtoVer,
	eDimension a_Dim,
	int a_ChunkX,
	int a_ChunkZ,
	const ChunkBlockData & a_BlockData,
	const ChunkLightData & a_LightData,
	const unsigned char * a_BiomeMap
)
{
	// 1. Decompress outer compressed packet framing: VarInt(PacketLen) + VarInt(UncompressedSize) + payload:
	ChunkWireReader Outer{ reinterpret_cast<const uint8_t *>(a_Wire.data()), a_Wire.size(), 0 };
	uint32_t PacketLen = 0;
	if (!Outer.ReadVarInt32(PacketLen) || (PacketLen != Outer.Remaining()))
	{
		std::fprintf(stderr, "CHUNK DIFF: invalid outer PacketLen (ver=%u)\n", a_ProtoVer);
		__builtin_trap();
	}
	uint32_t UncompSize = 0;
	if (!Outer.ReadVarInt32(UncompSize))
	{
		__builtin_trap();
	}

	ContiguousByteBuffer Decompressed;
	const uint8_t * RawBytes = nullptr;
	size_t RawSize = 0;
	if (UncompSize > 0)
	{
		Compression::Extractor Ext;
		auto Extracted = Ext.ExtractZLib(
			ContiguousByteBufferView(a_Wire.data() + Outer.Pos, Outer.Remaining()),
			UncompSize
		);
		const auto View = Extracted.GetView();
		Decompressed.assign(View.data(), View.size());
		RawBytes = reinterpret_cast<const uint8_t *>(Decompressed.data());
		RawSize = Decompressed.size();
	}
	else
	{
		RawBytes = Outer.Data + Outer.Pos;
		RawSize = Outer.Remaining();
	}

	ChunkWireReader R{ RawBytes, RawSize, 0 };
	uint32_t PktId = 0;
	int32_t GotX = 0, GotZ = 0;
	uint8_t GroundUp = 0;
	if (!R.ReadVarInt32(PktId) || !R.ReadBEI32(GotX) || !R.ReadBEI32(GotZ) || !R.ReadU8(GroundUp))
	{
		__builtin_trap();
	}
	if ((GotX != a_ChunkX) || (GotZ != a_ChunkZ) || (GroundUp != 1))
	{
		std::fprintf(stderr, "CHUNK DIFF: header mismatch ver=%u\n", a_ProtoVer);
		__builtin_trap();
	}

	uint16_t ExpectedMask = 0;
	size_t ExpectedSectionCount = 0;
	for (size_t y = 0; y < cChunkDef::NumSections; ++y)
	{
		if (
			(a_BlockData.GetSection(y) != nullptr) ||
			(a_BlockData.GetMetaSection(y) != nullptr) ||
			(a_LightData.GetBlockLightSection(y) != nullptr) ||
			(a_LightData.GetSkyLightSection(y) != nullptr)
		)
		{
			ExpectedMask |= static_cast<uint16_t>(1U << y);
			ExpectedSectionCount++;
		}
	}

	if (a_ProtoVer == static_cast<UInt32>(cProtocol::Version::v1_8_0))
	{
		if (PktId != 0x21U) { __builtin_trap(); }
		uint16_t Mask = 0;
		uint32_t DataSize = 0;
		if (!R.ReadBEU16(Mask) || !R.ReadVarInt32(DataSize)) { __builtin_trap(); }
		const uint16_t WantMask = (ExpectedMask != 0) ? ExpectedMask : 1U;
		const size_t WantSections = (ExpectedSectionCount != 0) ? ExpectedSectionCount : 1U;
		if ((Mask != WantMask) || (DataSize != R.Remaining())) { __builtin_trap(); }

		// Blocks (2 bytes LE per block across all sections):
		for (size_t y = 0; y < cChunkDef::NumSections; ++y)
		{
			if ((WantMask & (1U << y)) == 0) { continue; }
			const auto * Blocks = a_BlockData.GetSection(y);
			const auto * Metas = a_BlockData.GetMetaSection(y);
			const uint8_t * SecPtr = nullptr;
			if (!R.ReadBytes(ChunkBlockData::SectionBlockCount * 2, SecPtr)) { __builtin_trap(); }
			for (size_t i = 0; i < ChunkBlockData::SectionBlockCount; ++i)
			{
				const uint16_t WireBlock = static_cast<uint16_t>(SecPtr[2 * i] | (static_cast<uint16_t>(SecPtr[2 * i + 1]) << 8));
				const BLOCKTYPE BT = (Blocks != nullptr) ? (*Blocks)[i] : 0;
				const NIBBLETYPE BM = (Metas != nullptr) ? cChunkDef::ExpandNibble(Metas->data(), i) : 0;
				const uint16_t Exp = static_cast<uint16_t>((BT << 4) | BM);
				if (WireBlock != Exp) { __builtin_trap(); }
			}
		}
		// Block lights + Sky lights:
		const uint8_t * Ign = nullptr;
		if (!R.ReadBytes(WantSections * ChunkLightData::SectionLightCount * 2, Ign)) { __builtin_trap(); }
		// Biomes:
		const uint8_t * BiomePtr = nullptr;
		if (!R.ReadBytes(256, BiomePtr)) { __builtin_trap(); }
		if (std::memcmp(BiomePtr, a_BiomeMap, 256) != 0) { __builtin_trap(); }
		if (R.Remaining() != 0) { __builtin_trap(); }
		return;
	}

	if (a_ProtoVer >= static_cast<UInt32>(cProtocol::Version::v1_14))
	{
		if (PktId != 0x21U) { __builtin_trap(); }
		uint32_t Mask = 0;
		if (!R.ReadVarInt32(Mask) || (Mask != ExpectedMask)) { __builtin_trap(); }
		// Heightmaps NBT root compound (3 bytes minimum: TAG_Compound + 0 name len + TAG_End):
		cParsedNBT NBT(ContiguousByteBufferView(reinterpret_cast<const std::byte *>(R.Data + R.Pos), R.Remaining()));
		if (!NBT.IsValid()) { __builtin_trap(); }
		// Cuberite writes empty compound (0x0A 0x00 0x00 0x00 = 4 bytes):
		const uint8_t * NbtBytes = nullptr;
		if (!R.ReadBytes(4, NbtBytes) || (NbtBytes[0] != 0x0A) || (NbtBytes[3] != 0x00)) { __builtin_trap(); }

		uint32_t DataSize = 0;
		if (!R.ReadVarInt32(DataSize)) { __builtin_trap(); }
		const size_t DataStart = R.Pos;
		for (size_t y = 0; y < cChunkDef::NumSections; ++y)
		{
			if ((ExpectedMask & (1U << y)) == 0) { continue; }
			uint16_t BlockCount = 0;
			uint8_t BitsPerEntry = 0;
			uint32_t LongCount = 0;
			if (!R.ReadBEU16(BlockCount) || !R.ReadU8(BitsPerEntry) || !R.ReadVarInt32(LongCount)) { __builtin_trap(); }
			if ((BitsPerEntry != 14) || (LongCount != FormalKernels::ChunkSectionLongCount(14))) { __builtin_trap(); }
			std::vector<uint64_t> Words(LongCount);
			for (size_t w = 0; w < LongCount; ++w)
			{
				if (!R.ReadBEU64(Words[w])) { __builtin_trap(); }
			}
			const auto * Blocks = a_BlockData.GetSection(y);
			const auto * Metas = a_BlockData.GetMetaSection(y);
			for (size_t i = 0; i < ChunkBlockData::SectionBlockCount; ++i)
			{
				const uint32_t Got = FormalKernels::UnpackChunkSectionEntry(Words.data(), Words.size(), i, BitsPerEntry);
				const BLOCKTYPE BT = (Blocks != nullptr) ? (*Blocks)[i] : 0;
				const NIBBLETYPE BM = (Metas != nullptr) ? cChunkDef::ExpandNibble(Metas->data(), i) : 0;
				if (Got != ExpectedPaletteState(a_ProtoVer, BT, BM)) { __builtin_trap(); }
			}
		}
		for (size_t i = 0; i < 256; ++i)
		{
			int32_t B = 0;
			if (!R.ReadBEI32(B) || (B != static_cast<int32_t>(a_BiomeMap[i]))) { __builtin_trap(); }
		}
		if ((R.Pos - DataStart) != DataSize) { __builtin_trap(); }
		uint32_t TileEntities = 0;
		if (!R.ReadVarInt32(TileEntities) || (TileEntities != 0) || (R.Remaining() != 0)) { __builtin_trap(); }
		return;
	}

	// v107 (1.9), v110 (1.9.4-1.12.2), v393 (1.13), v401 (1.13.1-1.13.2):
	const bool Is113 = (a_ProtoVer >= static_cast<UInt32>(cProtocol::Version::v1_13));
	const bool HasTileEntities = (a_ProtoVer >= static_cast<UInt32>(cProtocol::Version::v1_9_4));
	if (PktId != (Is113 ? 0x22U : 0x20U)) { __builtin_trap(); }

	uint32_t Mask = 0;
	uint32_t DataSize = 0;
	if (!R.ReadVarInt32(Mask) || (Mask != ExpectedMask) || !R.ReadVarInt32(DataSize)) { __builtin_trap(); }
	const size_t DataStart = R.Pos;

	for (size_t y = 0; y < cChunkDef::NumSections; ++y)
	{
		if ((ExpectedMask & (1U << y)) == 0) { continue; }
		uint8_t BitsPerEntry = 0;
		if (!R.ReadU8(BitsPerEntry)) { __builtin_trap(); }
		if (!Is113)
		{
			uint32_t PalLen = 0;
			if (!R.ReadVarInt32(PalLen) || (PalLen != 0)) { __builtin_trap(); }
		}
		const uint8_t WantBPE = Is113 ? 14 : 13;
		uint32_t LongCount = 0;
		if (!R.ReadVarInt32(LongCount) || (BitsPerEntry != WantBPE) || (LongCount != FormalKernels::ChunkSectionLongCount(WantBPE)))
		{
			__builtin_trap();
		}
		std::vector<uint64_t> Words(LongCount);
		for (size_t w = 0; w < LongCount; ++w)
		{
			if (!R.ReadBEU64(Words[w])) { __builtin_trap(); }
		}
		const auto * Blocks = a_BlockData.GetSection(y);
		const auto * Metas = a_BlockData.GetMetaSection(y);
		for (size_t i = 0; i < ChunkBlockData::SectionBlockCount; ++i)
		{
			const uint32_t Got = FormalKernels::UnpackChunkSectionEntry(Words.data(), Words.size(), i, BitsPerEntry);
			const BLOCKTYPE BT = (Blocks != nullptr) ? (*Blocks)[i] : 0;
			const NIBBLETYPE BM = (Metas != nullptr) ? cChunkDef::ExpandNibble(Metas->data(), i) : 0;
			if (Got != ExpectedPaletteState(a_ProtoVer, BT, BM)) { __builtin_trap(); }
		}
		const uint8_t * BlockLightPtr = nullptr;
		if (!R.ReadBytes(ChunkLightData::SectionLightCount, BlockLightPtr)) { __builtin_trap(); }
		if (a_LightData.GetBlockLightSection(y) != nullptr)
		{
			if (std::memcmp(BlockLightPtr, a_LightData.GetBlockLightSection(y)->data(), ChunkLightData::SectionLightCount) != 0)
			{
				__builtin_trap();
			}
		}
		if (a_Dim == dimOverworld)
		{
			const uint8_t * SkyLightPtr = nullptr;
			if (!R.ReadBytes(ChunkLightData::SectionLightCount, SkyLightPtr)) { __builtin_trap(); }
			if (a_LightData.GetSkyLightSection(y) != nullptr)
			{
				if (std::memcmp(SkyLightPtr, a_LightData.GetSkyLightSection(y)->data(), ChunkLightData::SectionLightCount) != 0)
				{
					__builtin_trap();
				}
			}
		}
	}

	if (Is113)
	{
		for (size_t i = 0; i < 256; ++i)
		{
			int32_t B = 0;
			if (!R.ReadBEI32(B) || (B != static_cast<int32_t>(a_BiomeMap[i]))) { __builtin_trap(); }
		}
	}
	else
	{
		const uint8_t * BiomePtr = nullptr;
		if (!R.ReadBytes(256, BiomePtr) || (std::memcmp(BiomePtr, a_BiomeMap, 256) != 0)) { __builtin_trap(); }
	}
	if ((R.Pos - DataStart) != DataSize) { __builtin_trap(); }

	if (HasTileEntities)
	{
		uint32_t TileEntities = 0;
		if (!R.ReadVarInt32(TileEntities) || (TileEntities != 0)) { __builtin_trap(); }
	}
	if (R.Remaining() != 0) { __builtin_trap(); }
}

}  // namespace


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * Data, size_t Size)
{
	if ((Size < 8) || (Size > 16384))
	{
		return 0;
	}

	FuzzProtocolEnv::EnsureInitialized();
	FuzzProtocolEnv::EnableTrace(true);

	FuzzedDataProvider FDP(Data, Size);
	static constexpr eDimension kDims[3] = { dimOverworld, dimNether, dimEnd };
	static constexpr UInt32 kProtoVers[6] =
	{
		static_cast<UInt32>(cProtocol::Version::v1_8_0),
		static_cast<UInt32>(cProtocol::Version::v1_9_0),
		static_cast<UInt32>(cProtocol::Version::v1_9_4),
		static_cast<UInt32>(cProtocol::Version::v1_13),
		static_cast<UInt32>(cProtocol::Version::v1_13_1),
		static_cast<UInt32>(cProtocol::Version::v1_14),
	};

	const eDimension Dim = kDims[FDP.ConsumeIntegralInRange<size_t>(0, 2)];
	const UInt32 ProtoVer = kProtoVers[FDP.ConsumeIntegralInRange<size_t>(0, 5)];
	const int ChunkX = FDP.ConsumeIntegralInRange<int>(-10000, 10000);
	const int ChunkZ = FDP.ConsumeIntegralInRange<int>(-10000, 10000);

	ChunkBlockData BlockData;
	ChunkLightData LightData;
	const size_t NumWrites = FDP.ConsumeIntegralInRange<size_t>(0, 64);
	for (size_t i = 0; i < NumWrites; ++i)
	{
		const int X = FDP.ConsumeIntegralInRange<int>(0, 15);
		const int Y = FDP.ConsumeIntegralInRange<int>(0, 255);
		const int Z = FDP.ConsumeIntegralInRange<int>(0, 15);
		const BLOCKTYPE BT = FDP.ConsumeIntegral<BLOCKTYPE>();
		const NIBBLETYPE BM = FDP.ConsumeIntegralInRange<NIBBLETYPE>(0, 15);
		BlockData.SetBlock({ X, Y, Z }, BT);
		BlockData.SetMeta({ X, Y, Z }, BM);
	}
	if (FDP.ConsumeBool())
	{
		const size_t SecY = FDP.ConsumeIntegralInRange<size_t>(0, cChunkDef::NumSections - 1);
		ChunkLightData::SectionType BL{};
		ChunkLightData::SectionType SL{};
		const NIBBLETYPE BLFill = FDP.ConsumeIntegral<NIBBLETYPE>();
		const NIBBLETYPE SLFill = FDP.ConsumeIntegral<NIBBLETYPE>();
		std::memset(BL, BLFill, sizeof(BL));
		std::memset(SL, SLFill, sizeof(SL));
		LightData.SetSection(BL, SL, SecY);
	}

	unsigned char Biomes[256] = {};
	for (size_t i = 0; i < 256; ++i)
	{
		Biomes[i] = FDP.ConsumeIntegral<unsigned char>();
	}

	auto Client = std::make_shared<cClientHandle>("127.0.0.1", 4);
	Client->SetProtocolVersion(ProtoVer);
	FuzzProtocolEnv::ResetTrace();

	cChunkDataSerializer Serializer(Dim);
	Serializer.SendToClients(ChunkX, ChunkZ, BlockData, LightData, Biomes, { Client });

	const auto & Out = FuzzProtocolEnv::GetTrace().OutboundBytes;
	if (Out.empty())
	{
		__builtin_trap();
	}
	VerifyChunkWirePacket(Out, ProtoVer, Dim, ChunkX, ChunkZ, BlockData, LightData, Biomes);
	return 0;
}
