
// HTTPRegressionTest.cpp

// Offline regression tests for HTTP message sanitization, envelope limits, chunked extensions, and IPv6 URLs

#include "Globals.h"
#include "../TestHelpers.h"
#include "HTTP/EnvelopeParser.h"
#include "HTTP/HTTPMessage.h"
#include "HTTP/HTTPMessageParser.h"
#include "HTTP/TransferEncodingParser.h"
#include "HTTP/UrlParser.h"





namespace
{

class cNullEnvelopeCallbacks:
	public cEnvelopeParser::cCallbacks
{
	virtual void OnHeaderLine(const AString &, const AString &) override {}
};





class cChunkCollectCallbacks:
	public cTransferEncodingParser::cCallbacks
{
public:
	AString m_Body;
	bool m_Error = false;
	bool m_Finished = false;

	virtual void OnError(const AString &) override { m_Error = true; }
	virtual void OnBodyData(const void * a_Data, size_t a_Size) override
	{
		m_Body.append(static_cast<const char *>(a_Data), a_Size);
	}
	virtual void OnBodyFinished(void) override { m_Finished = true; }
};





static void TestHeaderSanitization(void)
{
	cHTTPOutgoingResponse Resp;
	Resp.SetContentType("text/html\r\nX-Injected: yes");
	Resp.AddHeader("X-Test\r\nEvil", "val\r\nSet-Cookie: bad=1");

	AString Out;
	Resp.AppendToData(Out);
	TEST_EQUAL(Out.find("\r\nX-Injected:"), AString::npos);
	TEST_EQUAL(Out.find("\r\nSet-Cookie:"), AString::npos);
	TEST_EQUAL(Out.find("\r\nEvil"), AString::npos);
}





static void TestEnvelopeLineCap(void)
{
	// 1. Exceed MAX_ENVELOPE_LINE_LENGTH (16384) without ever sending a newline:
	{
		cNullEnvelopeCallbacks Cb;
		cEnvelopeParser Parser(Cb);
		AString LongLine(20000, 'A');
		TEST_EQUAL(Parser.Parse(LongLine.data(), LongLine.size()), AString::npos);
	}

	// 2. Single chunk containing a complete line exceeding 16384 bytes:
	{
		cNullEnvelopeCallbacks Cb;
		cEnvelopeParser Parser(Cb);
		AString HugeHeader = "X-Huge: " + AString(20000, 'B') + "\r\n\r\n";
		TEST_EQUAL(Parser.Parse(HugeHeader.data(), HugeHeader.size()), AString::npos);
	}

	// 3. Single chunk containing a valid line followed by an oversized trailing line without CRLF:
	{
		cNullEnvelopeCallbacks Cb;
		cEnvelopeParser Parser(Cb);
		AString Mixed = "A: 1\r\n" + AString(20000, 'C');
		TEST_EQUAL(Parser.Parse(Mixed.data(), Mixed.size()), AString::npos);
	}

	// 4. obs-fold accumulation exceeding 16384 bytes:
	{
		cNullEnvelopeCallbacks Cb;
		cEnvelopeParser Parser(Cb);
		AString First = "X-Fold: " + AString(10000, 'D') + "\r\n";
		AString Cont = " " + AString(10000, 'E') + "\r\n";
		TEST_EQUAL(Parser.Parse(First.data(), First.size()), First.size());
		TEST_EQUAL(Parser.Parse(Cont.data(), Cont.size()), AString::npos);
	}
}





static void TestChunkedExtensions(void)
{
	// RFC 9112 section 7.1.1 quoted-string chunk extension must be accepted:
	{
		cChunkCollectCallbacks Cb;
		auto Parser = cTransferEncodingParser::Create(Cb, "chunked", 0);
		TEST_NOTEQUAL(Parser, nullptr);
		const AString Data = "4;ext=\"a b\"\r\nWiki\r\n0\r\n\r\n";
		const auto Rem = Parser->Parse(Data.data(), Data.size());
		TEST_FALSE(Cb.m_Error);
		TEST_TRUE(Cb.m_Finished);
		TEST_EQUAL(Rem, 0);
		TEST_EQUAL(Cb.m_Body, "Wiki");
	}

	// CTL characters inside chunk extension must still be rejected:
	{
		cChunkCollectCallbacks Cb;
		auto Parser = cTransferEncodingParser::Create(Cb, "chunked", 0);
		TEST_NOTEQUAL(Parser, nullptr);
		const AString Bad("4;ext=\x01\r\nWiki\r\n0\r\n\r\n", 20);
		Parser->Parse(Bad.data(), Bad.size());
		TEST_TRUE(Cb.m_Error);
	}
}





class cMsgErrorCallbacks:
	public cHTTPMessageParser::cCallbacks
{
public:
	bool m_Error = false;
	bool m_BodyFinished = false;

	virtual void OnError(const AString &) override { m_Error = true; }
	virtual void OnFirstLine(const AString &) override {}
	virtual void OnHeaderLine(const AString &, const AString &) override {}
	virtual void OnHeadersFinished(void) override {}
	virtual void OnBodyData(const void *, size_t) override {}
	virtual void OnBodyFinished(void) override { m_BodyFinished = true; }
};





static void TestEmptyTransferEncodingRejected(void)
{
	cMsgErrorCallbacks Cb;
	cHTTPMessageParser Parser(Cb);
	const AString Req = "POST / HTTP/1.1\r\nHost: localhost\r\nTransfer-Encoding:\r\n\r\n";
	Parser.Parse(Req.data(), Req.size());
	TEST_TRUE(Cb.m_Error);
	TEST_FALSE(Cb.m_BodyFinished);
}





static void TestIPv6UrlParsing(void)
{
	AString Scheme, User, Pass, Host, Path, Query, Frag;
	UInt16 Port = 0;
	const auto Res = cUrlParser::Parse("http://[::1]:8080/path?q=1", Scheme, User, Pass, Host, Port, Path, Query, Frag);
	TEST_TRUE(Res.first);
	TEST_EQUAL(Scheme, "http");
	TEST_EQUAL(Host, "::1");
	TEST_EQUAL(Port, 8080);
	TEST_EQUAL(Path, "/path");
	TEST_EQUAL(Query, "q=1");
}

}  // namespace (anonymous)





IMPLEMENT_TEST_MAIN("HTTPRegression",
	TestHeaderSanitization();
	TestEnvelopeLineCap();
	TestChunkedExtensions();
	TestEmptyTransferEncodingRejected();
	TestIPv6UrlParsing();
)
