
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
}  // namespace FormalKernels
