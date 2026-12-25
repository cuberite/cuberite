// FuzzUrlClient.cpp
// libFuzzer harness for Cuberite's HTTP/HTTPS client stack (src/HTTP/UrlClient.cpp):
//   - cUrlClient::Request / Get / Post / Put / BlockingRequest
//   - cUrlClientRequest redirect state machine (300/301/302/303/307, MaxRedirects, circular redirects)
//   - cHttpSchemeHandler HTTP response parsing (fragmented reads, chunked TE, malformed status lines,
//     error callbacks, mid-stream OnRemoteClosed / OnError, TLS options OwnCert/OwnPrivKey/TrustedRootCAs)
//   - Deterministic in-memory mock cNetwork::Connect (zero network I/O, exercises real Close()/lifetime UAFs)

#include "Globals.h"
#include "HTTP/UrlClient.h"
#include "OSSupport/Network.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <fuzzer/FuzzedDataProvider.h>


namespace
{

struct MockConnectionPlan
{
	struct Step
	{
		bool ConnectSucceeds = true;
		bool QueueSucceeds = true;
		bool TlsSucceeds = true;
		bool DisconnectMidHandshake = false;
		bool OneByteSplit = false;
		bool FailSend = false;
		std::vector<std::string> ResponseChunks;
		bool SendRemoteClosed = false;
		bool SendLinkError = false;
	};

	std::vector<Step> Steps;
	size_t NextStep = 0;
};

thread_local MockConnectionPlan * g_ActivePlan = nullptr;

class cFuzzUrlLink final : public cTCPLink
{
public:
	cFuzzUrlLink(cCallbacksPtr a_Callbacks, std::string a_Host) :
		cTCPLink(std::move(a_Callbacks)),
		m_Host(std::move(a_Host))
	{
	}

	std::shared_ptr<cFuzzUrlLink> m_Self;
	std::string m_Host;
	std::string m_SentData;
	bool m_ValidatedRequest = false;
	bool m_Closed = false;
	bool m_TlsSucceeds = true;
	bool m_StartedTls = false;
	bool m_FailSend = false;

	void ValidateSentHttpHeaders()
	{
		if (m_ValidatedRequest)
		{
			return;
		}
		const size_t HeaderEnd = m_SentData.find("\r\n\r\n");
		if (HeaderEnd == std::string::npos)
		{
			return;
		}
		m_ValidatedRequest = true;

		const std::string Head = m_SentData.substr(0, HeaderEnd);
		// Must never contain NUL bytes in HTTP request headers:
		if (Head.find('\0') != std::string::npos)
		{
			__builtin_trap();
		}

		// Split header block strictly by \r\n and validate request line + every header line:
		size_t Pos = 0;
		bool FirstLine = true;
		bool SawHostHeader = false;
		while (Pos <= Head.size())
		{
			size_t Next = Head.find("\r\n", Pos);
			const std::string Line = (Next == std::string::npos) ? Head.substr(Pos) : Head.substr(Pos, Next - Pos);
			// No bare CR or LF inside any line (catches outbound header/request splitting):
			if ((Line.find('\r') != std::string::npos) || (Line.find('\n') != std::string::npos))
			{
				__builtin_trap();
			}
			if (FirstLine)
			{
				FirstLine = false;
				// Request line must end with " HTTP/1.1" or " HTTP/1.0":
				if ((Line.size() < 10) ||
					((Line.rfind(" HTTP/1.1") != Line.size() - 9) && (Line.rfind(" HTTP/1.0") != Line.size() - 9)))
				{
					__builtin_trap();
				}
			}
			else
			{
				const size_t Colon = Line.find(':');
				if ((Colon == std::string::npos) || (Colon == 0))
				{
					__builtin_trap();
				}
				std::string Key = Line.substr(0, Colon);
				std::string Val = Line.substr(Colon + 1);
				while (!Val.empty() && ((Val[0] == ' ') || (Val[0] == '\t')))
				{
					Val.erase(Val.begin());
				}
				if (NoCaseCompare(Key, "Host") == 0)
				{
					SawHostHeader = true;
					// RFC 9110: IPv6 literal hosts MUST be bracketed in Host: header!
					if (m_Host.find(':') != std::string::npos)
					{
						if (Val.empty() || (Val.front() != '[') || (Val.find(']') == std::string::npos))
						{
							__builtin_trap();
						}
					}
				}
			}
			if (Next == std::string::npos)
			{
				break;
			}
			Pos = Next + 2;
		}
		if (!SawHostHeader)
		{
			__builtin_trap();
		}
	}

	virtual bool Send(const void * a_Data, size_t a_Length) override
	{
		if (m_Closed || m_FailSend)
		{
			return false;
		}
		if ((a_Length > 0) && (a_Data != nullptr))
		{
			const auto * Bytes = static_cast<const char *>(a_Data);
			if (m_SentData.size() < 65536)
			{
				const size_t Take = std::min<size_t>(a_Length, 65536 - m_SentData.size());
				m_SentData.append(Bytes, Take);
				ValidateSentHttpHeaders();
			}
		}
		return true;
	}

	virtual AString GetLocalIP(void) const override { return "127.0.0.1"; }
	virtual UInt16 GetLocalPort(void) const override { return 43210; }
	virtual AString GetRemoteIP(void) const override { return "127.0.0.1"; }
	virtual UInt16 GetRemotePort(void) const override { return 80; }
	virtual void Shutdown(void) override { m_Closed = true; }
	virtual void Close(void) override
	{
		m_Closed = true;
		m_Self.reset();
	}

	virtual AString StartTLSClient(cX509CertPtr, cCryptoKeyPtr, cX509CertPtr) override
	{
		if (!m_TlsSucceeds)
		{
			return "Fuzz simulated TLS client error";
		}
		m_StartedTls = true;
		return {};
	}

	virtual AString StartTLSServer(cX509CertPtr, cCryptoKeyPtr, const AString &) override { return {}; }
};

class cNoopUrlCallbacks final : public cUrlClient::cCallbacks
{
public:
	virtual void OnConnected(cTCPLink &) override {}
	virtual bool OnCertificateReceived() override { return true; }
	virtual void OnTlsHandshakeCompleted() override {}
	virtual void OnRequestSent() override {}
	virtual void OnStatusLine(const AString &, int, const AString &) override {}
	virtual void OnHeader(const AString &, const AString &) override {}
	virtual void OnHeadersFinished() override {}
	virtual void OnBodyData(const void *, size_t) override {}
	virtual void OnBodyFinished() override {}
	virtual void OnError(const AString &) override {}
	virtual void OnRedirecting(const AString &) override {}
};

}  // namespace


// Deterministic in-memory mock for cNetwork::Connect used by src/HTTP/UrlClient.cpp:
bool cNetwork::Connect(
	const AString & a_Host,
	UInt16,
	cConnectCallbacksPtr a_ConnectCallbacks,
	cTCPLink::cCallbacksPtr a_LinkCallbacks
)
{
	if ((g_ActivePlan == nullptr) || (g_ActivePlan->NextStep >= g_ActivePlan->Steps.size()))
	{
		return false;
	}

	const auto Step = g_ActivePlan->Steps[g_ActivePlan->NextStep++];
	if (!Step.QueueSucceeds)
	{
		return false;
	}

	if (!Step.ConnectSucceeds)
	{
		if (a_ConnectCallbacks != nullptr)
		{
			a_ConnectCallbacks->OnError(-1, "Fuzz simulated connect error");
		}
		return true;
	}

	auto Link = std::make_shared<cFuzzUrlLink>(a_LinkCallbacks, a_Host);
	Link->m_Self = Link;
	Link->m_TlsSucceeds = Step.TlsSucceeds;
	Link->m_FailSend = Step.FailSend;
	std::weak_ptr<cFuzzUrlLink> WeakLink = Link;
	std::weak_ptr<cTCPLink::cCallbacks> WeakCB = a_LinkCallbacks;

	// Drop local strong references so Close() frees Link/Callbacks just like real TCPLinkImpl:
	a_LinkCallbacks.reset();

	if (auto StrongCB = WeakCB.lock())
	{
		StrongCB->OnLinkCreated(Link);
	}
	if (a_ConnectCallbacks != nullptr)
	{
		a_ConnectCallbacks->OnConnected(*Link);
		a_ConnectCallbacks.reset();
	}
	Link.reset();

	// Fault injection: disconnect mid-TLS-handshake before OnTlsHandshakeCompleted():
	if (Step.DisconnectMidHandshake)
	{
		if (auto Alive = WeakLink.lock())
		{
			if (!Alive->m_Closed)
			{
				if (auto StrongCB = WeakCB.lock())
				{
					StrongCB->OnRemoteClosed();
				}
			}
		}
	}

	// If TLS was started by UrlClient and succeeded, notify handshake completion so HTTPS SendRequest() runs:
	if (Step.TlsSucceeds && !Step.DisconnectMidHandshake)
	{
		if (auto Alive = WeakLink.lock())
		{
			if (!Alive->m_Closed && Alive->m_StartedTls)
			{
				if (auto StrongCB = WeakCB.lock())
				{
					StrongCB->OnTlsHandshakeCompleted();
				}
			}
		}
	}

	// Deliver fuzzed response chunks (optionally split into 1-byte TCP reads):
	for (const auto & Chunk : Step.ResponseChunks)
	{
		if (Step.OneByteSplit && (Chunk.size() <= 256))
		{
			for (char Byte : Chunk)
			{
				auto Alive = WeakLink.lock();
				if ((Alive == nullptr) || Alive->m_Closed)
				{
					break;
				}
				auto StrongCB = WeakCB.lock();
				if (StrongCB == nullptr)
				{
					break;
				}
				StrongCB->OnReceivedData(&Byte, 1);
			}
			continue;
		}
		auto Alive = WeakLink.lock();
		if ((Alive == nullptr) || Alive->m_Closed)
		{
			break;
		}
		auto StrongCB = WeakCB.lock();
		if (StrongCB == nullptr)
		{
			break;
		}
		StrongCB->OnReceivedData(Chunk.data(), Chunk.size());
	}

	if (Step.SendLinkError)
	{
		if (auto Alive = WeakLink.lock())
		{
			if (!Alive->m_Closed)
			{
				if (auto StrongCB = WeakCB.lock())
				{
					StrongCB->OnError(-2, "Fuzz simulated link error");
				}
			}
		}
	}

	if (Step.SendRemoteClosed)
	{
		if (auto Alive = WeakLink.lock())
		{
			if (!Alive->m_Closed)
			{
				if (auto StrongCB = WeakCB.lock())
				{
					StrongCB->OnRemoteClosed();
				}
			}
		}
	}

	// Clean up remaining self-reference if still open:
	if (auto Alive = WeakLink.lock())
	{
		Alive->Close();
	}

	return true;
}


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	if (a_Size < 4)
	{
		return 0;
	}

	FuzzedDataProvider FDP(a_Data, a_Size);
	const uint8_t Mode = FDP.ConsumeIntegralInRange<uint8_t>(0, 2);

	MockConnectionPlan Plan;
	const size_t NumSteps = FDP.ConsumeIntegralInRange<size_t>(1, 4);
	for (size_t s = 0; (s < NumSteps) && (FDP.remaining_bytes() > 0); ++s)
	{
		MockConnectionPlan::Step Step;
		Step.QueueSucceeds = FDP.ConsumeProbability<double>() > 0.05;
		Step.ConnectSucceeds = FDP.ConsumeProbability<double>() > 0.1;
		Step.TlsSucceeds = FDP.ConsumeBool();
		Step.DisconnectMidHandshake = FDP.ConsumeProbability<double>() < 0.15;
		Step.OneByteSplit = FDP.ConsumeProbability<double>() < 0.25;
		Step.FailSend = FDP.ConsumeProbability<double>() < 0.15;
		Step.SendRemoteClosed = FDP.ConsumeBool();
		Step.SendLinkError = FDP.ConsumeBool();

		const size_t NumChunks = FDP.ConsumeIntegralInRange<size_t>(0, 6);
		for (size_t c = 0; (c < NumChunks) && (FDP.remaining_bytes() > 0); ++c)
		{
			if ((c == 0) && FDP.ConsumeBool())
			{
				// Seed realistic HTTP response prefixes (200 / 301 / 302 / 307) to explore deeper states:
				static const char * const kPrefixes[] = {
					"HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\ntest",
					"HTTP/1.1 302 Found\r\nLocation: http://127.0.0.1/next\r\nContent-Length: 0\r\n\r\n",
					"HTTP/1.1 301 Moved\r\nlocation: https://127.0.0.1:443/tls\r\nContent-Length: 0\r\n\r\n",
					"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n",
				};
				std::string Chunk = kPrefixes[FDP.ConsumeIntegralInRange<size_t>(0, 3)];
				Chunk += FDP.ConsumeRandomLengthString(256);
				Step.ResponseChunks.push_back(std::move(Chunk));
			}
			else
			{
				Step.ResponseChunks.push_back(FDP.ConsumeRandomLengthString(512));
			}
		}
		Plan.Steps.push_back(std::move(Step));
	}

	AStringMap Headers;
	const size_t NumHeaders = FDP.ConsumeIntegralInRange<size_t>(0, 4);
	for (size_t h = 0; (h < NumHeaders) && (FDP.remaining_bytes() > 0); ++h)
	{
		auto K = FDP.ConsumeRandomLengthString(32);
		auto V = FDP.ConsumeRandomLengthString(64);
		Headers[K] = V;
	}

	AStringMap Options;
	if (FDP.ConsumeBool())
	{
		Options["MaxRedirects"] = std::to_string(FDP.ConsumeIntegralInRange<int>(-1, 5));
	}
	if (FDP.ConsumeBool())
	{
		Options["TrustedRootCAs"] = FDP.ConsumeRandomLengthString(256);
	}
	if (FDP.ConsumeBool())
	{
		Options["OwnCert"] = FDP.ConsumeRandomLengthString(128);
		Options["OwnPrivKey"] = FDP.ConsumeRandomLengthString(128);
		Options["OwnPrivKeyPassword"] = FDP.ConsumeRandomLengthString(16);
	}

	std::string Url;
	if (FDP.ConsumeBool())
	{
		static const char * const kSeedUrls[] = {
			"http://127.0.0.1:80/test",
			"https://127.0.0.1:443/test",
			"http://[::1]:8080/test?a=1",
			"https://[2001:db8::1]/test",
		};
		Url = kSeedUrls[FDP.ConsumeIntegralInRange<size_t>(0, 3)];
	}
	else
	{
		Url = FDP.ConsumeRandomLengthString(128);
	}
	std::string Body = FDP.ConsumeRandomLengthString(128);

	g_ActivePlan = &Plan;

	switch (Mode)
	{
		case 0:
		{
			auto CB = std::make_shared<cNoopUrlCallbacks>();
			(void)cUrlClient::Get(Url, std::move(CB), std::move(Headers), Body, Options);
			break;
		}
		case 1:
		{
			auto CB = std::make_shared<cNoopUrlCallbacks>();
			const std::string Method = FDP.ConsumeBool() ? "POST" : FDP.ConsumeRandomLengthString(16);
			(void)cUrlClient::Request(Method, Url, std::move(CB), std::move(Headers), Body, Options);
			break;
		}
		case 2:
		{
			auto CB = std::make_shared<cNoopUrlCallbacks>();
			(void)cUrlClient::Put(Url, std::move(CB), std::move(Headers), Body, Options);
			break;
		}
	}

	g_ActivePlan = nullptr;
	return 0;
}
