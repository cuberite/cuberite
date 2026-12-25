
// FormalKernels.h

// Pure, self-contained arithmetic and parsing kernels shared between Cuberite production code
// and Bounded Model Checking harnesses in the formal bmc directory (eliminating shadow-copy drift).

#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>





namespace FormalKernels
{
	/** Maximum block count permitted in a single cBlockArea (64M blocks). */
	static constexpr uint64_t MAX_BLOCK_AREA_VOLUME = 64ULL * 1024ULL * 1024ULL;

	/** Anvil MCA chunk header length in bytes (4-byte length + 1-byte compression type). */
	static constexpr size_t MCA_CHUNK_HEADER_LENGTH = 5;

	/** Maximum payload size in bytes that fits in a 255-sector (1-byte header field) MCA chunk. */
	static constexpr size_t MCA_MAX_SAVE_DATA_SIZE = (255U * 4096U) - MCA_CHUNK_HEADER_LENGTH;

	/** Maximum allowed uncompressed Minecraft protocol packet payload size (2 MiB). */
	static constexpr uint32_t MAX_UNCOMPRESSED_PACKET_SIZE = 2U * 1024U * 1024U;

	/** Position64 bitfield constants (26-bit signed X and Z, 12-bit signed Y). */
	static constexpr uint32_t POS_MASK_XZ = 0x03ffffffU;
	static constexpr uint32_t POS_MASK_Y  = 0x0fffU;
	static constexpr uint32_t POS_SIGN_XZ = 0x02000000U;
	static constexpr uint32_t POS_SIGN_Y  = 0x0800U;
	static constexpr int32_t  POS_NEG_OFFSET_XZ = 0x04000000;
	static constexpr int32_t  POS_NEG_OFFSET_Y  = 0x01000;
	static constexpr int32_t  POS_MIN_XZ = -33554432;
	static constexpr int32_t  POS_MAX_XZ = 33554431;
	static constexpr int32_t  POS_MIN_Y  = -2048;
	static constexpr int32_t  POS_MAX_Y  = 2047;





	/** Floor division matching FAST_FLOOR_DIV for any signed int a_X and positive divisor a_Div. */
	inline int FastFloorDiv(int a_X, int a_Div)
	{
		return (a_X < 0) ? (((a_X + 1) / a_Div) - 1) : (a_X / a_Div);
	}





	/** Computes the block volume of an inclusive integer cuboid, saturating at INT_MAX on overflow. */
	inline int ComputeCuboidVolume(int a_P1X, int a_P1Y, int a_P1Z, int a_P2X, int a_P2Y, int a_P2Z)
	{
		auto Abs64 = [](int64_t a_Val) -> int64_t
		{
			return (a_Val >= 0) ? a_Val : -a_Val;
		};
		const int64_t DifX = Abs64(static_cast<int64_t>(a_P2X) - static_cast<int64_t>(a_P1X)) + 1;
		const int64_t DifY = Abs64(static_cast<int64_t>(a_P2Y) - static_cast<int64_t>(a_P1Y)) + 1;
		const int64_t DifZ = Abs64(static_cast<int64_t>(a_P2Z) - static_cast<int64_t>(a_P1Z)) + 1;
		static constexpr int64_t MaxInt = std::numeric_limits<int>::max();
		if ((DifX > MaxInt) || (DifY > MaxInt) || (DifZ > MaxInt))
		{
			return std::numeric_limits<int>::max();
		}
		const int64_t XY = DifX * DifY;
		if ((XY > MaxInt) || ((DifZ > 0) && (XY > (MaxInt / DifZ))))
		{
			return std::numeric_limits<int>::max();
		}
		return static_cast<int>(XY * DifZ);
	}





	/** Overflow-safe exact integer linear interpolation for cProbabDistrib::MapValue across the full unrestricted int domain.
	Bit-for-bit identical across GCC, Clang, and MSVC without floating-point rounding or __int128. */
	inline int InterpolateProbab(int a_LoProb, int a_HiProb, int a_LoVal, int a_HiVal, int a_OrigVal)
	{
		int64_t ProbDif = static_cast<int64_t>(a_HiProb) - static_cast<int64_t>(a_LoProb);
		ProbDif = (ProbDif != 0) ? ProbDif : 1;
		const int64_t ValueDif = static_cast<int64_t>(a_HiVal) - static_cast<int64_t>(a_LoVal);
		const int64_t Offset = static_cast<int64_t>(a_OrigVal) - static_cast<int64_t>(a_LoProb);

		static constexpr int64_t MinInt = std::numeric_limits<int>::min();
		static constexpr int64_t MaxInt = std::numeric_limits<int>::max();

		// Each magnitude is at most 2^32 - 1, so UOff * UVal <= (2^32 - 1)^2 < UINT64_MAX (exact, overflow-free):
		const uint64_t UOff = (Offset < 0) ? static_cast<uint64_t>(-Offset) : static_cast<uint64_t>(Offset);
		const uint64_t UVal = (ValueDif < 0) ? static_cast<uint64_t>(-ValueDif) : static_cast<uint64_t>(ValueDif);
		const uint64_t UDiv = (ProbDif < 0) ? static_cast<uint64_t>(-ProbDif) : static_cast<uint64_t>(ProbDif);
		const bool Neg = ((Offset < 0) != (ValueDif < 0)) != (ProbDif < 0);
		const uint64_t Mag = (UOff * UVal) / UDiv;

		if (Neg)
		{
			const uint64_t RoomDown = static_cast<uint64_t>(static_cast<int64_t>(a_LoVal) - MinInt);
			if (Mag >= RoomDown)
			{
				return std::numeric_limits<int>::min();
			}
			return static_cast<int>(static_cast<int64_t>(a_LoVal) - static_cast<int64_t>(Mag));
		}

		const uint64_t RoomUp = static_cast<uint64_t>(MaxInt - static_cast<int64_t>(a_LoVal));
		if (Mag >= RoomUp)
		{
			return std::numeric_limits<int>::max();
		}
		return static_cast<int>(static_cast<int64_t>(a_LoVal) + static_cast<int64_t>(Mag));
	}





	/** Converts a world coordinate double into Minecraft's 27.5 fixed-point Int32 without UB or double overflow. */
	inline int32_t ToFixedPointInt(double a_Value)
	{
		if (!std::isfinite(a_Value))
		{
			return 0;
		}
		// Check bounds BEFORE multiplying by 32.0 so huge finite doubles cannot overflow IEEE-754 double or Int32:
		static constexpr double MinFPArg = -67108864.0;      // INT32_MIN / 32.0 (exact)
		static constexpr double MaxFPArg = 67108863.96875;   // INT32_MAX / 32.0 (exact)
		if (a_Value <= MinFPArg)
		{
			return std::numeric_limits<int32_t>::min();
		}
		if (a_Value >= MaxFPArg)
		{
			return std::numeric_limits<int32_t>::max();
		}
		return static_cast<int32_t>(a_Value * 32.0);
	}





	/** Validates cBlockArea dimensions and computes their volume without signed or unsigned overflow. */
	inline bool CheckBlockAreaDimensions(int a_SizeX, int a_SizeY, int a_SizeZ, size_t & a_OutVolume)
	{
		if ((a_SizeX <= 0) || (a_SizeY <= 0) || (a_SizeZ <= 0))
		{
			return false;
		}
		const uint64_t UX = static_cast<uint64_t>(a_SizeX);
		const uint64_t UY = static_cast<uint64_t>(a_SizeY);
		const uint64_t UZ = static_cast<uint64_t>(a_SizeZ);
		if ((UX > MAX_BLOCK_AREA_VOLUME) || (UY > MAX_BLOCK_AREA_VOLUME) || (UZ > MAX_BLOCK_AREA_VOLUME))
		{
			return false;
		}
		// Both UX and UY are <= 2^26, so UX * UY <= 2^52 (cannot overflow uint64_t).
		// Likewise once XY <= 2^26 and UZ <= 2^26, XY * UZ <= 2^52 (cannot overflow uint64_t).
		const uint64_t XY = UX * UY;
		if ((XY > MAX_BLOCK_AREA_VOLUME) || ((XY * UZ) > MAX_BLOCK_AREA_VOLUME))
		{
			return false;
		}
		a_OutVolume = static_cast<size_t>(XY * UZ);
		return true;
	}





	/** Returns true if a_Ch is an RFC 9110 section 5.6.2 HTTP token character (tchar). */
	inline bool IsHttpTokenChar(unsigned char a_Ch)
	{
		if (((a_Ch >= 'a') && (a_Ch <= 'z')) || ((a_Ch >= 'A') && (a_Ch <= 'Z')) || ((a_Ch >= '0') && (a_Ch <= '9')))
		{
			return true;
		}
		switch (a_Ch)
		{
			case '!': case '#': case '$': case '%': case '&': case '\'': case '*':
			case '+': case '-': case '.': case '^': case '_': case '`': case '|': case '~':
			{
				return true;
			}
			default:
			{
				return false;
			}
		}
	}





	/** Returns true if a_Ch is permitted in an RFC 9112 section 7.1.1 chunk extension body (token, BWS, or quoted-string qdtext or quoted-pair, excluding CTLs, CR, LF, and NUL). */
	inline bool IsHttpChunkExtChar(unsigned char a_Ch)
	{
		return ((a_Ch == '\t') || ((a_Ch >= 0x20U) && (a_Ch != 0x7FU)));
	}





	/** Computes the [0, 1023] MCA header table index for arbitrary 32-bit signed chunk coordinates. */
	inline int ComputeAnvilLocalIndex(int a_ChunkX, int a_ChunkZ)
	{
		int LocalX = a_ChunkX % 32;
		if (LocalX < 0)
		{
			LocalX = 32 + LocalX;
		}
		int LocalZ = a_ChunkZ % 32;
		if (LocalZ < 0)
		{
			LocalZ = 32 + LocalZ;
		}
		return LocalX + 32 * LocalZ;
	}





	/** Computes the 1..255 MCA sector count for a_DataSize without size_t addition wraparound. */
	inline bool ComputeAnvilSaveSectors(size_t a_DataSize, size_t & a_OutSectors)
	{
		if (a_DataSize > MCA_MAX_SAVE_DATA_SIZE)
		{
			return false;
		}
		a_OutSectors = (a_DataSize + MCA_CHUNK_HEADER_LENGTH + 4095U) / 4096U;
		return true;
	}





	/** Checks that a_RawCount elements of size a_ElemSize fit in [a_Pos, a_BufSize] without overflow. */
	inline bool CheckNbtArrayBounds(size_t a_Pos, size_t a_BufSize, int32_t a_RawCount, size_t a_ElemSize, size_t & a_OutByteLen)
	{
		if ((a_RawCount < 0) || (a_ElemSize == 0) || (a_Pos > a_BufSize))
		{
			return false;
		}
		const size_t Count = static_cast<size_t>(a_RawCount);
		const size_t Remaining = a_BufSize - a_Pos;
		if (Count > (Remaining / a_ElemSize))
		{
			return false;
		}
		a_OutByteLen = Count * a_ElemSize;
		return true;
	}





	/** Converts an entity angle in degrees to Minecraft's signed 8-bit wire angle (255 / 360) without UB. */
	inline int8_t ToByteAngle(double a_Angle)
	{
		const double Wrapped = std::isfinite(a_Angle) ? std::fmod(a_Angle, 360.0) : 0.0;
		const int32_t Scaled = static_cast<int32_t>(Wrapped * 255.0 / 360.0);
		return static_cast<int8_t>(static_cast<uint8_t>(Scaled & 0xFF));
	}





	/** Packs block coordinates into Minecraft 1.8-1.13 Position64 format (X:26, Y:12, Z:26). */
	inline uint64_t PackPosition64_1_8(int32_t a_BlockX, int32_t a_BlockY, int32_t a_BlockZ)
	{
		return (
			((static_cast<uint64_t>(static_cast<uint32_t>(a_BlockX)) & POS_MASK_XZ) << 38U) |
			((static_cast<uint64_t>(static_cast<uint32_t>(a_BlockY)) & POS_MASK_Y)  << 26U) |
			(static_cast<uint64_t>(static_cast<uint32_t>(a_BlockZ))  & POS_MASK_XZ)
		);
	}





	/** Unpacks Minecraft 1.8-1.13 Position64 (X:26, Y:12, Z:26) into signed block coordinates without shift UB. */
	inline void UnpackPosition64_1_8(uint64_t a_Value, int32_t & a_BlockX, int32_t & a_BlockY, int32_t & a_BlockZ)
	{
		const uint32_t RawX = static_cast<uint32_t>((a_Value >> 38U) & POS_MASK_XZ);
		const uint32_t RawY = static_cast<uint32_t>((a_Value >> 26U) & POS_MASK_Y);
		const uint32_t RawZ = static_cast<uint32_t>(a_Value & POS_MASK_XZ);
		a_BlockX = ((RawX & POS_SIGN_XZ) == 0U) ? static_cast<int32_t>(RawX) : (static_cast<int32_t>(RawX) - POS_NEG_OFFSET_XZ);
		a_BlockY = ((RawY & POS_SIGN_Y)  == 0U) ? static_cast<int32_t>(RawY) : (static_cast<int32_t>(RawY) - POS_NEG_OFFSET_Y);
		a_BlockZ = ((RawZ & POS_SIGN_XZ) == 0U) ? static_cast<int32_t>(RawZ) : (static_cast<int32_t>(RawZ) - POS_NEG_OFFSET_XZ);
	}





	/** Packs block coordinates into Minecraft 1.14+ Position64 format (X:26, Z:26, Y:12). */
	inline uint64_t PackPosition64_1_14(int32_t a_BlockX, int32_t a_BlockY, int32_t a_BlockZ)
	{
		return (
			((static_cast<uint64_t>(static_cast<uint32_t>(a_BlockX)) & POS_MASK_XZ) << 38U) |
			((static_cast<uint64_t>(static_cast<uint32_t>(a_BlockZ)) & POS_MASK_XZ) << 12U) |
			(static_cast<uint64_t>(static_cast<uint32_t>(a_BlockY))  & POS_MASK_Y)
		);
	}





	/** Unpacks Minecraft 1.14+ Position64 (X:26, Z:26, Y:12) into signed block coordinates without shift UB. */
	inline void UnpackPosition64_1_14(uint64_t a_Value, int32_t & a_BlockX, int32_t & a_BlockY, int32_t & a_BlockZ)
	{
		const uint32_t RawX = static_cast<uint32_t>((a_Value >> 38U) & POS_MASK_XZ);
		const uint32_t RawZ = static_cast<uint32_t>((a_Value >> 12U) & POS_MASK_XZ);
		const uint32_t RawY = static_cast<uint32_t>(a_Value & POS_MASK_Y);
		a_BlockX = ((RawX & POS_SIGN_XZ) == 0U) ? static_cast<int32_t>(RawX) : (static_cast<int32_t>(RawX) - POS_NEG_OFFSET_XZ);
		a_BlockY = ((RawY & POS_SIGN_Y)  == 0U) ? static_cast<int32_t>(RawY) : (static_cast<int32_t>(RawY) - POS_NEG_OFFSET_Y);
		a_BlockZ = ((RawZ & POS_SIGN_XZ) == 0U) ? static_cast<int32_t>(RawZ) : (static_cast<int32_t>(RawZ) - POS_NEG_OFFSET_XZ);
	}





	/** Validates compressed Minecraft packet framing (PacketLen > NumBytesRead and UncompressedSize <= 2 MiB). */
	inline bool CheckCompressedPacketBounds(
		uint32_t a_PacketLen,
		uint32_t a_NumBytesRead,
		uint32_t a_UncompressedSize,
		uint32_t & a_OutPayloadLen
	)
	{
		if ((a_PacketLen <= a_NumBytesRead) || (a_UncompressedSize > MAX_UNCOMPRESSED_PACKET_SIZE))
		{
			return false;
		}
		a_OutPayloadLen = a_PacketLen - a_NumBytesRead;
		return true;
	}





	/** Returns the number of 64-bit longs required to seamlessly pack 4096 entries of a_BitsPerEntry bits. */
	inline size_t ChunkSectionLongCount(uint8_t a_BitsPerEntry)
	{
		return (4096U * static_cast<size_t>(a_BitsPerEntry)) / 64U;
	}





	/** Advances seamless 64-bit word-straddling chunk bit-packing by one entry.
	Returns true and stores the completed 64-bit word in a_OutFlushedWord when a word boundary is reached. */
	inline bool PackChunkSectionStep(
		uint32_t a_Value,
		uint8_t a_BitsPerEntry,
		uint64_t & a_Buffer,
		unsigned char & a_BitIndex,
		uint64_t & a_OutFlushedWord
	)
	{
		a_Buffer |= static_cast<uint64_t>(a_Value) << a_BitIndex;
		const int Remaining = static_cast<int>(a_BitsPerEntry) - (64 - static_cast<int>(a_BitIndex));
		if (Remaining >= 0)
		{
			a_OutFlushedWord = a_Buffer;
			const unsigned int Written = static_cast<unsigned int>(a_BitsPerEntry) - static_cast<unsigned int>(Remaining);
			a_Buffer = (Written < 32U) ? static_cast<uint64_t>(a_Value >> Written) : 0ULL;
			a_BitIndex = static_cast<unsigned char>(Remaining);
			return true;
		}
		a_BitIndex = static_cast<unsigned char>(a_BitIndex + a_BitsPerEntry);
		return false;
	}





	/** Unpacks entry a_Index from a seamless 64-bit word-straddling chunk section array. */
	inline uint32_t UnpackChunkSectionEntry(
		const uint64_t * a_Words,
		size_t a_WordCount,
		size_t a_Index,
		uint8_t a_BitsPerEntry
	)
	{
		const size_t BitStart = a_Index * static_cast<size_t>(a_BitsPerEntry);
		const size_t WordIdx = BitStart / 64U;
		const unsigned int BitOffset = static_cast<unsigned int>(BitStart % 64U);
		if (WordIdx >= a_WordCount)
		{
			return 0U;
		}
		const uint64_t Mask = (1ULL << a_BitsPerEntry) - 1ULL;
		uint64_t Val = a_Words[WordIdx] >> BitOffset;
		if ((BitOffset + a_BitsPerEntry) > 64U)
		{
			if ((WordIdx + 1U) < a_WordCount)
			{
				Val |= a_Words[WordIdx + 1U] << (64U - BitOffset);
			}
		}
		return static_cast<uint32_t>(Val & Mask);
	}





	/** Encodes a 32-bit unsigned integer into 1..5 Minecraft VarInt bytes. */
	inline size_t EncodeVarInt32(uint32_t a_Value, uint8_t a_Out[5])
	{
		size_t Pos = 0;
		do
		{
			a_Out[Pos] = static_cast<uint8_t>((a_Value & 0x7FU) | ((a_Value > 0x7FU) ? 0x80U : 0x00U));
			a_Value >>= 7U;
			Pos++;
		} while (a_Value > 0U);
		return Pos;
	}





	/** Decodes a 32-bit Minecraft VarInt (1..5 bytes) without shift UB. */
	inline bool DecodeVarInt32(const uint8_t * a_Buf, size_t a_Len, uint32_t & a_OutValue, size_t & a_OutConsumed)
	{
		uint32_t Value = 0;
		size_t Shift = 0;
		size_t Idx = 0;
		uint8_t CurrentByte = 0;
		do
		{
			if ((Shift >= 32U) || (Idx >= a_Len))
			{
				return false;
			}
			CurrentByte = a_Buf[Idx++];
			Value |= (static_cast<uint32_t>(CurrentByte & 0x7FU) << Shift);
			Shift += 7U;
		} while ((CurrentByte & 0x80U) != 0U);
		a_OutValue = Value;
		a_OutConsumed = Idx;
		return true;
	}





	/** Encodes a 64-bit unsigned integer into 1..10 Minecraft VarInt bytes. */
	inline size_t EncodeVarInt64(uint64_t a_Value, uint8_t a_Out[10])
	{
		size_t Pos = 0;
		do
		{
			a_Out[Pos] = static_cast<uint8_t>((a_Value & 0x7FU) | ((a_Value > 0x7FU) ? 0x80U : 0x00U));
			a_Value >>= 7U;
			Pos++;
		} while (a_Value > 0U);
		return Pos;
	}





	/** Decodes a 64-bit Minecraft VarInt (1..10 bytes) without shift UB. */
	inline bool DecodeVarInt64(const uint8_t * a_Buf, size_t a_Len, uint64_t & a_OutValue, size_t & a_OutConsumed)
	{
		uint64_t Value = 0;
		size_t Shift = 0;
		size_t Idx = 0;
		uint8_t CurrentByte = 0;
		do
		{
			if ((Shift >= 64U) || (Idx >= a_Len))
			{
				return false;
			}
			CurrentByte = a_Buf[Idx++];
			Value |= (static_cast<uint64_t>(CurrentByte & 0x7FU) << Shift);
			Shift += 7U;
		} while ((CurrentByte & 0x80U) != 0U);
		a_OutValue = Value;
		a_OutConsumed = Idx;
		return true;
	}
}  // namespace FormalKernels
