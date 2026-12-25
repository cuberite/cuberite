// FuzzCompositeChat.cpp
//
// libFuzzer target for Cuberite's cCompositeChat text/URL/color parser, JSON serializer,
// JsonUtils::ParseString, and cUUID::FromString.

#include "Globals.h"
#include "CompositeChat.h"
#include "JsonUtils.h"
#include "UUID.h"

#include <cstddef>
#include <cstdint>
#include <fuzzer/FuzzedDataProvider.h>


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	FuzzedDataProvider FDP(a_Data, a_Size);
	const uint8_t Mode = FDP.ConsumeIntegralInRange<uint8_t>(0, 3);

	switch (Mode)
	{
		case 0:
		{
			// cCompositeChat::ParseText + UnderlineUrls + CreateJsonString + ExtractText:
			const auto MsgTypeIdx = FDP.ConsumeIntegralInRange<int>(0, static_cast<int>(mtMaxPlusOne) - 1);
			const auto AddData = FDP.ConsumeRandomLengthString(64);
			const auto Text = FDP.ConsumeRemainingBytesAsString();

			cCompositeChat Chat;
			Chat.SetMessageType(static_cast<eMessageType>(MsgTypeIdx), AddData);
			Chat.ParseText(Text);
			Chat.UnderlineUrls();
			(void)Chat.CreateJsonString(true);
			(void)Chat.CreateJsonString(false);
			(void)Chat.ExtractText();
			break;
		}
		case 1:
		{
			// Multiple parts with arbitrary styles, URLs, commands, achievements:
			cCompositeChat Chat;
			for (int i = 0; (i < 8) && (FDP.remaining_bytes() > 0); ++i)
			{
				const uint8_t PartKind = FDP.ConsumeIntegralInRange<uint8_t>(0, 4);
				const auto S1 = FDP.ConsumeRandomLengthString(64);
				const auto S2 = FDP.ConsumeRandomLengthString(64);
				const auto Style = FDP.ConsumeRandomLengthString(16);
				switch (PartKind)
				{
					case 0: Chat.AddTextPart(S1, Style); break;
					case 1: Chat.AddUrlPart(S1, S2, Style); break;
					case 2: Chat.AddRunCommandPart(S1, S2, Style); break;
					case 3: Chat.AddSuggestCommandPart(S1, S2, Style); break;
					case 4: Chat.AddShowAchievementPart(S1, S2, Style); break;
				}
			}
			(void)Chat.CreateJsonString(true);
			(void)Chat.ExtractText();
			break;
		}
		case 2:
		{
			// JsonUtils::ParseString + WriteFastString roundtrip:
			const auto Raw = FDP.ConsumeRemainingBytesAsString();
			Json::Value Root;
			if (JsonUtils::ParseString(Raw, Root))
			{
				(void)JsonUtils::WriteFastString(Root);
			}
			break;
		}
		case 3:
		{
			// cUUID::FromString + ToShortString / ToLongString:
			const auto Raw = FDP.ConsumeRemainingBytesAsString();
			cUUID U;
			if (U.FromString(Raw))
			{
				(void)U.ToShortString();
				(void)U.ToLongString();
			}
			break;
		}
	}

	return 0;
}
