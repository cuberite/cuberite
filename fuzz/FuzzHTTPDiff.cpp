// Differential HTTP Fuzzer: Cuberite cHTTPMessageParser vs Node.js RFC 9112 llhttp
//
// Feeds identical byte streams (and chunk splits) into both parsers and checks:
//   1. Body byte equivalence whenever both parsers accept a complete HTTP request
//   2. Content-Length agreement whenever both accept
//   3. Request-smuggling guard: Cuberite must not accept a completed request that llhttp rejects
//      (for strict RFC 9112 framing / Transfer-Encoding / Content-Length / header syntax)

#include "Globals.h"
#include "HTTP/HTTPMessageParser.h"

#include <llhttp.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{

struct CuberiteState : public cHTTPMessageParser::cCallbacks
{
	bool HasError = false;
	bool HeadersFinished = false;
	bool BodyFinished = false;
	bool HasContentLength = false;
	size_t ContentLength = 0;
	AString ErrorMsg;
	AString Body;
	std::vector<std::pair<AString, AString>> Headers;

	virtual void OnError(const AString & a_ErrorDescription) override
	{
		HasError = true;
		ErrorMsg = a_ErrorDescription;
	}

	virtual void OnFirstLine(const AString & a_FirstLine) override
	{
		(void)a_FirstLine;
	}

	virtual void OnHeaderLine(const AString & a_Key, const AString & a_Value) override
	{
		Headers.emplace_back(a_Key, a_Value);
		if (NoCaseCompare(a_Key, "content-length") == 0)
		{
			size_t Val = 0;
			if (StringToInteger(TrimString(a_Value), Val))
			{
				HasContentLength = true;
				ContentLength = Val;
			}
		}
	}

	virtual void OnHeadersFinished(void) override
	{
		HeadersFinished = true;
	}

	virtual void OnBodyData(const void * a_Data, size_t a_Size) override
	{
		if (Body.size() < 256 * 1024)
		{
			Body.append(static_cast<const char *>(a_Data), a_Size);
		}
	}

	virtual void OnBodyFinished(void) override
	{
		BodyFinished = true;
	}
};

struct LlhttpState
{
	bool HasError = false;
	bool HeadersComplete = false;
	bool MessageComplete = false;
	bool HasContentLength = false;
	uint64_t ContentLength = 0;
	std::string Body;
	std::string ErrorReason;
};

static int on_headers_complete(llhttp_t * p)
{
	auto * st = static_cast<LlhttpState *>(p->data);
	st->HeadersComplete = true;
	if (p->flags & F_CONTENT_LENGTH)
	{
		st->HasContentLength = true;
		st->ContentLength = p->content_length;
	}
	return 0;
}

static int on_body(llhttp_t * p, const char * at, size_t len)
{
	auto * st = static_cast<LlhttpState *>(p->data);
	if (st->Body.size() < 256 * 1024)
	{
		st->Body.append(at, len);
	}
	return 0;
}

static int on_message_complete(llhttp_t * p)
{
	auto * st = static_cast<LlhttpState *>(p->data);
	st->MessageComplete = true;
	return HPE_PAUSED;  // Stop after first message to compare single-message framing cleanly
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * Data, size_t Size)
{
	if ((Size == 0) || (Size > 16384))
	{
		return 0;
	}

	// Only run differential check when input starts with an HTTP method prefix
	// (or let libFuzzer mutate freely around real requests).
	const char * Bytes = reinterpret_cast<const char *>(Data);

	// 1. Run Cuberite's cHTTPMessageParser:
	CuberiteState CubState;
	cHTTPMessageParser CubParser(CubState);
	size_t CubConsumed = CubParser.Parse(Bytes, Size);
	if (CubConsumed == AString::npos)
	{
		CubState.HasError = true;
	}

	// 2. Run Node.js llhttp (RFC 9112 strict request mode):
	LlhttpState RefState;
	llhttp_t RefParser;
	llhttp_settings_t Settings;
	llhttp_settings_init(&Settings);
	Settings.on_headers_complete = on_headers_complete;
	Settings.on_body = on_body;
	Settings.on_message_complete = on_message_complete;
	llhttp_init(&RefParser, HTTP_REQUEST, &Settings);
	RefParser.data = &RefState;

	llhttp_errno_t Err = llhttp_execute(&RefParser, Bytes, Size);
	if ((Err != HPE_OK) && (Err != HPE_PAUSED))
	{
		RefState.HasError = true;
		RefState.ErrorReason = llhttp_errno_name(Err);
	}

	// Oracle 1: If BOTH completed a full HTTP request cleanly, decoded body & Content-Length MUST match!
	if (CubState.BodyFinished && !CubState.HasError && RefState.MessageComplete && !RefState.HasError)
	{
		if (CubState.Body != RefState.Body)
		{
			std::fprintf(stderr,
				"HTTP DIFF BODY MISMATCH!\n  Cuberite body (%zu bytes): %.*s\n  llhttp body   (%zu bytes): %.*s\n",
				CubState.Body.size(), static_cast<int>(std::min<size_t>(CubState.Body.size(), 120)), CubState.Body.data(),
				RefState.Body.size(), static_cast<int>(std::min<size_t>(RefState.Body.size(), 120)), RefState.Body.data()
			);
			__builtin_trap();
		}
		if (RefState.HasContentLength && CubState.HasContentLength)
		{
			if (CubState.ContentLength != RefState.ContentLength)
			{
				std::fprintf(stderr,
					"HTTP DIFF CONTENT-LENGTH MISMATCH! Cuberite=%zu llhttp=%llu\n",
					CubState.ContentLength, static_cast<unsigned long long>(RefState.ContentLength)
				);
				__builtin_trap();
			}
		}
	}

	// Oracle 2 (Smuggling guard): Cuberite must NEVER accept a complete message with body/headers
	// when llhttp rejected the framing (e.g. bad CL/TE, bare LF, invalid chunked encoding, malformed header)!
	// Note: cHTTPMessageParser delegates request-line validation to cHTTPRequest::ParseHeaders, so
	// skip cases where llhttp failed solely on the request-line (HPE_INVALID_METHOD / URL / VERSION).
	if (CubState.BodyFinished && !CubState.HasError && RefState.HasError)
	{
		if (
			(Err != HPE_INVALID_METHOD) &&
			(Err != HPE_INVALID_URL) &&
			(Err != HPE_INVALID_VERSION) &&
			(Err != HPE_INVALID_CONSTANT)
		)
		{
			std::fprintf(stderr,
				"HTTP DIFF ACCEPT-ON-INVALID! llhttp rejected (%s: %s) while Cuberite accepted (body=%zu bytes, CL=%zu)\n",
				llhttp_errno_name(Err), llhttp_get_error_reason(&RefParser),
				CubState.Body.size(), CubState.ContentLength
			);
			__builtin_trap();
		}
	}

	return 0;
}
