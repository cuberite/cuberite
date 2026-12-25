// Differential HTTP/1.1 Fuzzer: Cuberite cHTTPMessageParser vs Independent Strict RFC 9112 Oracle
// (plus optional 3-way check against Node.js llhttp when CUBERITE_HAVE_LLHTTP is defined).
//
// Tests BOTH HTTP Requests (WebAdmin) AND HTTP Responses (cUrlClient), plus streaming fragmentation:
//   1. Body byte equivalence whenever both parsers accept a complete HTTP message
//   2. Content-Length agreement whenever both accept
//   3. Framing smuggling guard: Cuberite must not accept a completed message rejected by the
//      independent RFC 9112 framing parser (CL+TE conflict, conflicting CL, duplicate TE, bare CR/LF,
//      invalid tchar header names, obs-fold in requests/chunked request trailers, bad chunk sizes)
//   4. Streaming fragmentation invariance: feeding the exact same message in 1 call vs random
//      multi-chunk splits into cHTTPMessageParser must yield identical results.

#include "Globals.h"
#include "HTTP/HTTPMessageParser.h"

#ifdef CUBERITE_HAVE_LLHTTP
	#include <llhttp.h>
#endif

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>
#include <fuzzer/FuzzedDataProvider.h>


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

	virtual void OnError(const AString & a_ErrorDescription) override
	{
		HasError = true;
		ErrorMsg = a_ErrorDescription;
	}

	virtual void OnFirstLine(const AString &) override {}

	virtual void OnHeaderLine(const AString & a_Key, const AString & a_Value) override
	{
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
			const size_t Room = (256 * 1024) - Body.size();
			Body.append(static_cast<const char *>(a_Data), std::min(a_Size, Room));
		}
	}

	virtual void OnBodyFinished(void) override
	{
		BodyFinished = true;
	}
};


// Independent, zero-dependency strict RFC 9112 HTTP/1.1 framing & chunked reference oracle.
// Deliberately written from scratch (without sharing EnvelopeParser / TransferEncodingParser code)
// so disagreements with cHTTPMessageParser surface smuggling or framing bugs immediately.
struct StrictRfc9112Result
{
	bool Complete = false;
	bool Error = false;
	bool HasContentLength = false;
	size_t ContentLength = 0;
	std::string Body;
	std::string Reason;
};

bool IsRfcTchar(unsigned char c)
{
	if (((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')))
	{
		return true;
	}
	static constexpr const char * Specials = "!#$%&'*+-.^_`|~";
	return (std::strchr(Specials, static_cast<char>(c)) != nullptr);
}

bool HasIllegalCtl(const std::string & s)
{
	for (unsigned char c : s)
	{
		if ((c < 0x20U && c != '\t') || (c == 0x7FU))
		{
			return true;
		}
	}
	return false;
}

std::string TrimOws(const std::string & s)
{
	size_t a = 0;
	while ((a < s.size()) && ((s[a] == ' ') || (s[a] == '\t')))
	{
		++a;
	}
	size_t b = s.size();
	while ((b > a) && ((s[b - 1] == ' ') || (s[b - 1] == '\t')))
	{
		--b;
	}
	return s.substr(a, b - a);
}

std::string LowerAscii(const std::string & s)
{
	std::string out = s;
	for (char & c : out)
	{
		if ((c >= 'A') && (c <= 'Z'))
		{
			c = static_cast<char>(c - 'A' + 'a');
		}
	}
	return out;
}

bool ReadCrlfLine(const char * data, size_t size, size_t & pos, std::string & line, std::string & err)
{
	const size_t start = pos;
	while (pos < size)
	{
		if (data[pos] == '\r')
		{
			if ((pos + 1 < size) && (data[pos + 1] == '\n'))
			{
				line.assign(data + start, pos - start);
				pos += 2;
				return true;
			}
			err = "bare CR";
			return false;
		}
		if (data[pos] == '\n')
		{
			err = "bare LF";
			return false;
		}
		++pos;
	}
	err = "incomplete";
	return false;
}

StrictRfc9112Result ParseStrictRfc9112(const char * data, size_t size)
{
	StrictRfc9112Result res;
	size_t pos = 0;
	std::string firstLine;
	if (!ReadCrlfLine(data, size, pos, firstLine, res.Reason))
	{
		res.Error = (res.Reason != "incomplete");
		return res;
	}
	if (firstLine.empty() || HasIllegalCtl(firstLine) || (firstLine.size() > 16384))
	{
		res.Error = true;
		res.Reason = "invalid first line";
		return res;
	}

	const bool isResponse = (firstLine.size() >= 5) && (firstLine.compare(0, 5, "HTTP/") == 0);
	bool hasCL = false;
	size_t clVal = 0;
	bool hasTE = false;
	std::string teVal;
	size_t headerCount = 0;
	bool seenHeader = false;

	for (;;)
	{
		std::string line;
		if (!ReadCrlfLine(data, size, pos, line, res.Reason))
		{
			res.Error = (res.Reason != "incomplete");
			return res;
		}
		if (line.empty())
		{
			break;
		}
		if ((line.size() > 16384) || (++headerCount > 256))
		{
			res.Error = true;
			res.Reason = "header limit";
			return res;
		}
		if (HasIllegalCtl(line))
		{
			res.Error = true;
			res.Reason = "control char in header";
			return res;
		}
		if ((line[0] == ' ') || (line[0] == '\t'))
		{
			if (!isResponse || !seenHeader)
			{
				res.Error = true;
				res.Reason = "obs-fold forbidden";
				return res;
			}
			continue;
		}
		const size_t colon = line.find(':');
		if ((colon == std::string::npos) || (colon == 0))
		{
			res.Error = true;
			res.Reason = "missing colon or empty header name";
			return res;
		}
		for (size_t i = 0; i < colon; ++i)
		{
			if (!IsRfcTchar(static_cast<unsigned char>(line[i])))
			{
				res.Error = true;
				res.Reason = "invalid header name tchar";
				return res;
			}
		}
		seenHeader = true;
		const std::string key = LowerAscii(line.substr(0, colon));
		const std::string val = TrimOws(line.substr(colon + 1));

		if (key == "content-length")
		{
			if (val.empty())
			{
				res.Error = true;
				res.Reason = "empty content-length";
				return res;
			}
			size_t parsed = 0;
			for (char c : val)
			{
				if ((c < '0') || (c > '9'))
				{
					res.Error = true;
					res.Reason = "non-digit content-length";
					return res;
				}
				const size_t d = static_cast<size_t>(c - '0');
				if (parsed > ((std::numeric_limits<size_t>::max() - d) / 10U))
				{
					res.Error = true;
					res.Reason = "content-length overflow";
					return res;
				}
				parsed = parsed * 10U + d;
			}
			if (hasCL && (parsed != clVal))
			{
				res.Error = true;
				res.Reason = "conflicting duplicate content-length";
				return res;
			}
			hasCL = true;
			clVal = parsed;
		}
		else if (key == "transfer-encoding")
		{
			if (hasTE)
			{
				res.Error = true;
				res.Reason = "duplicate transfer-encoding";
				return res;
			}
			hasTE = true;
			teVal = LowerAscii(val);
		}
	}

	if (hasCL && hasTE)
	{
		res.Error = true;
		res.Reason = "both CL and TE";
		return res;
	}

	res.HasContentLength = hasCL;
	res.ContentLength = clVal;

	if (hasTE)
	{
		if (teVal == "identity")
		{
			res.Complete = true;
			return res;
		}
		if (teVal != "chunked")
		{
			res.Error = true;
			res.Reason = "unsupported TE";
			return res;
		}
		for (;;)
		{
			std::string szLine;
			if (!ReadCrlfLine(data, size, pos, szLine, res.Reason))
			{
				res.Error = (res.Reason != "incomplete");
				return res;
			}
			if (szLine.empty())
			{
				res.Error = true;
				res.Reason = "empty chunk size";
				return res;
			}
			size_t idx = 0;
			size_t chunkLen = 0;
			bool hasDigits = false;
			while (idx < szLine.size())
			{
				const char c = szLine[idx];
				size_t digit = 0;
				if ((c >= '0') && (c <= '9')) { digit = static_cast<size_t>(c - '0'); }
				else if ((c >= 'a') && (c <= 'f')) { digit = static_cast<size_t>(c - 'a' + 10); }
				else if ((c >= 'A') && (c <= 'F')) { digit = static_cast<size_t>(c - 'A' + 10); }
				else { break; }
				hasDigits = true;
				if (chunkLen > ((std::numeric_limits<size_t>::max() - digit) / 16U))
				{
					res.Error = true;
					res.Reason = "chunk length overflow";
					return res;
				}
				chunkLen = chunkLen * 16U + digit;
				++idx;
			}
			if (!hasDigits)
			{
				res.Error = true;
				res.Reason = "missing chunk hex digits";
				return res;
			}
			if (idx < szLine.size())
			{
				if (szLine[idx] != ';')
				{
					res.Error = true;
					res.Reason = "invalid chunk-size delimiter";
					return res;
				}
				for (size_t j = idx; j < szLine.size(); ++j)
				{
					const unsigned char ch = static_cast<unsigned char>(szLine[j]);
					if (!IsRfcTchar(ch) && (ch != '=') && (ch != ';') && (ch != ' ') && (ch != '\t') && (ch != '"'))
					{
						res.Error = true;
						res.Reason = "invalid chunk-ext char";
						return res;
					}
				}
			}
			if (chunkLen == 0)
			{
				// Parse trailers until empty CRLF line:
				bool seenTrailer = false;
				for (;;)
				{
					std::string tline;
					if (!ReadCrlfLine(data, size, pos, tline, res.Reason))
					{
						res.Error = (res.Reason != "incomplete");
						return res;
					}
					if (tline.empty())
					{
						res.Complete = true;
						return res;
					}
					if (HasIllegalCtl(tline))
					{
						res.Error = true;
						res.Reason = "control char in trailer";
						return res;
					}
					if ((tline[0] == ' ') || (tline[0] == '\t'))
					{
						if (!isResponse || !seenTrailer)
						{
							res.Error = true;
							res.Reason = "obs-fold in request trailer";
							return res;
						}
						continue;
					}
					const size_t colon = tline.find(':');
					if ((colon == std::string::npos) || (colon == 0))
					{
						res.Error = true;
						res.Reason = "bad trailer syntax";
						return res;
					}
					for (size_t i = 0; i < colon; ++i)
					{
						if (!IsRfcTchar(static_cast<unsigned char>(tline[i])))
						{
							res.Error = true;
							res.Reason = "invalid trailer name tchar";
							return res;
						}
					}
					seenTrailer = true;
				}
			}
			if ((chunkLen > size) || (pos > (size - chunkLen)))
			{
				return res;  // incomplete
			}
			if (res.Body.size() < 256 * 1024)
			{
				const size_t room = (256 * 1024) - res.Body.size();
				res.Body.append(data + pos, std::min(chunkLen, room));
			}
			pos += chunkLen;
			if (pos + 2 > size)
			{
				if ((pos < size) && (data[pos] != '\r'))
				{
					res.Error = true;
					res.Reason = "bad chunk data terminator";
				}
				return res;
			}
			if ((data[pos] != '\r') || (data[pos + 1] != '\n'))
			{
				res.Error = true;
				res.Reason = "missing CRLF after chunk data";
				return res;
			}
			pos += 2;
		}
	}

	if (hasCL)
	{
		if (pos + clVal > size)
		{
			return res;  // incomplete
		}
		if (clVal > 0)
		{
			res.Body.assign(data + pos, std::min<size_t>(clVal, 256 * 1024));
		}
		res.Complete = true;
		return res;
	}

	// No CL and no TE: request completes immediately with empty body; response reads until EOF.
	if (!isResponse)
	{
		res.Complete = true;
	}
	return res;
}

#ifdef CUBERITE_HAVE_LLHTTP
struct LlhttpState
{
	bool HasError = false;
	bool MessageComplete = false;
	bool HasContentLength = false;
	uint64_t ContentLength = 0;
	std::string Body;
};

static int on_headers_complete(llhttp_t * p)
{
	auto * st = static_cast<LlhttpState *>(p->data);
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
		const size_t room = (256 * 1024) - st->Body.size();
		st->Body.append(at, std::min(len, room));
	}
	return 0;
}

static int on_message_complete(llhttp_t * p)
{
	auto * st = static_cast<LlhttpState *>(p->data);
	st->MessageComplete = true;
	return HPE_PAUSED;
}
#endif

}  // namespace


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * Data, size_t Size)
{
	if ((Size < 2) || (Size > 16384))
	{
		return 0;
	}

	FuzzedDataProvider FDP(Data, Size);
	const uint8_t Mode = FDP.ConsumeIntegralInRange<uint8_t>(0, 2);
	const uint8_t SplitSeed = FDP.ConsumeIntegral<uint8_t>();

	std::string Msg;
	if (Mode == 0)
	{
		// Raw fuzzed bytes:
		Msg = FDP.ConsumeRemainingBytesAsString();
	}
	else if (Mode == 1)
	{
		// Structured HTTP/1.1 Request prefix so fuzzer spends time deep inside header/chunk framing:
		Msg = FDP.ConsumeBool() ? "POST /webadmin HTTP/1.1\r\nHost: localhost\r\n" : "GET / HTTP/1.1\r\nHost: localhost\r\n";
		Msg += FDP.ConsumeRemainingBytesAsString();
	}
	else
	{
		// Structured HTTP/1.1 Response prefix (exercises cUrlClient response framing & obs-fold rules):
		Msg = "HTTP/1.1 200 OK\r\n";
		Msg += FDP.ConsumeRemainingBytesAsString();
	}

	if (Msg.empty())
	{
		return 0;
	}

	const char * Bytes = Msg.data();
	const size_t Len = Msg.size();

	// 1. Run Cuberite's cHTTPMessageParser (whole buffer):
	CuberiteState CubWhole;
	{
		cHTTPMessageParser Parser(CubWhole);
		const size_t Consumed = Parser.Parse(Bytes, Len);
		if (Consumed == AString::npos)
		{
			CubWhole.HasError = true;
		}
	}

	// 2. Run Cuberite's cHTTPMessageParser (fragmented streaming splits — tests streaming invariance):
	CuberiteState CubSplit;
	{
		cHTTPMessageParser Parser(CubSplit);
		size_t Off = 0;
		size_t Step = (SplitSeed % 7U) + 1U;
		while (Off < Len)
		{
			const size_t ChunkLen = std::min(Step, Len - Off);
			const size_t Consumed = Parser.Parse(Bytes + Off, ChunkLen);
			if (Consumed == AString::npos)
			{
				CubSplit.HasError = true;
				break;
			}
			Off += ChunkLen;
			if (CubSplit.BodyFinished || CubSplit.HasError)
			{
				break;
			}
			Step = ((Step * 5U + 3U) % 19U) + 1U;
		}
	}

	// Oracle A: Whole-buffer vs fragmented streaming invariance on cHTTPMessageParser:
	if (CubWhole.BodyFinished && !CubWhole.HasError)
	{
		if (CubSplit.HasError || !CubSplit.BodyFinished || (CubWhole.Body != CubSplit.Body))
		{
			std::fprintf(stderr,
				"HTTP STREAMING INVARIANCE MISMATCH! whole(body=%zu) vs split(err=%d, fin=%d, body=%zu)\n",
				CubWhole.Body.size(), CubSplit.HasError ? 1 : 0, CubSplit.BodyFinished ? 1 : 0, CubSplit.Body.size()
			);
			__builtin_trap();
		}
	}
	else if (CubSplit.BodyFinished && !CubSplit.HasError && CubWhole.HasError)
	{
		std::fprintf(stderr, "HTTP STREAMING INVARIANCE MISMATCH! whole errored but split succeeded\n");
		__builtin_trap();
	}

	// 3. Run independent strict RFC 9112 framing oracle:
	const StrictRfc9112Result Ref = ParseStrictRfc9112(Bytes, Len);

	// Oracle B: Body & Content-Length agreement when both complete cleanly:
	if (CubWhole.BodyFinished && !CubWhole.HasError && Ref.Complete && !Ref.Error)
	{
		if (CubWhole.Body != Ref.Body)
		{
			std::fprintf(stderr,
				"HTTP RFC9112 BODY MISMATCH! Cuberite=%zu bytes, Ref=%zu bytes\n",
				CubWhole.Body.size(), Ref.Body.size()
			);
			__builtin_trap();
		}
		if (Ref.HasContentLength && CubWhole.HasContentLength && (CubWhole.ContentLength != Ref.ContentLength))
		{
			std::fprintf(stderr,
				"HTTP RFC9112 CONTENT-LENGTH MISMATCH! Cuberite=%zu, Ref=%zu\n",
				CubWhole.ContentLength, Ref.ContentLength
			);
			__builtin_trap();
		}
	}

	// Oracle C: Smuggling guard — Cuberite must never complete a message whose framing RFC 9112 rejects:
	if (CubWhole.BodyFinished && !CubWhole.HasError && Ref.Error)
	{
		std::fprintf(stderr,
			"HTTP RFC9112 SMUGGLING ACCEPT! Ref rejected (%s) while Cuberite accepted (body=%zu)\n",
			Ref.Reason.c_str(), CubWhole.Body.size()
		);
		__builtin_trap();
	}

#ifdef CUBERITE_HAVE_LLHTTP
	// 4. Optional 3-way check against Node.js llhttp (when libllhttp is available):
	const bool IsResp = (Len >= 5) && (std::memcmp(Bytes, "HTTP/", 5) == 0);
	LlhttpState LlState;
	llhttp_t LlParser;
	llhttp_settings_t Settings;
	llhttp_settings_init(&Settings);
	Settings.on_headers_complete = on_headers_complete;
	Settings.on_body = on_body;
	Settings.on_message_complete = on_message_complete;
	llhttp_init(&LlParser, IsResp ? HTTP_RESPONSE : HTTP_REQUEST, &Settings);
	LlParser.data = &LlState;

	llhttp_errno_t Err = llhttp_execute(&LlParser, Bytes, Len);
	if ((Err != HPE_OK) && (Err != HPE_PAUSED))
	{
		LlState.HasError = true;
	}
	if (CubWhole.BodyFinished && !CubWhole.HasError && LlState.MessageComplete && !LlState.HasError)
	{
		if (CubWhole.Body != LlState.Body)
		{
			std::fprintf(stderr, "HTTP LLHTTP BODY MISMATCH!\n");
			__builtin_trap();
		}
		if (LlState.HasContentLength && CubWhole.HasContentLength && (CubWhole.ContentLength != LlState.ContentLength))
		{
			std::fprintf(stderr, "HTTP LLHTTP CONTENT-LENGTH MISMATCH!\n");
			__builtin_trap();
		}
	}
#endif

	return 0;
}
