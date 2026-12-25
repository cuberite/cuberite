// FuzzDepExpat.cpp
// libFuzzer harness for vendored lib/expat (2.11.0):
// Tests malformed XML, nested elements, DTD/entity expansion (billion laughs protection),
// multiple encodings, namespaces, and chunked streaming feeds.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <algorithm>
#define XML_DTD 1
#include <expat.h>

namespace
{

struct FuzzContext
{
	XML_Parser Parser = nullptr;
	size_t CallbackCount = 0;
	bool AllowStop = false;
	bool Stopped = false;
};

void CheckStop(FuzzContext * ctx)
{
	ctx->CallbackCount++;
	if (ctx->AllowStop && !ctx->Stopped && (ctx->CallbackCount == 64))
	{
		ctx->Stopped = true;
		XML_StopParser(ctx->Parser, XML_TRUE);
	}
}

void XMLCALL OnStartElement(void * ud, const XML_Char * name, const XML_Char ** atts)
{
	auto * ctx = static_cast<FuzzContext *>(ud);
	volatile size_t acc = std::strlen(name);
	if (atts != nullptr)
	{
		for (size_t i = 0; atts[i] != nullptr; i += 2)
		{
			acc += std::strlen(atts[i]);
			if (atts[i + 1] != nullptr)
			{
				acc += std::strlen(atts[i + 1]);
			}
		}
	}
	(void)acc;
	CheckStop(ctx);
}

void XMLCALL OnEndElement(void * ud, const XML_Char * name)
{
	auto * ctx = static_cast<FuzzContext *>(ud);
	volatile size_t len = std::strlen(name);
	(void)len;
	CheckStop(ctx);
}

void XMLCALL OnCharData(void * ud, const XML_Char * s, int len)
{
	auto * ctx = static_cast<FuzzContext *>(ud);
	if ((s != nullptr) && (len > 0))
	{
		volatile XML_Char first = s[0];
		volatile XML_Char last = s[len - 1];
		(void)first;
		(void)last;
	}
	CheckStop(ctx);
}

void XMLCALL OnPI(void * ud, const XML_Char * target, const XML_Char * data)
{
	auto * ctx = static_cast<FuzzContext *>(ud);
	(void)std::strlen(target);
	(void)std::strlen(data);
	CheckStop(ctx);
}

void XMLCALL OnComment(void * ud, const XML_Char * data)
{
	auto * ctx = static_cast<FuzzContext *>(ud);
	(void)std::strlen(data);
	CheckStop(ctx);
}

void XMLCALL OnStartCdata(void * ud)
{
	CheckStop(static_cast<FuzzContext *>(ud));
}

void XMLCALL OnEndCdata(void * ud)
{
	CheckStop(static_cast<FuzzContext *>(ud));
}

void XMLCALL OnDefault(void * ud, const XML_Char * s, int len)
{
	if ((s != nullptr) && (len > 0))
	{
		volatile XML_Char c = s[0];
		(void)c;
	}
	CheckStop(static_cast<FuzzContext *>(ud));
}

void XMLCALL OnStartDoctype(
	void * ud,
	const XML_Char * doctypeName,
	const XML_Char * sysid,
	const XML_Char * pubid,
	int has_internal_subset)
{
	(void)doctypeName;
	(void)sysid;
	(void)pubid;
	(void)has_internal_subset;
	CheckStop(static_cast<FuzzContext *>(ud));
}

void XMLCALL OnXmlDecl(
	void * ud,
	const XML_Char * version,
	const XML_Char * encoding,
	int standalone)
{
	(void)version;
	(void)encoding;
	(void)standalone;
	CheckStop(static_cast<FuzzContext *>(ud));
}

void XMLCALL OnStartNamespace(void * ud, const XML_Char * prefix, const XML_Char * uri)
{
	(void)prefix;
	(void)uri;
	CheckStop(static_cast<FuzzContext *>(ud));
}

void XMLCALL OnEndNamespace(void * ud, const XML_Char * prefix)
{
	(void)prefix;
	CheckStop(static_cast<FuzzContext *>(ud));
}

void XMLCALL OnEntityDecl(
	void * ud,
	const XML_Char * entityName,
	int is_parameter_entity,
	const XML_Char * value,
	int value_length,
	const XML_Char * base,
	const XML_Char * systemId,
	const XML_Char * publicId,
	const XML_Char * notationName)
{
	(void)entityName;
	(void)is_parameter_entity;
	(void)value;
	(void)value_length;
	(void)base;
	(void)systemId;
	(void)publicId;
	(void)notationName;
	CheckStop(static_cast<FuzzContext *>(ud));
}

void ParsePayload(XML_Parser parser, FuzzContext & ctx, const uint8_t * payload, size_t len, size_t chunkSize)
{
	size_t offset = 0;
	while (offset < len)
	{
		size_t n = std::min(chunkSize, len - offset);
		int isFinal = ((offset + n) == len) ? 1 : 0;
		XML_Status st = XML_Parse(parser, reinterpret_cast<const char *>(payload + offset), static_cast<int>(n), isFinal);
		if (st == XML_STATUS_SUSPENDED)
		{
			st = XML_ResumeParser(parser);
		}
		if (st == XML_STATUS_ERROR)
		{
			(void)XML_GetErrorCode(parser);
			(void)XML_ErrorString(XML_GetErrorCode(parser));
			(void)XML_GetCurrentLineNumber64(parser);
			(void)XML_GetCurrentColumnNumber64(parser);
			(void)XML_GetCurrentByteIndex64(parser);
			break;
		}
		offset += n;
	}
	if (len == 0)
	{
		(void)XML_Parse(parser, "", 0, 1);
	}
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * Data, size_t Size)
{
	if (Size < 2 || Size > 65536)
	{
		return 0;
	}

	const uint8_t flags = Data[0];
	const uint8_t chunkSelector = Data[1];
	const uint8_t * payload = Data + 2;
	const size_t payloadSize = Size - 2;

	static const char * const kEncodings[] = {
		nullptr,
		"UTF-8",
		"UTF-16",
		"UTF-16LE",
		"UTF-16BE",
		"ISO-8859-1",
		"US-ASCII",
		""
	};
	const char * encoding = kEncodings[flags & 0x07];
	const bool useNS = (flags & 0x08) != 0;
	const bool useDefaultExpand = (flags & 0x10) != 0;
	const bool allowStop = (flags & 0x20) != 0;
	const bool testReset = (flags & 0x40) != 0;

	XML_Parser parser = useNS ? XML_ParserCreateNS(encoding, ':') : XML_ParserCreate(encoding);
	if (parser == nullptr)
	{
		return 0;
	}

	// Keep billion laughs / entity expansion DoS strictly bounded:
	XML_SetBillionLaughsAttackProtectionMaximumAmplification(parser, 10.0f);
	XML_SetBillionLaughsAttackProtectionActivationThreshold(parser, 1024);

	FuzzContext ctx;
	ctx.Parser = parser;
	ctx.AllowStop = allowStop;

	XML_SetUserData(parser, &ctx);
	XML_SetElementHandler(parser, OnStartElement, OnEndElement);
	XML_SetCharacterDataHandler(parser, OnCharData);
	XML_SetProcessingInstructionHandler(parser, OnPI);
	XML_SetCommentHandler(parser, OnComment);
	XML_SetCdataSectionHandler(parser, OnStartCdata, OnEndCdata);
	if (useDefaultExpand)
	{
		XML_SetDefaultHandlerExpand(parser, OnDefault);
	}
	else
	{
		XML_SetDefaultHandler(parser, OnDefault);
	}
	XML_SetStartDoctypeDeclHandler(parser, OnStartDoctype);
	XML_SetXmlDeclHandler(parser, OnXmlDecl);
	XML_SetNamespaceDeclHandler(parser, OnStartNamespace, OnEndNamespace);
	XML_SetEntityDeclHandler(parser, OnEntityDecl);
	XML_SetParamEntityParsing(parser, XML_PARAM_ENTITY_PARSING_UNLESS_STANDALONE);

	// Choose chunk size: 1 byte, 7 bytes, 31 bytes, or full buffer:
	static const size_t kChunkSizes[] = { 1, 7, 31, 256, 65536 };
	const size_t chunkSize = kChunkSizes[chunkSelector % 5];

	ParsePayload(parser, ctx, payload, payloadSize, chunkSize);

	if (testReset && XML_ParserReset(parser, encoding))
	{
		ctx.CallbackCount = 0;
		ctx.Stopped = false;
		ctx.AllowStop = false;
		XML_SetUserData(parser, &ctx);
		XML_SetElementHandler(parser, OnStartElement, OnEndElement);
		XML_SetCharacterDataHandler(parser, OnCharData);
		ParsePayload(parser, ctx, payload, payloadSize, 65536);
	}

	XML_ParserFree(parser);
	return 0;
}
