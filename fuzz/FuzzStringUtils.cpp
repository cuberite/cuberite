// FuzzStringUtils.cpp
//
// libFuzzer target for Cuberite's StringUtils parsers and encoders:
//   - URLDecode / URLEncode
//   - Base64Decode / Base64Encode
//   - UTF8ToRawBEUTF16 / RawBEUTF16ToUTF8
//   - CreateHexDump / EscapeString / StripColorCodes
//   - StringSplit / StringSplitAndTrim / TrimString / SplitZeroTerminatedStrings
//   - ReplaceString / RateCompareString / StringToInteger / StringToFloat

#include "Globals.h"
#include "StringUtils.h"

#include <cstddef>
#include <cstdint>
#include <fuzzer/FuzzedDataProvider.h>


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	FuzzedDataProvider FDP(a_Data, a_Size);
	const uint8_t Mode = FDP.ConsumeIntegralInRange<uint8_t>(0, 7);

	switch (Mode)
	{
		case 0:
		{
			const auto S = FDP.ConsumeRemainingBytesAsString();
			auto Dec = URLDecode(S);
			auto Enc = URLEncode(S);
			auto Dec2 = URLDecode(Enc);
			(void)Dec;
			(void)Dec2;
			break;
		}
		case 1:
		{
			const auto S = FDP.ConsumeRemainingBytesAsString();
			auto Dec = Base64Decode(S);
			auto Enc = Base64Encode(S);
			auto Dec2 = Base64Decode(Enc);
			(void)Dec;
			(void)Dec2;
			break;
		}
		case 2:
		{
			const auto S = FDP.ConsumeRemainingBytesAsString();
			auto U16 = UTF8ToRawBEUTF16(S);
			AString Back;
			RawBEUTF16ToUTF8(reinterpret_cast<const char *>(U16.data()), U16.size(), Back);
			// Also feed raw unaligned/arbitrary bytes to RawBEUTF16ToUTF8:
			AString RawOut;
			RawBEUTF16ToUTF8(S.data(), S.size() / 2, RawOut);
			break;
		}
		case 3:
		{
			const size_t BytesPerLine = FDP.ConsumeIntegralInRange<size_t>(1, 32);
			const auto S = FDP.ConsumeRemainingBytesAsString();
			AString Hex;
			CreateHexDump(Hex, S.data(), S.size(), BytesPerLine);
			break;
		}
		case 4:
		{
			const auto S = FDP.ConsumeRemainingBytesAsString();
			(void)EscapeString(S);
			(void)StripColorCodes(S);
			(void)TrimString(S);
			(void)StrToLower(S);
			(void)StrToUpper(S);
			(void)IsOnlyWhitespace(S);
			break;
		}
		case 5:
		{
			const auto Delim = FDP.ConsumeRandomLengthString(8);
			const auto S = FDP.ConsumeRemainingBytesAsString();
			if (!Delim.empty())
			{
				auto V1 = StringSplit(S, Delim);
				auto V2 = StringSplitAndTrim(S, Delim);
				auto Merged = MergeStringVectors(V1, V2);
				(void)StringsConcat(Merged, ',');
			}
			AStringVector Zeros;
			(void)SplitZeroTerminatedStrings(S, Zeros);
			break;
		}
		case 6:
		{
			auto Haystack = FDP.ConsumeRandomLengthString(256);
			const auto Needle = FDP.ConsumeRandomLengthString(32);
			const auto Repl = FDP.ConsumeRandomLengthString(32);
			if (!Needle.empty())
			{
				ReplaceString(Haystack, Needle, Repl);
			}
			(void)NoCaseCompare(Haystack, Repl);
			(void)RateCompareString(Haystack, Repl);
			break;
		}
		case 7:
		{
			const auto S = FDP.ConsumeRemainingBytesAsString();
			Int64 I64 = 0;
			UInt64 U64 = 0;
			Int32 I32 = 0;
			UInt32 U32 = 0;
			float F = 0.0f;
			(void)StringToInteger(S, I64);
			(void)StringToInteger(S, U64);
			(void)StringToInteger(S, I32);
			(void)StringToInteger(S, U32);
			(void)StringToFloat(S, F);
			break;
		}
	}

	return 0;
}
