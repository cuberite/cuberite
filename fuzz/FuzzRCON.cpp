// FuzzRCON.cpp
//
// libFuzzer target for Cuberite's binary RCON server protocol (src/RCONServer.cpp).

#include "Globals.h"
#include "ProtocolStubs.h"
#include "RCONServer.h"
#include "Root.h"
#include "Server.h"
#include "OSSupport/Network.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <fuzzer/FuzzedDataProvider.h>


namespace
{

class cMockTCPLink final : public cTCPLink
{
public:
	explicit cMockTCPLink(cCallbacksPtr a_Callbacks) :
		cTCPLink(std::move(a_Callbacks))
	{
	}

	std::shared_ptr<cMockTCPLink> m_Self;
	bool m_Closed = false;

	virtual bool Send(const void * a_Data, size_t a_Length) override
	{
		if (m_Closed)
		{
			return false;
		}
		if ((a_Length > 0) && (a_Data != nullptr))
		{
			// Touch first & last byte so ASan catches any out-of-bounds read in SendResponse:
			const auto * Bytes = static_cast<const unsigned char *>(a_Data);
			volatile unsigned char First = Bytes[0];
			volatile unsigned char Last = Bytes[a_Length - 1];
			(void)First;
			(void)Last;
		}
		return true;
	}

	virtual AString GetLocalIP(void) const override { return "127.0.0.1"; }
	virtual UInt16 GetLocalPort(void) const override { return 25575; }
	virtual AString GetRemoteIP(void) const override { return "127.0.0.1"; }
	virtual UInt16 GetRemotePort(void) const override { return 54321; }
	virtual void Shutdown(void) override { m_Closed = true; }
	virtual void Close(void) override
	{
		m_Closed = true;
		// Mirror real cTCPLinkImpl::Close(): drop self-ref so m_Link.reset() frees Link + Conn:
		m_Self.reset();
	}
	virtual AString StartTLSClient(cX509CertPtr, cCryptoKeyPtr, cX509CertPtr) override { return ""; }
	virtual AString StartTLSServer(cX509CertPtr, cCryptoKeyPtr, const AString &) override { return ""; }
};

class cFuzzRCONServer : public cRCONServer
{
public:
	explicit cFuzzRCONServer(cServer & a_Server, AString a_Password) :
		cRCONServer(a_Server)
	{
		m_Password = std::move(a_Password);
	}

	class cFuzzConnection : public cRCONServer::cConnection
	{
	public:
		using cRCONServer::cConnection::cConnection;
		using cRCONServer::cConnection::OnLinkCreated;
		using cRCONServer::cConnection::OnReceivedData;
		using cRCONServer::cConnection::OnRemoteClosed;
	};
};

}  // namespace


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	FuzzProtocolEnv::EnsureInitialized();

	FuzzedDataProvider FDP(a_Data, a_Size);
	AString Password = "secret_rcon_password";
	if (FDP.ConsumeBool())
	{
		Password = FDP.ConsumeRandomLengthString(64);
		if (Password.empty())
		{
			Password = "p";
		}
	}

	cFuzzRCONServer Server(*cRoot::Get()->GetServer(), std::move(Password));

	std::weak_ptr<cFuzzRCONServer::cFuzzConnection> WeakConn;
	std::weak_ptr<cMockTCPLink> WeakLink;
	{
		auto Conn = std::make_shared<cFuzzRCONServer::cFuzzConnection>(Server, "127.0.0.1");
		auto Link = std::make_shared<cMockTCPLink>(Conn);
		Link->m_Self = Link;
		Conn->OnLinkCreated(Link);
		WeakConn = Conn;
		WeakLink = Link;
	}

	while (FDP.remaining_bytes() > 0)
	{
		cFuzzRCONServer::cFuzzConnection * RawConn = nullptr;
		{
			auto LockedConn = WeakConn.lock();
			auto LockedLink = WeakLink.lock();
			if ((LockedConn == nullptr) || (LockedLink == nullptr) || LockedLink->m_Closed)
			{
				break;
			}
			RawConn = LockedConn.get();
		}
		const auto Chunk = FDP.ConsumeRandomLengthString(256);
		if (Chunk.empty())
		{
			break;
		}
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
	return 0;
}
