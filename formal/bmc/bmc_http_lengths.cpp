// Bounded Model Checking harness (ESBMC / CBMC) for Cuberite HTTP Content-Length & Chunked TE length parsing.
// Directly #includes ../../src/FormalKernels.h for RFC 9112 chunk-ext character validation (zero drift with TransferEncodingParser.cpp).

#include "../../src/FormalKernels.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>

extern "C" {
	char __VERIFIER_nondet_char();
	size_t __VERIFIER_nondet_ulong();
	void __VERIFIER_assume(int);
}

static constexpr size_t NPOS = static_cast<size_t>(-1);

enum eChunkState
{
	psChunkLength,
	psChunkLengthTrailer,
	psChunkLengthLF,
	psChunkData,
	psTrailer,
	psError
};

struct ChunkLenParser
{
	eChunkState m_State = psChunkLength;
	size_t m_ChunkDataLengthLeft = 0;
	bool m_HasDigits = false;

	size_t ParseChunkLength(const char * a_Data, size_t a_Size, bool a_CheckFixed)
	{
		for (size_t i = 0; i < a_Size; i++)
		{
			switch (a_Data[i])
			{
				case '0': case '1': case '2': case '3': case '4':
				case '5': case '6': case '7': case '8': case '9':
				{
					const size_t Digit = static_cast<size_t>(a_Data[i] - '0');
					if (m_ChunkDataLengthLeft > (std::numeric_limits<size_t>::max() - Digit) / 16)
					{
						m_State = psError;
						return NPOS;
					}
					m_ChunkDataLengthLeft = m_ChunkDataLengthLeft * 16 + Digit;
					m_HasDigits = true;
					break;
				}
				case 'a': case 'b': case 'c': case 'd': case 'e': case 'f':
				{
					const size_t Digit = static_cast<size_t>(a_Data[i] - 'a' + 10);
					if (m_ChunkDataLengthLeft > (std::numeric_limits<size_t>::max() - Digit) / 16)
					{
						m_State = psError;
						return NPOS;
					}
					m_ChunkDataLengthLeft = m_ChunkDataLengthLeft * 16 + Digit;
					m_HasDigits = true;
					break;
				}
				case 'A': case 'B': case 'C': case 'D': case 'E': case 'F':
				{
					const size_t Digit = static_cast<size_t>(a_Data[i] - 'A' + 10);
					if (m_ChunkDataLengthLeft > (std::numeric_limits<size_t>::max() - Digit) / 16)
					{
						m_State = psError;
						return NPOS;
					}
					m_ChunkDataLengthLeft = m_ChunkDataLengthLeft * 16 + Digit;
					m_HasDigits = true;
					break;
				}
				case '\r':
				{
					if (a_CheckFixed && !m_HasDigits)
					{
						m_State = psError;
						return NPOS;
					}
					m_State = psChunkLengthLF;
					return i + 1;
				}
				case ';':
				{
					if (a_CheckFixed && !m_HasDigits)
					{
						m_State = psError;
						return NPOS;
					}
					m_State = psChunkLengthTrailer;
					return i + 1;
				}
				default:
				{
					m_State = psError;
					return NPOS;
				}
			}
		}
		return a_Size;
	}

	size_t ParseChunkLengthTrailer(const char * a_Data, size_t a_Size, bool a_CheckFixed)
	{
		for (size_t i = 0; i < a_Size; i++)
		{
			const unsigned char ch = static_cast<unsigned char>(a_Data[i]);
			if (ch == '\r')
			{
				m_State = psChunkLengthLF;
				return a_CheckFixed ? (i + 1) : i;  // Pre-fix bug: returned i without consuming '\r'!
			}
			if (!FormalKernels::IsHttpChunkExtChar(ch))
			{
				m_State = psError;
				return NPOS;
			}
		}
		return a_Size;
	}

	size_t ParseChunkLengthLF(const char * a_Data, size_t a_Size)
	{
		if (a_Size == 0)
		{
			return 0;
		}
		if (a_Data[0] == '\n')
		{
			m_State = (m_ChunkDataLengthLeft == 0) ? psTrailer : psChunkData;
			return 1;
		}
		m_State = psError;
		return NPOS;
	}
};

// Decimal Content-Length parser matching HTTPMessageParser::OnHeaderLine:
static bool ParseContentLength(const char * a_Data, size_t a_Len, size_t & a_Out)
{
	if (a_Len == 0)
	{
		return false;
	}
	size_t Val = 0;
	for (size_t i = 0; i < a_Len; ++i)
	{
		if ((a_Data[i] < '0') || (a_Data[i] > '9'))
		{
			return false;
		}
		size_t Digit = static_cast<size_t>(a_Data[i] - '0');
		if (Val > (std::numeric_limits<size_t>::max() - Digit) / 10)
		{
			return false;
		}
		Val = Val * 10 + Digit;
	}
	a_Out = Val;
	return true;
}

int main()
{
#ifdef BMC_TEST_BUGGY
	constexpr bool Fixed = false;
#else
	constexpr bool Fixed = true;
#endif

	// 1. Symbolic 8-byte chunk-length line: verify no overflow, empty chunk-size rejected,
	//    and valid chunk extension "1;a\r\n" transitions cleanly to psChunkData!
	char buf[8];
	for (size_t i = 0; i < 8; ++i)
	{
		buf[i] = __VERIFIER_nondet_char();
	}
	ChunkLenParser P;
	size_t pos = 0;
	for (int step = 0; step < 4 && pos < 8 && P.m_State != psError && P.m_State != psChunkData && P.m_State != psTrailer; ++step)
	{
		size_t consumed = 0;
		if (P.m_State == psChunkLength)
		{
			consumed = P.ParseChunkLength(buf + pos, 8 - pos, Fixed);
		}
		else if (P.m_State == psChunkLengthTrailer)
		{
			consumed = P.ParseChunkLengthTrailer(buf + pos, 8 - pos, Fixed);
		}
		else if (P.m_State == psChunkLengthLF)
		{
			consumed = P.ParseChunkLengthLF(buf + pos, 8 - pos);
		}
		if (consumed == NPOS)
		{
			break;
		}
		assert(consumed <= 8 - pos);
		pos += consumed;
	}

	// RFC 9112 Property A: Empty chunk-size line ("\r\n") MUST be rejected!
	if (buf[0] == '\r' && buf[1] == '\n')
	{
		assert(P.m_State == psError);
	}

	// RFC 9112 Property B: Valid chunk with extension ("1;x\r\n") MUST be accepted as length 1!
	if (buf[0] == '1' && buf[1] == ';' && buf[2] == 'x' && buf[3] == '\r' && buf[4] == '\n')
	{
		assert(P.m_State == psChunkData && P.m_ChunkDataLengthLeft == 1);
	}

	// 2. Symbolic Content-Length overflow & digit-only verification:
	char cl[22];
	for (size_t i = 0; i < 22; ++i)
	{
		cl[i] = __VERIFIER_nondet_char();
	}
	size_t clLen = __VERIFIER_nondet_ulong();
	__VERIFIER_assume(clLen <= 22);
	size_t parsedCL = 0;
	bool okCL = ParseContentLength(cl, clLen, parsedCL);
	if (clLen == 0)
	{
		assert(!okCL);
	}
	if (okCL && clLen > 0)
	{
		assert(cl[0] >= '0' && cl[0] <= '9');
	}
	return 0;
}
