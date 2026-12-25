// FuzzDepJsonCpp.cpp
// libFuzzer harness for vendored lib/jsoncpp (1.9.8) + Cuberite's JsonUtils:
// Tests CharReaderBuilder with strict/default/permissive settings, deep nesting,
// StreamWriterBuilder serialization roundtrips, and Cuberite's JsonUtils API.

#include "Globals.h"
#include "JsonUtils.h"
#include "json/json.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace
{

void InspectValue(const Json::Value & val, int depth)
{
	if (depth > 32)
	{
		return;
	}
	switch (val.type())
	{
		case Json::nullValue:
			(void)val.isNull();
			break;
		case Json::intValue:
			(void)val.asInt64();
			break;
		case Json::uintValue:
			(void)val.asUInt64();
			break;
		case Json::realValue:
			(void)val.asDouble();
			break;
		case Json::stringValue:
			(void)val.asString();
			break;
		case Json::booleanValue:
			(void)val.asBool();
			break;
		case Json::arrayValue:
		{
			Json::ArrayIndex limit = std::min<Json::ArrayIndex>(val.size(), 32);
			for (Json::ArrayIndex i = 0; i < limit; ++i)
			{
				InspectValue(val[i], depth + 1);
			}
			break;
		}
		case Json::objectValue:
		{
			auto members = val.getMemberNames();
			size_t limit = std::min<size_t>(members.size(), 32);
			for (size_t i = 0; i < limit; ++i)
			{
				InspectValue(val[members[i]], depth + 1);
			}
			break;
		}
	}
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * Data, size_t Size)
{
	if (Size < 2 || Size > 65536)
	{
		return 0;
	}

	const uint8_t modeFlags = Data[0];
	const uint8_t writerFlags = Data[1];
	const std::string input(reinterpret_cast<const char *>(Data + 2), Size - 2);

	// Mode 0: Cuberite's JsonUtils wrapper
	if ((modeFlags & 0x01) == 0)
	{
		Json::Value root;
		AString errMsg;
		if (JsonUtils::ParseString(input, root, &errMsg))
		{
			InspectValue(root, 0);
			AString fast = JsonUtils::WriteFastString(root);
			AString styled = JsonUtils::WriteStyledString(root);

			// Round-trip re-parse the fast output:
			Json::Value reparsed;
			if (JsonUtils::ParseString(fast, reparsed, nullptr))
			{
				(void)reparsed.type();
			}
			(void)styled.size();
		}

		// Also exercise SerializeSingleValueJsonObject on fuzzed key/value split:
		size_t mid = input.size() / 2;
		AString single = JsonUtils::SerializeSingleValueJsonObject(input.substr(0, mid), input.substr(mid));
		Json::Value singleParsed;
		(void)JsonUtils::ParseString(single, singleParsed, nullptr);
	}
	else
	{
		// Mode 1: Direct JsonCpp CharReaderBuilder with fuzzed strict/permissive options
		Json::CharReaderBuilder builder;
		if ((modeFlags & 0x02) != 0)
		{
			Json::CharReaderBuilder::strictMode(&builder.settings_);
		}
		else
		{
			builder["collectComments"] = ((modeFlags & 0x04) != 0);
			builder["allowComments"] = ((modeFlags & 0x08) != 0);
			builder["allowTrailingCommas"] = ((modeFlags & 0x10) != 0);
			builder["allowSingleQuotes"] = ((modeFlags & 0x20) != 0);
			builder["failIfExtra"] = ((modeFlags & 0x40) != 0);
			builder["rejectDupKeys"] = ((modeFlags & 0x80) != 0);
			builder["allowSpecialFloats"] = ((writerFlags & 0x01) != 0);
		}
		// Test varying stack limits (up to 128) for deep nesting protection:
		builder["stackLimit"] = static_cast<int>(1 + ((writerFlags >> 1) & 0x7F));

		std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
		Json::Value root;
		std::string errs;
		bool parsed = false;
		try
		{
			parsed = reader->parse(input.data(), input.data() + input.size(), &root, &errs);
		}
		catch (const Json::Exception &)
		{
			// JsonCpp throws Json::RuntimeError when stackLimit is exceeded
			parsed = false;
		}
		if (parsed)
		{
			InspectValue(root, 0);

			Json::StreamWriterBuilder wbuilder;
			wbuilder["commentStyle"] = ((writerFlags & 0x02) != 0) ? "All" : "None";
			wbuilder["indentation"] = ((writerFlags & 0x04) != 0) ? "  " : "";
			wbuilder["emitUTF8"] = ((writerFlags & 0x08) != 0);
			wbuilder["enableYAMLCompatibility"] = ((writerFlags & 0x10) != 0);
			wbuilder["dropNullPlaceholders"] = ((writerFlags & 0x20) != 0);
			wbuilder["useSpecialFloats"] = ((writerFlags & 0x40) != 0);
			std::string out = Json::writeString(wbuilder, root);
			(void)out.size();
		}
	}

	return 0;
}
