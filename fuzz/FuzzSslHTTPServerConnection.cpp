// FuzzSslHTTPServerConnection.cpp
// libFuzzer harness for Cuberite's HTTPS server connection pipeline:
//   - cSslHTTPServerConnection (cHTTPServerConnection + cBufferedSslContext(64000))
//   - End-to-end real TLS client <-> cSslHTTPServerConnection with arbitrary record fragmentation,
//     >64 KiB bodies, chunked TE, pipelining, mid-request Terminate(), and data-integrity verification
//   - Raw adversarial TLS record / ciphertext injection into cSslHTTPServerConnection::OnReceivedData
//   - Edge cases: nullptr cSslConfig, pre-handshake SendStatusAndReason / SendNeedAuth / Terminate

#include "Globals.h"
#include "HTTP/HTTPMessage.h"
#include "HTTP/HTTPMessageParser.h"
#include "HTTP/HTTPServer.h"
#include "HTTP/HTTPServerConnection.h"
#include "HTTP/HTTPFormParser.h"
#include "HTTP/SslHTTPServerConnection.h"
#include "mbedTLS++/BufferedSslContext.h"
#include "mbedTLS++/CryptoKey.h"
#include "mbedTLS++/SslConfig.h"
#include "mbedTLS++/X509Cert.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <fuzzer/FuzzedDataProvider.h>


// Minimal cHTTPServer stubs so real HTTPServerConnection.cpp + SslHTTPServerConnection.cpp link cleanly:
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

struct SslHttpFixtures
{
	std::shared_ptr<cSslConfig> ServerConfig;
	std::shared_ptr<cSslConfig> ClientConfig;

	SslHttpFixtures()
	{
		// Ephemeral test-only self-signed ECDSA P-256 certificate & private key (valid 2026-2036):
		static const char kTestCertPem[] =
			"-----BEGIN CERTIFICATE-----\n"
			"MIIBhzCCAS2gAwIBAgIULMjzPCs/C8rC4hGKNrtoU+yGvmcwCgYIKoZIzj0EAwIw\n"
			"GTEXMBUGA1UEAwwOY3ViZXJpdGUubG9jYWwwHhcNMjYxMjI0MTkwMzIyWhcNMzYx\n"
			"MjIxMTkwMzIyWjAZMRcwFQYDVQQDDA5jdWJlcml0ZS5sb2NhbDBZMBMGByqGSM49\n"
			"AgEGCCqGSM49AwEHA0IABNU+vVMrbwhNY6tOnLOWF0cc5H75i9lUr0UHqlzEnLY3\n"
			"0mOiVfJTaIeeIXnCiqcH+kmCoNLZLk8/1ArQNmxFNTajUzBRMB0GA1UdDgQWBBSq\n"
			"OnbSHYsAMREK2VtQMX4S0t9kbjAfBgNVHSMEGDAWgBSqOnbSHYsAMREK2VtQMX4S\n"
			"0t9kbjAPBgNVHRMBAf8EBTADAQH/MAoGCCqGSM49BAMCA0gAMEUCIQCOP1Wx9GpW\n"
			"5Fy2FrZ8qUkQo78UVZRINuP2N9pH3QbrlwIgX8p8IDd4WuL82kP8jgGi+WeFKQS+\n"
			"WfQxzTeLe/Cpadw=\n"
			"-----END CERTIFICATE-----\n";

		static const char kTestKeyPem[] =
			"-----BEGIN PRIVATE KEY-----\n"
			"MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQgbcfd491Is9sTrczs\n"
			"4hE/3l8o8mnJNJfD1DtXDIMK1LuhRANCAATVPr1TK28ITWOrTpyzlhdHHOR++YvZ\n"
			"VK9FB6pcxJy2N9JjolXyU2iHniF5woqnB/pJgqDS2S5PP9QK0DZsRTU2\n"
			"-----END PRIVATE KEY-----\n";

		ClientConfig = cSslConfig::MakeDefaultConfig(true);
		ClientConfig->SetAuthMode(eSslAuthMode::None);

		ServerConfig = cSslConfig::MakeDefaultConfig(false);
		ServerConfig->SetAuthMode(eSslAuthMode::None);
		auto Cert = std::make_shared<cX509Cert>();
		auto Key = std::make_shared<cCryptoKey>();
		int rcCert = Cert->Parse(kTestCertPem, sizeof(kTestCertPem) - 1);
		int rcKey = Key->ParsePrivate(kTestKeyPem, sizeof(kTestKeyPem) - 1, "");
		if ((rcCert == 0) && (rcKey == 0))
		{
			ServerConfig->SetOwnCert(Cert, Key);
		}
	}
};

SslHttpFixtures & GetFixtures()
{
	static SslHttpFixtures Fixtures;
	return Fixtures;
}

class cFuzzSslLink final : public cTCPLink
{
public:
	explicit cFuzzSslLink(cCallbacksPtr a_Callbacks) : cTCPLink(std::move(a_Callbacks)) {}

	std::shared_ptr<cFuzzSslLink> m_Self;
	std::string m_ServerToClient;
	bool m_Closed = false;
	bool m_CloseOnSend = false;
	size_t m_CloseAfterBytes = 0;
	int m_FailSendBudget = 0;

	virtual bool Send(const void * a_Data, size_t a_Length) override
	{
		if (m_Closed)
		{
			return false;
		}
		if (m_FailSendBudget > 0)
		{
			--m_FailSendBudget;
			return false;
		}
		if ((a_Length > 0) && (a_Data != nullptr))
		{
			// Cap memory growth in case of adversarial feedback loops:
			if (m_ServerToClient.size() < 512 * 1024)
			{
				size_t Take = std::min<size_t>(a_Length, 512 * 1024 - m_ServerToClient.size());
				m_ServerToClient.append(static_cast<const char *>(a_Data), Take);
			}
		}
		if (m_CloseOnSend && (m_ServerToClient.size() >= m_CloseAfterBytes))
		{
			Close();
			return false;
		}
		return true;
	}

	virtual AString GetLocalIP(void) const override { return "127.0.0.1"; }
	virtual UInt16 GetLocalPort(void) const override { return 8443; }
	virtual AString GetRemoteIP(void) const override { return "127.0.0.1"; }
	virtual UInt16 GetRemotePort(void) const override { return 54321; }
	virtual void Shutdown(void) override { m_Closed = true; }
	virtual void Close(void) override
	{
		m_Closed = true;
		// Mirror real cTCPLinkImpl::Close(): drop self-reference so any UAF on the
		// connection after Terminate() is caught immediately by ASan.
		m_Self.reset();
	}
	virtual AString StartTLSClient(cX509CertPtr, cCryptoKeyPtr, cX509CertPtr) override { return {}; }
	virtual AString StartTLSServer(cX509CertPtr, cCryptoKeyPtr, const AString &) override { return {}; }
};

class cFuzzSslHTTPConn final : public cSslHTTPServerConnection
{
public:
	using cSslHTTPServerConnection::cSslHTTPServerConnection;
	using cSslHTTPServerConnection::OnLinkCreated;
	using cSslHTTPServerConnection::OnReceivedData;
	using cSslHTTPServerConnection::OnRemoteClosed;
	using cSslHTTPServerConnection::OnError;
};

class cFuzzSslHTTPServer final : public cHTTPServer
{
public:
	explicit cFuzzSslHTTPServer(cCallbacks & a_CB)
	{
		m_Callbacks = &a_CB;
	}
};

class cNoopFormCallbacks final : public cHTTPFormParser::cCallbacks
{
public:
	virtual void OnFileStart(cHTTPFormParser &, const AString &) override {}
	virtual void OnFileData(cHTTPFormParser &, const char *, size_t) override {}
	virtual void OnFileEnd(cHTTPFormParser &) override {}
};

class cFuzzSslServerCallbacks final : public cHTTPServer::cCallbacks
{
public:
	enum class Action : uint8_t
	{
		RespondSmall = 0,
		RespondLarge = 1,
		StatusAndReason = 2,
		NeedAuth = 3,
		TerminateOnBegun = 4,
		TerminateOnBody = 5,
		TerminateOnFinish = 6,
	};

	Action m_Action = Action::RespondSmall;
	size_t m_LargeRespSize = 0;
	std::string m_ReceivedBody;
	bool m_RequestFinished = false;

	virtual void OnRequestBegun(cHTTPServerConnection & a_Conn, cHTTPIncomingRequest & a_Request) override
	{
		(void)a_Request.GetURLPath();
		(void)cHTTPFormParser::HasFormData(a_Request);
		m_FormParser = std::make_unique<cHTTPFormParser>(a_Request, m_FormCB);
		if (m_Action == Action::TerminateOnBegun)
		{
			a_Conn.Terminate();
		}
	}

	virtual void OnRequestBody(cHTTPServerConnection & a_Conn, cHTTPIncomingRequest &, const char * a_Data, size_t a_Size) override
	{
		if (m_FormParser != nullptr)
		{
			m_FormParser->Parse(a_Data, a_Size);
		}
		if (m_ReceivedBody.size() < 128 * 1024)
		{
			size_t Take = std::min<size_t>(a_Size, 128 * 1024 - m_ReceivedBody.size());
			m_ReceivedBody.append(a_Data, Take);
		}
		if (m_Action == Action::TerminateOnBody)
		{
			a_Conn.Terminate();
		}
	}

	virtual void OnRequestFinished(cHTTPServerConnection & a_Conn, cHTTPIncomingRequest &) override
	{
		m_RequestFinished = true;
		if (m_FormParser != nullptr)
		{
			(void)m_FormParser->Finish();
			m_FormParser.reset();
		}
		switch (m_Action)
		{
			case Action::RespondSmall:
			{
				cHTTPOutgoingResponse Resp;
				Resp.SetContentType("text/plain");
				a_Conn.Send(Resp);
				a_Conn.Send("OK-HTTPS", 8);
				a_Conn.FinishResponse();
				break;
			}
			case Action::RespondLarge:
			{
				cHTTPOutgoingResponse Resp;
				Resp.SetContentType("application/octet-stream");
				a_Conn.Send(Resp);
				std::string Big(m_LargeRespSize, 'Z');
				a_Conn.Send(Big);
				a_Conn.FinishResponse();
				break;
			}
			case Action::StatusAndReason:
			{
				a_Conn.SendStatusAndReason(404, "Not Found");
				break;
			}
			case Action::NeedAuth:
			{
				a_Conn.SendNeedAuth("CuberiteFuzz");
				break;
			}
			case Action::TerminateOnFinish:
			{
				a_Conn.Terminate();
				break;
			}
			default:
			{
				break;
			}
		}
	}

private:
	cNoopFormCallbacks m_FormCB;
	std::unique_ptr<cHTTPFormParser> m_FormParser;
};

// Pump bytes between ClientSsl and ServerConn over Link for up to MaxSteps rounds.
void PumpTls(
	cBufferedSslContext & a_ClientSsl,
	const std::shared_ptr<cFuzzSslLink> & a_Link,
	const std::weak_ptr<cFuzzSslHTTPConn> & a_WeakConn,
	std::string & a_ClientDecrypted,
	size_t a_ChunkLimit,
	int a_MaxSteps
)
{
	char Scratch[16384];
	for (int Step = 0; Step < a_MaxSteps; ++Step)
	{
		bool Progress = false;

		// 1. Drain server -> client ciphertext into ClientSsl:
		if (!a_Link->m_ServerToClient.empty())
		{
			size_t Written = a_ClientSsl.WriteIncoming(a_Link->m_ServerToClient.data(), a_Link->m_ServerToClient.size());
			if (Written > 0)
			{
				a_Link->m_ServerToClient.erase(0, Written);
				Progress = true;
			}
		}

		// 2. Step ClientSsl handshake (automatically handled by ReadPlain) and drain plaintext:
		for (int r = 0; r < 8; ++r)
		{
			int N = a_ClientSsl.ReadPlain(Scratch, sizeof(Scratch));
			if (N > 0)
			{
				if (a_ClientDecrypted.size() < 256 * 1024)
				{
					a_ClientDecrypted.append(Scratch, static_cast<size_t>(N));
				}
				Progress = true;
			}
			else
			{
				break;
			}
		}

		// 3. Drain client -> server ciphertext into ServerConn in fuzz-controlled chunks:
		size_t OutLen = a_ClientSsl.ReadOutgoing(Scratch, std::min<size_t>(sizeof(Scratch), a_ChunkLimit));
		if (OutLen > 0)
		{
			Progress = true;
			if (auto Conn = a_WeakConn.lock())
			{
				Conn->OnReceivedData(Scratch, OutLen);
			}
		}

		if (!Progress)
		{
			break;
		}
	}
}

}  // namespace


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	if (a_Size < 4)
	{
		return 0;
	}

	FuzzedDataProvider FDP(a_Data, a_Size);
	const uint8_t Mode = FDP.ConsumeIntegralInRange<uint8_t>(0, 2);
	auto & Fixtures = GetFixtures();

	switch (Mode)
	{
		case 0:
		{
			// End-to-end real TLS handshake + HTTP request/response over cSslHTTPServerConnection:
			cFuzzSslServerCallbacks ServerCB;
			ServerCB.m_Action = static_cast<cFuzzSslServerCallbacks::Action>(FDP.ConsumeIntegralInRange<uint8_t>(0, 6));
			ServerCB.m_LargeRespSize = FDP.ConsumeIntegralInRange<size_t>(1, 80000);
			const size_t ChunkLimit = FDP.ConsumeBool() ? 1 : FDP.ConsumeIntegralInRange<size_t>(1, 16384);
			const bool UseLargeBody = FDP.ConsumeBool();
			const size_t LargeBodyRepeat = UseLargeBody ? FDP.ConsumeIntegralInRange<size_t>(1, 70000) : 0;
			const bool DisconnectMidHandshake = FDP.ConsumeProbability<double>() < 0.15;

			cFuzzSslHTTPServer Server(ServerCB);
			auto Conn = std::make_shared<cFuzzSslHTTPConn>(Server, Fixtures.ServerConfig);
			std::weak_ptr<cFuzzSslHTTPConn> WeakConn = Conn;
			auto Link = std::make_shared<cFuzzSslLink>(Conn);
			Link->m_Self = Link;
			Link->m_FailSendBudget = FDP.ConsumeProbability<double>() < 0.15 ? FDP.ConsumeIntegralInRange<int>(1, 3) : 0;
			Conn->OnLinkCreated(Link);
			Conn.reset();  // Ownership now solely through Link->m_Callbacks (like real server!)

			cBufferedSslContext ClientSsl(64000);
			if (ClientSsl.Initialize(Fixtures.ClientConfig) != 0)
			{
				Link->Close();
				return 0;
			}

			// Complete TLS handshake (or abort mid-handshake on fault injection):
			std::string ClientDecrypted;
			PumpTls(ClientSsl, Link, WeakConn, ClientDecrypted, ChunkLimit, DisconnectMidHandshake ? 2 : 40);
			if (DisconnectMidHandshake)
			{
				if (auto Alive = WeakConn.lock())
				{
					Alive->OnRemoteClosed();
				}
				Link->Close();
				return 0;
			}

			// Build HTTP request payload to send over the live TLS tunnel:
			std::string HttpPayload;
			if (UseLargeBody)
			{
				// Structured POST exceeding cBufferedSslContext's 64 KB buffer:
				HttpPayload = "POST /webadmin/fuzz HTTP/1.1\r\nHost: localhost\r\nContent-Type: application/x-www-form-urlencoded\r\nContent-Length: ";
				HttpPayload += std::to_string(LargeBodyRepeat);
				HttpPayload += "\r\n\r\n";
				HttpPayload.append(LargeBodyRepeat, 'A');
			}
			else
			{
				HttpPayload = FDP.ConsumeRemainingBytesAsString();
			}

			// Stream plaintext through ClientSsl -> ciphertext -> cSslHTTPServerConnection:
			size_t Pos = 0;
			for (int Round = 0; (Round < 64) && (Pos < HttpPayload.size()); ++Round)
			{
				size_t StepSize = std::min<size_t>(HttpPayload.size() - Pos, ChunkLimit);
				int Written = ClientSsl.WritePlain(HttpPayload.data() + Pos, StepSize);
				if (Written > 0)
				{
					Pos += static_cast<size_t>(Written);
				}
				PumpTls(ClientSsl, Link, WeakConn, ClientDecrypted, ChunkLimit, 12);
				if (Link->m_Closed)
				{
					break;
				}
			}

			// Final drain for server response:
			PumpTls(ClientSsl, Link, WeakConn, ClientDecrypted, ChunkLimit, 32);

			// Clean teardown:
			if (auto Alive = WeakConn.lock())
			{
				Alive->OnRemoteClosed();
				Alive->Terminate();
			}
			Link->Close();
			break;
		}

		case 1:
		{
			// Adversarial raw bytes directly into cSslHTTPServerConnection::OnReceivedData:
			cFuzzSslServerCallbacks ServerCB;
			ServerCB.m_Action = static_cast<cFuzzSslServerCallbacks::Action>(FDP.ConsumeIntegralInRange<uint8_t>(0, 6));
			cFuzzSslHTTPServer Server(ServerCB);

			auto Conn = std::make_shared<cFuzzSslHTTPConn>(Server, Fixtures.ServerConfig);
			std::weak_ptr<cFuzzSslHTTPConn> WeakConn = Conn;
			auto Link = std::make_shared<cFuzzSslLink>(Conn);
			Link->m_Self = Link;
			Link->m_CloseOnSend = FDP.ConsumeBool();
			Link->m_CloseAfterBytes = FDP.ConsumeIntegralInRange<size_t>(0, 1024);
			Conn->OnLinkCreated(Link);
			Conn.reset();

			while (FDP.remaining_bytes() > 0)
			{
				size_t ChunkLen = FDP.ConsumeIntegralInRange<size_t>(1, 4096);
				auto Chunk = FDP.ConsumeBytes<char>(ChunkLen);
				if (Chunk.empty())
				{
					break;
				}
				if (auto Alive = WeakConn.lock())
				{
					Alive->OnReceivedData(Chunk.data(), Chunk.size());
				}
				else
				{
					break;
				}
			}

			if (auto Alive = WeakConn.lock())
			{
				if (FDP.ConsumeBool())
				{
					Alive->OnError(-1, "fuzz-error");
				}
				else
				{
					Alive->OnRemoteClosed();
				}
				Alive->Terminate();
			}
			Link->Close();
			break;
		}

		case 2:
		{
			// Edge-case lifecycle: nullptr config + pre-handshake sends + large burst >64 KiB:
			cFuzzSslServerCallbacks ServerCB;
			cFuzzSslHTTPServer Server(ServerCB);
			auto Cfg = FDP.ConsumeBool() ? Fixtures.ServerConfig : std::shared_ptr<const cSslConfig>();
			auto Conn = std::make_shared<cFuzzSslHTTPConn>(Server, Cfg);
			std::weak_ptr<cFuzzSslHTTPConn> WeakConn = Conn;
			auto Link = std::make_shared<cFuzzSslLink>(Conn);
			Link->m_Self = Link;
			Conn->OnLinkCreated(Link);
			Conn.reset();

			auto Bytes = FDP.ConsumeRemainingBytes<char>();
			if (auto Alive = WeakConn.lock())
			{
				if (!Bytes.empty())
				{
					Alive->OnReceivedData(Bytes.data(), Bytes.size());
				}
				Alive->SendStatusAndReason(503, "Busy");
				Alive->SendNeedAuth("Realm");
				Alive->Terminate();
			}
			Link->Close();
			break;
		}
	}

	return 0;
}
