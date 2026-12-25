// FuzzHTTP.cpp
//
// libFuzzer target for Cuberite's HTTP parsers & server connection pipeline:
//   - cHTTPMessageParser (EnvelopeParser + TransferEncodingParser)
//   - cMultipartParser
//   - cTransferEncodingParser (chunked & identity)
//   - cUrlParser
//   - cNameValueParser
//   - cHTTPFormParser (URL, FormUrlEncoded, and Multipart via cHTTPIncomingRequest)
//   - cHTTPIncomingRequest (Authorization Basic Base64Decode, headers, URL path)
//   - cHTTPServerConnection (full TCP stream -> request parsing -> form parsing)

#include "Globals.h"
#include "HTTP/HTTPMessage.h"
#include "HTTP/HTTPMessageParser.h"
#include "HTTP/HTTPServer.h"
#include "HTTP/HTTPServerConnection.h"
#include "HTTP/MultipartParser.h"
#include "HTTP/TransferEncodingParser.h"
#include "HTTP/UrlParser.h"
#include "HTTP/NameValueParser.h"
#include "HTTP/HTTPFormParser.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <fuzzer/FuzzedDataProvider.h>


// Minimal cHTTPServer stubs so real src/HTTP/HTTPServerConnection.cpp can be fuzzed directly:
cHTTPServer::cHTTPServer(void) : m_Callbacks(nullptr) {}
cHTTPServer::~cHTTPServer() = default;
void cHTTPServer::NewRequest(cHTTPServerConnection & a_Connection, cHTTPIncomingRequest & a_Request)
{
	if (m_Callbacks != nullptr)
	{
		m_Callbacks->OnRequestBegun(a_Connection, a_Request);
	}
}
void cHTTPServer::RequestBody(cHTTPServerConnection & a_Connection, cHTTPIncomingRequest & a_Request, const void * a_Data, size_t a_Size)
{
	if (m_Callbacks != nullptr)
	{
		m_Callbacks->OnRequestBody(a_Connection, a_Request, static_cast<const char *>(a_Data), a_Size);
	}
}
void cHTTPServer::RequestFinished(cHTTPServerConnection & a_Connection, cHTTPIncomingRequest & a_Request)
{
	if (m_Callbacks != nullptr)
	{
		m_Callbacks->OnRequestFinished(a_Connection, a_Request);
	}
}


namespace
{

class cNoopHTTPMessageCallbacks final : public cHTTPMessageParser::cCallbacks
{
public:
	virtual void OnError(const AString &) override {}
	virtual void OnFirstLine(const AString &) override {}
	virtual void OnHeaderLine(const AString &, const AString &) override {}
	virtual void OnHeadersFinished(void) override {}
	virtual void OnBodyData(const void *, size_t) override {}
	virtual void OnBodyFinished(void) override {}
};

class cNoopMultipartCallbacks final : public cMultipartParser::cCallbacks
{
public:
	virtual void OnPartStart(void) override {}
	virtual void OnPartHeader(const AString &, const AString &) override {}
	virtual void OnPartData(const char *, size_t) override {}
	virtual void OnPartEnd(void) override {}
};

class cNoopTransferCallbacks final : public cTransferEncodingParser::cCallbacks
{
public:
	virtual void OnError(const AString &) override {}
	virtual void OnBodyData(const void *, size_t) override {}
	virtual void OnBodyFinished(void) override {}
};

class cNoopFormCallbacks final : public cHTTPFormParser::cCallbacks
{
public:
	virtual void OnFileStart(cHTTPFormParser &, const AString &) override {}
	virtual void OnFileData(cHTTPFormParser &, const char *, size_t) override {}
	virtual void OnFileEnd(cHTTPFormParser &) override {}
};

class cMockHTTPLink final : public cTCPLink
{
public:
	explicit cMockHTTPLink(cCallbacksPtr a_Callbacks) : cTCPLink(std::move(a_Callbacks)) {}
	std::shared_ptr<cMockHTTPLink> m_Self;
	bool m_Closed = false;
	virtual bool Send(const void * a_Data, size_t a_Length) override
	{
		if (m_Closed)
		{
			return false;
		}
		if ((a_Length > 0) && (a_Data != nullptr))
		{
			const auto * Bytes = static_cast<const unsigned char *>(a_Data);
			volatile unsigned char First = Bytes[0];
			volatile unsigned char Last = Bytes[a_Length - 1];
			(void)First;
			(void)Last;
		}
		return true;
	}
	virtual AString GetLocalIP(void) const override { return "127.0.0.1"; }
	virtual UInt16 GetLocalPort(void) const override { return 8080; }
	virtual AString GetRemoteIP(void) const override { return "127.0.0.1"; }
	virtual UInt16 GetRemotePort(void) const override { return 12345; }
	virtual void Shutdown(void) override { m_Closed = true; }
	virtual void Close(void) override
	{
		m_Closed = true;
		// Mirror real cTCPLinkImpl::Close(): drop the link's self-reference so
		// when cHTTPServerConnection::Terminate() resets m_Link, both Link and
		// Connection (owned via m_Callbacks) are freed if nothing holds a ref!
		m_Self.reset();
	}
	virtual AString StartTLSClient(cX509CertPtr, cCryptoKeyPtr, cX509CertPtr) override { return {}; }
	virtual AString StartTLSServer(cX509CertPtr, cCryptoKeyPtr, const AString &) override { return {}; }
};

class cFuzzHTTPConn final : public cHTTPServerConnection
{
public:
	using cHTTPServerConnection::cHTTPServerConnection;
	using cHTTPServerConnection::OnLinkCreated;
	using cHTTPServerConnection::OnReceivedData;
	using cHTTPServerConnection::OnRemoteClosed;
};

class cFuzzHTTPServer final : public cHTTPServer
{
public:
	explicit cFuzzHTTPServer(cCallbacks & a_CB)
	{
		m_Callbacks = &a_CB;
	}
};

class cFuzzHTTPServerCallbacks final : public cHTTPServer::cCallbacks
{
public:
	virtual void OnRequestBegun(cHTTPServerConnection &, cHTTPIncomingRequest & a_Request) override
	{
		(void)a_Request.GetURLPath();
		(void)cHTTPFormParser::HasFormData(a_Request);
		m_FormParser = std::make_unique<cHTTPFormParser>(a_Request, m_FormCB);
	}

	virtual void OnRequestBody(cHTTPServerConnection &, cHTTPIncomingRequest &, const char * a_Data, size_t a_Size) override
	{
		if (m_FormParser != nullptr)
		{
			m_FormParser->Parse(a_Data, a_Size);
		}
	}

	virtual void OnRequestFinished(cHTTPServerConnection &, cHTTPIncomingRequest &) override
	{
		if (m_FormParser != nullptr)
		{
			(void)m_FormParser->Finish();
			m_FormParser.reset();
		}
	}

private:
	cNoopFormCallbacks m_FormCB;
	std::unique_ptr<cHTTPFormParser> m_FormParser;
};

}  // namespace


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	FuzzedDataProvider FDP(a_Data, a_Size);
	const uint8_t Mode = FDP.ConsumeIntegralInRange<uint8_t>(0, 9);

	switch (Mode)
	{
		case 0:
		{
			// cHTTPMessageParser fed in arbitrary chunk sizes (simulating fragmented TCP reads):
			cNoopHTTPMessageCallbacks Callbacks;
			cHTTPMessageParser Parser(Callbacks);
			while (FDP.remaining_bytes() > 0)
			{
				const auto Chunk = FDP.ConsumeRandomLengthString(128);
				if (Chunk.empty())
				{
					break;
				}
				const size_t Consumed = Parser.Parse(Chunk.data(), Chunk.size());
				// Invariant: Parse() must either return npos (error) or <= Chunk.size():
				if ((Consumed != AString::npos) && (Consumed > Chunk.size()))
				{
					__builtin_trap();
				}
				if (Consumed == AString::npos)
				{
					Parser.Reset();
				}
				else if (Parser.IsFinished())
				{
					Parser.Reset();
				}
			}
			break;
		}
		case 1:
		{
			// cMultipartParser:
			const auto ContentType = FDP.ConsumeRandomLengthString(128);
			cNoopMultipartCallbacks Callbacks;
			cMultipartParser Parser(ContentType, Callbacks);
			while (FDP.remaining_bytes() > 0)
			{
				const auto Chunk = FDP.ConsumeRandomLengthString(128);
				if (Chunk.empty())
				{
					break;
				}
				Parser.Parse(Chunk.data(), Chunk.size());
			}
			break;
		}
		case 2:
		{
			// cTransferEncodingParser (chunked or identity):
			const bool Chunked = FDP.ConsumeBool();
			const size_t ContentLength = FDP.ConsumeIntegralInRange<size_t>(0, 65536);
			cNoopTransferCallbacks Callbacks;
			auto Parser = cTransferEncodingParser::Create(
				Callbacks,
				Chunked ? "chunked" : "identity",
				ContentLength
			);
			if (Parser != nullptr)
			{
				while (FDP.remaining_bytes() > 0)
				{
					const auto Chunk = FDP.ConsumeRandomLengthString(64);
					if (Chunk.empty())
					{
						break;
					}
					if (Parser->Parse(Chunk.data(), Chunk.size()) == AString::npos)
					{
						break;
					}
				}
				Parser->Finish();
			}
			break;
		}
		case 3:
		{
			// cUrlParser:
			const auto Url = FDP.ConsumeRemainingBytesAsString();
			AString Scheme, User, Pass, Host, Path, Query, Fragment;
			UInt16 Port = 0;
			(void)cUrlParser::Parse(Url, Scheme, User, Pass, Host, Port, Path, Query, Fragment);
			(void)cUrlParser::Validate(Url);
			(void)cUrlParser::ParseAuthorityPart(Url, User, Pass, Host, Port);
			break;
		}
		case 4:
		{
			// cNameValueParser:
			const bool AllowKeyOnly = FDP.ConsumeBool();
			cNameValueParser Parser(AllowKeyOnly);
			while (FDP.remaining_bytes() > 0)
			{
				const auto Chunk = FDP.ConsumeRandomLengthString(64);
				if (Chunk.empty())
				{
					break;
				}
				Parser.Parse(Chunk.data(), Chunk.size());
			}
			(void)Parser.Finish();
			break;
		}
		case 5:
		{
			// cHTTPFormParser (URL & FormUrlEncoded):
			const auto Kind = FDP.ConsumeBool() ? cHTTPFormParser::fpkURL : cHTTPFormParser::fpkFormUrlEncoded;
			cNoopFormCallbacks Callbacks;
			const auto Initial = FDP.ConsumeRandomLengthString(128);
			cHTTPFormParser Parser(Kind, Initial.data(), Initial.size(), Callbacks);
			while (FDP.remaining_bytes() > 0)
			{
				const auto Chunk = FDP.ConsumeRandomLengthString(64);
				if (Chunk.empty())
				{
					break;
				}
				Parser.Parse(Chunk.data(), Chunk.size());
			}
			(void)Parser.Finish();
			break;
		}
		case 6:
		{
			// cHTTPIncomingRequest + cHTTPFormParser(request, callbacks) including Multipart & Basic Auth:
			const uint8_t MethodIdx = FDP.ConsumeIntegralInRange<uint8_t>(0, 3);
			const char * Method = (MethodIdx == 0) ? "GET" : (MethodIdx == 1) ? "POST" : (MethodIdx == 2) ? "PUT" : "HEAD";
			const auto Url = FDP.ConsumeRandomLengthString(128);
			cHTTPIncomingRequest Req(Method, Url);
			const uint8_t CTKind = FDP.ConsumeIntegralInRange<uint8_t>(0, 3);
			if (CTKind == 0)
			{
				const auto Boundary = FDP.ConsumeRandomLengthString(32);
				Req.AddHeader("Content-Type", "multipart/form-data; boundary=" + Boundary);
			}
			else if (CTKind == 1)
			{
				Req.AddHeader("Content-Type", "application/x-www-form-urlencoded");
			}
			else if (CTKind == 2)
			{
				Req.AddHeader("Content-Type", FDP.ConsumeRandomLengthString(64));
			}
			if (FDP.ConsumeBool())
			{
				Req.AddHeader("Authorization", "Basic " + FDP.ConsumeRandomLengthString(64));
			}
			if (FDP.ConsumeBool())
			{
				Req.AddHeader("Connection", FDP.ConsumeRandomLengthString(24));
			}
			if (FDP.ConsumeBool())
			{
				Req.AddHeader("Content-Length", FDP.ConsumeRandomLengthString(24));
			}
			(void)Req.GetURLPath();
			(void)cHTTPFormParser::HasFormData(Req);

			cNoopFormCallbacks FormCB;
			cHTTPFormParser FormParser(Req, FormCB);
			while (FDP.remaining_bytes() > 0)
			{
				const auto Chunk = FDP.ConsumeRandomLengthString(128);
				if (Chunk.empty())
				{
					break;
				}
				FormParser.Parse(Chunk.data(), Chunk.size());
			}
			(void)FormParser.Finish();
			break;
		}
		case 7:
		{
			// Full end-to-end cHTTPServerConnection pipeline mirroring real cTCPLinkImpl
			// ownership (no extra stack shared_ptr held across OnReceivedData so ASan
			// catches any callback-triggered use-after-free of Connection/m_Parser!):
			cFuzzHTTPServerCallbacks ServerCB;
			cFuzzHTTPServer Server(ServerCB);
			std::weak_ptr<cFuzzHTTPConn> WeakConn;
			std::weak_ptr<cMockHTTPLink> WeakLink;
			{
				auto Conn = std::make_shared<cFuzzHTTPConn>(Server);
				auto Link = std::make_shared<cMockHTTPLink>(Conn);
				Link->m_Self = Link;
				Conn->OnLinkCreated(Link);
				WeakConn = Conn;
				WeakLink = Link;
			}
			while (FDP.remaining_bytes() > 0)
			{
				cFuzzHTTPConn * RawConn = nullptr;
				{
					auto LockedConn = WeakConn.lock();
					auto LockedLink = WeakLink.lock();
					if ((LockedConn == nullptr) || (LockedLink == nullptr) || LockedLink->m_Closed)
					{
						break;
					}
					RawConn = LockedConn.get();
				}
				const auto Chunk = FDP.ConsumeRandomLengthString(128);
				if (Chunk.empty())
				{
					break;
				}
				// Invoked without holding a stack shared_ptr, matching cTCPLinkImpl::ReadCallback:
				RawConn->OnReceivedData(Chunk.data(), Chunk.size());
			}
			if (auto LockedConn = WeakConn.lock())
			{
				LockedConn->OnRemoteClosed();
			}
			if (auto LockedLink = WeakLink.lock())
			{
				LockedLink->Close();
			}
			break;
		}
		case 8:
		{
			// Fixed-boundary multipart cHTTPFormParser so libFuzzer easily exercises
			// OnPartStart / OnPartHeader (Content-Disposition) / OnPartData / OnPartEnd:
			cHTTPIncomingRequest Req("POST", "/upload");
			Req.AddHeader("Content-Type", "multipart/form-data; boundary=BOUND");
			cNoopFormCallbacks FormCB;
			cHTTPFormParser FormParser(Req, FormCB);
			// Prepend an opening boundary half the time to jump straight into part headers:
			if (FDP.ConsumeBool())
			{
				static constexpr char kOpen[] = "--BOUND\r\n";
				FormParser.Parse(kOpen, sizeof(kOpen) - 1);
			}
			while (FDP.remaining_bytes() > 0)
			{
				const auto Chunk = FDP.ConsumeRandomLengthString(128);
				if (Chunk.empty())
				{
					break;
				}
				FormParser.Parse(Chunk.data(), Chunk.size());
			}
			(void)FormParser.Finish();
			break;
		}
		case 9:
		{
			// HTTP security property oracles:
			// 1) Request smuggling: conflicting Content-Length + Transfer-Encoding or differing
			//    duplicate Content-Length MUST be rejected (OnError, never OnBodyFinished).
			struct cTrackingCallbacks final : public cHTTPMessageParser::cCallbacks
			{
				bool SawError = false;
				bool SawBodyFinished = false;
				virtual void OnError(const AString &) override { SawError = true; }
				virtual void OnFirstLine(const AString &) override {}
				virtual void OnHeaderLine(const AString &, const AString &) override {}
				virtual void OnHeadersFinished(void) override {}
				virtual void OnBodyData(const void *, size_t) override {}
				virtual void OnBodyFinished(void) override { SawBodyFinished = true; }
			};

			const uint8_t Sub = FDP.ConsumeIntegralInRange<uint8_t>(0, 2);
			if (Sub == 0)
			{
				cTrackingCallbacks CB;
				cHTTPMessageParser Parser(CB);
				const size_t CL1 = FDP.ConsumeIntegralInRange<size_t>(0, 1024);
				const bool SmuggleCLTE = FDP.ConsumeBool();
				AString Req = "POST / HTTP/1.1\r\nHost: localhost\r\n";
				if (SmuggleCLTE)
				{
					Req += fmt::format("Content-Length: {}\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n", CL1);
				}
				else
				{
					const size_t CL2 = CL1 + 1 + FDP.ConsumeIntegralInRange<size_t>(0, 16);
					Req += fmt::format("Content-Length: {}\r\nContent-Length: {}\r\n\r\n", CL1, CL2);
				}
				const size_t Res = Parser.Parse(Req.data(), Req.size());
				if ((Res != AString::npos) || !CB.SawError || CB.SawBodyFinished)
				{
					__builtin_trap();
				}
			}
			else if (Sub == 1)
			{
				// 2) cHTTPMessage::AppendToData must not emit duplicate Content-Type/Content-Length headers:
				cHTTPOutgoingResponse Resp;
				Resp.SetContentType("text/plain");
				Resp.SetContentLength(FDP.ConsumeIntegralInRange<size_t>(0, 1024));
				Resp.AddHeader("content-type", "text/html");
				Resp.AddHeader("CONTENT-LENGTH", "9999");
				Resp.AddHeader("X-Fuzz", FDP.ConsumeRandomLengthString(32));
				AString Out;
				Resp.AppendToData(Out);
				const AString Lower = StrToLower(Out);
				// Check actual header line starts ("\r\ncontent-type:" / "\r\ncontent-length:") so
				// arbitrary header values don't false-positive while CRLF injection or duplicate headers trap:
				const auto FirstCT = Lower.find("\r\ncontent-type:");
				const auto FirstCL = Lower.find("\r\ncontent-length:");
				if ((FirstCT != AString::npos) && (Lower.find("\r\ncontent-type:", FirstCT + 1) != AString::npos))
				{
					__builtin_trap();
				}
				if ((FirstCL != AString::npos) && (Lower.find("\r\ncontent-length:", FirstCL + 1) != AString::npos))
				{
					__builtin_trap();
				}
			}
			else
			{
				// 3) cUrlParser IPv6 host stripping oracle: parsed Host must never retain '[' or ']':
				const AString Addr = FDP.ConsumeRandomLengthString(48);
				const AString Url = "http://[" + Addr + "]:8080/test";
				AString Scheme, User, Pass, Host, Path, Query, Fragment;
				UInt16 Port = 0;
				auto [Ok, Err] = cUrlParser::Parse(Url, Scheme, User, Pass, Host, Port, Path, Query, Fragment);
				(void)Err;
				if (Ok && !Host.empty() && ((Host.front() == '[') || (Host.back() == ']')))
				{
					__builtin_trap();
				}
			}
			break;
		}
	}

	return 0;
}
