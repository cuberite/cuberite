
// TCPLinkImpl.cpp

// Implements the cTCPLinkImpl class implementing the TCP link functionality

#include "Globals.h"
#include <cerrno>
#include "TCPLinkImpl.h"
#include "../mbedTLS++/SslConfig.h"
#include "NetworkSingleton.h"
#include "ServerHandleImpl.h"
#include "SocketError.h"
#include "event2/buffer.h"





////////////////////////////////////////////////////////////////////////////////
// cTCPLinkImpl:

cTCPLinkImpl::cTCPLinkImpl(const std::string & a_Host, cTCPLink::cCallbacksPtr a_LinkCallbacks):
	Super(std::move(a_LinkCallbacks)),
	m_BufferEvent(bufferevent_socket_new(cNetworkSingleton::Get().GetEventBase(), -1, BEV_OPT_CLOSE_ON_FREE | BEV_OPT_THREADSAFE | BEV_OPT_DEFER_CALLBACKS | BEV_OPT_UNLOCK_CALLBACKS)),
	m_LocalPort(0),
	m_RemoteHost(a_Host),
	m_RemotePort(0),
	m_ShouldShutdown(false)
{
}





cTCPLinkImpl::cTCPLinkImpl(
	evutil_socket_t a_Socket,
	cTCPLink::cCallbacksPtr a_LinkCallbacks,
	cServerHandleImplPtr a_Server,
	const sockaddr * a_Address,
	socklen_t a_AddrLen
):
	Super(std::move(a_LinkCallbacks)),
	m_BufferEvent(bufferevent_socket_new(cNetworkSingleton::Get().GetEventBase(), a_Socket, BEV_OPT_CLOSE_ON_FREE | BEV_OPT_THREADSAFE | BEV_OPT_DEFER_CALLBACKS | BEV_OPT_UNLOCK_CALLBACKS)),
	m_Server(std::move(a_Server)),
	m_LocalPort(0),
	m_RemotePort(0),
	m_ShouldShutdown(false)
{
	if (m_BufferEvent == nullptr)
	{
		LOGWARNING("cTCPLinkImpl: bufferevent_socket_new() failed for accepted socket.");
		evutil_closesocket(a_Socket);
	}
	else
	{
		// Update the endpoint addresses:
		UpdateLocalAddress();
	}
	UpdateAddress(a_Address, a_AddrLen, m_RemoteIP, m_RemotePort);
}





cTCPLinkImpl::~cTCPLinkImpl()
{
	// If the TLS context still exists, free it:
	cLinkTlsContextPtr TlsCtx;
	{
		cCSLock Lock(m_CS);
		TlsCtx = std::move(m_TlsContext);
	}
	TlsCtx.reset();

	if (m_BufferEvent != nullptr)
	{
		bufferevent_free(m_BufferEvent);
	}
}





cTCPLinkImplPtr cTCPLinkImpl::Connect(const AString & a_Host, UInt16 a_Port, cTCPLink::cCallbacksPtr a_LinkCallbacks, cNetwork::cConnectCallbacksPtr a_ConnectCallbacks)
{
	ASSERT(a_LinkCallbacks != nullptr);
	ASSERT(a_ConnectCallbacks != nullptr);

	// Create a new link:
	cTCPLinkImplPtr res{new cTCPLinkImpl(a_Host, std::move(a_LinkCallbacks))};  // Cannot use std::make_shared here, constructor is not accessible
	if (res->m_BufferEvent == nullptr)
	{
		LOGWARNING("cTCPLinkImpl: bufferevent_socket_new() failed for outgoing connection to %s:%u.", a_Host.c_str(), a_Port);
		a_ConnectCallbacks->OnError(ENOMEM, SocketErrorToString(ENOMEM));
		return nullptr;
	}
	res->m_ConnectCallbacks = std::move(a_ConnectCallbacks);
	cNetworkSingleton::Get().AddLink(res);
	res->m_Callbacks->OnLinkCreated(res);
	res->Enable(res);

	// Callback to connect after performing lookup:
	class cHostnameCallback :
		public cNetwork::cResolveNameCallbacks
	{
		cTCPLinkImplPtr m_Link;
		UInt16 m_Port;
		bool m_IsConnecting;

	public:

		cHostnameCallback(cTCPLinkImplPtr a_Link, UInt16 a_ConnectPort):
			m_Link(std::move(a_Link)),
			m_Port(a_ConnectPort),
			m_IsConnecting(false)
		{
		}

		void DoConnect(const sockaddr * a_IP, int size)
		{
			// Make sure connect is only completed once
			if (!m_IsConnecting)
			{
				if (m_Link->m_BufferEvent == nullptr)
				{
					m_Link->GetCallbacks()->OnError(ENOMEM, SocketErrorToString(ENOMEM));
					return;
				}
				int ErrCode = bufferevent_socket_connect(m_Link->m_BufferEvent, a_IP, size);
				if (ErrCode == 0)
				{
					m_IsConnecting = true;
				}
				else
				{
					m_Link->GetCallbacks()->OnError(ErrCode, SocketErrorToString(ErrCode));
				}
			}
		}

		virtual bool OnNameResolvedV4(const AString & a_Name, const sockaddr_in * a_IP) override
		{
			sockaddr_in Addr = *a_IP;
			Addr.sin_port = htons(m_Port);
			DoConnect(reinterpret_cast<const sockaddr *>(&Addr), sizeof(Addr));
			return false;  // Don't care about recieving ip as string
		}

		virtual bool OnNameResolvedV6(const AString & a_Name, const sockaddr_in6 * a_IP) override
		{
			sockaddr_in6 Addr = *a_IP;
			Addr.sin6_port = htons(m_Port);
			DoConnect(reinterpret_cast<const sockaddr *>(&Addr), sizeof(Addr));
			return false;  // Don't care about recieving ip as string
		}

		virtual void OnError(int a_ErrorCode, const AString & a_ErrorMsg) override
		{
			m_Link->GetCallbacks()->OnError(a_ErrorCode, a_ErrorMsg);
			m_Link->Close();
		}

		virtual void OnFinished() override
		{
			if (!m_IsConnecting)
			{
				m_Link->Close();
			}
		}

		virtual void OnNameResolved(const AString & a_Name, const AString & a_IP) override
		{
		}
	};

	// Schedule the host query
	cNetwork::HostnameToIP(a_Host, std::make_shared<cHostnameCallback>(res, a_Port));
	return res;
}





void cTCPLinkImpl::Enable(cTCPLinkImplPtr a_Self)
{
	if (m_BufferEvent == nullptr)
	{
		LOGWARNING("cTCPLinkImpl::Enable(): Cannot enable link with null bufferevent.");
		return;
	}

	// Take hold of a shared copy of self, to keep as long as the callbacks are coming:
	{
		cCSLock Lock(m_CS);
		m_Self = std::move(a_Self);
	}

	// Set the LibEvent callbacks and enable processing:
	bufferevent_setcb(m_BufferEvent, ReadCallback, WriteCallback, EventCallback, this);
	bufferevent_enable(m_BufferEvent, EV_READ | EV_WRITE);
}





bool cTCPLinkImpl::Send(const void * a_Data, size_t a_Length)
{
	if (m_BufferEvent == nullptr)
	{
		return false;
	}
	if (m_ShouldShutdown.load(std::memory_order_acquire))
	{
		LOGD("%s: Cannot send data, the link is already shut down.", __FUNCTION__);
		return false;
	}

	// If running in TLS mode, push the data into the TLS context instead:
	cLinkTlsContextPtr TlsCtx;
	{
		cCSLock Lock(m_CS);
		TlsCtx = m_TlsContext;
	}
	if (TlsCtx != nullptr)
	{
		return TlsCtx->Send(a_Data, a_Length);
	}

	// Send the data:
	return SendRaw(a_Data, a_Length);
}





void cTCPLinkImpl::Shutdown(void)
{
	// Mark shutdown BEFORE checking the output buffer length so a concurrent WriteCallback
	// draining the last bytes cannot miss the pending shutdown:
	m_ShouldShutdown.store(true, std::memory_order_release);

	// If running in TLS mode, notify the TLS layer outside m_CS:
	cLinkTlsContextPtr TlsCtx;
	{
		cCSLock Lock(m_CS);
		TlsCtx = std::move(m_TlsContext);
	}
	if (TlsCtx != nullptr)
	{
		TlsCtx->ShutdownAndDetach();
	}

	if (m_BufferEvent == nullptr)
	{
		return;
	}

	// If there's no outgoing data, shutdown the socket directly:
	if (evbuffer_get_length(bufferevent_get_output(m_BufferEvent)) == 0)
	{
		DoActualShutdown();
		return;
	}
}





void cTCPLinkImpl::Close(void)
{
	// Detach TLS context and self-reference under m_CS, then destroy outside m_CS:
	cLinkTlsContextPtr TlsCtx;
	cTCPLinkImplPtr SelfHold;
	{
		cCSLock Lock(m_CS);
		TlsCtx = std::move(m_TlsContext);
		SelfHold = std::move(m_Self);
	}
	if (TlsCtx != nullptr)
	{
		TlsCtx->ShutdownAndDetach();
	}

	// Disable all events on the socket, but keep it alive:
	if (m_BufferEvent != nullptr)
	{
		bufferevent_disable(m_BufferEvent, EV_READ | EV_WRITE);
	}
	if (m_Server == nullptr)
	{
		cNetworkSingleton::Get().RemoveLink(this);
	}
	else
	{
		m_Server->RemoveLink(this);
	}
	// SelfHold is released here, outside m_CS.
}





AString cTCPLinkImpl::StartTLSClient(
	cX509CertPtr a_OwnCert,
	cCryptoKeyPtr a_OwnPrivKey,
	cX509CertPtr a_TrustedRootCAs
)
{
	if (m_BufferEvent == nullptr)
	{
		return "Link is not initialized";
	}

	// Check preconditions:
	{
		cCSLock Lock(m_CS);
		if (m_TlsContext != nullptr)
		{
			return "TLS is already active on this link";
		}
	}
	if ((a_OwnCert == nullptr) != (a_OwnPrivKey == nullptr))
	{
		return "Either provide both the certificate and private key, or neither";
	}

	// Create the TLS context:
	auto TlsCtx = std::make_shared<cLinkTlsContext>(*this);
	int InitRes = 0;
	if ((a_OwnCert == nullptr) && (a_TrustedRootCAs == nullptr))
	{
		// Use the (shared) default TLS config
		InitRes = TlsCtx->Initialize(true);
	}
	else
	{
		// Need a specialized config for the own certificate and trusted root CAs:
		auto Config = cSslConfig::MakeDefaultConfig(true);
		if (a_OwnCert != nullptr)
		{
			Config->SetOwnCert(std::move(a_OwnCert), std::move(a_OwnPrivKey));
		}
		if (a_TrustedRootCAs != nullptr)
		{
			Config->SetAuthMode(eSslAuthMode::Required);
			Config->SetCACerts(std::move(a_TrustedRootCAs));
		}
		InitRes = TlsCtx->Initialize(Config);
	}
	if (InitRes != 0)
	{
		return fmt::format(FMT_STRING("Failed to initialize TLS client context: {}"), InitRes);
	}

	// Enable SNI / peer name verification before publishing to m_TlsContext:
	if (!m_RemoteHost.empty())
	{
		TlsCtx->SetExpectedPeerName(m_RemoteHost);
	}
	TlsCtx->SetSelf(cLinkTlsContextWPtr(TlsCtx));

	{
		cCSLock Lock(m_CS);
		if (m_TlsContext != nullptr)
		{
			return "TLS is already active on this link";
		}
		m_TlsContext = TlsCtx;
	}

	// Start the handshake:
	TlsCtx->TryFinishHandshaking();
	return {};
}





AString cTCPLinkImpl::StartTLSServer(
	cX509CertPtr a_OwnCert,
	cCryptoKeyPtr a_OwnPrivKey,
	const AString & a_StartTLSData
)
{
	if (m_BufferEvent == nullptr)
	{
		return "Link is not initialized";
	}

	// Check preconditions:
	{
		cCSLock Lock(m_CS);
		if (m_TlsContext != nullptr)
		{
			return "TLS is already active on this link";
		}
	}
	if ((a_OwnCert == nullptr) || (a_OwnPrivKey == nullptr))
	{
		return "Provide the server certificate and private key";
	}

	// Create the TLS context:
	auto TlsCtx = std::make_shared<cLinkTlsContext>(*this);
	{
		auto Config = cSslConfig::MakeDefaultConfig(false);
		Config->SetOwnCert(a_OwnCert, a_OwnPrivKey);
		const int InitRes = TlsCtx->Initialize(std::move(Config));
		if (InitRes != 0)
		{
			return fmt::format(FMT_STRING("Failed to initialize TLS server context: {}"), InitRes);
		}
	}
	TlsCtx->SetSelf(cLinkTlsContextWPtr(TlsCtx));
	{
		cCSLock Lock(m_CS);
		if (m_TlsContext != nullptr)
		{
			return "TLS is already active on this link";
		}
		m_TlsContext = TlsCtx;
	}

	// Push any initial data (which also drives the handshake and flushes buffers),
	// or start the handshake directly if no initial bytes were buffered:
	if (!a_StartTLSData.empty())
	{
		TlsCtx->StoreReceivedData(a_StartTLSData.data(), a_StartTLSData.size());
	}
	else
	{
		TlsCtx->TryFinishHandshaking();
	}
	return {};
}





void cTCPLinkImpl::ReadCallback(bufferevent * a_BufferEvent, void * a_Self)
{
	ASSERT(a_Self != nullptr);
	cTCPLinkImplPtr Self;
	{
		auto * RawSelf = static_cast<cTCPLinkImpl *>(a_Self);
		cCSLock Lock(RawSelf->m_CS);
		Self = RawSelf->m_Self;
	}
	if (Self == nullptr)
	{
		// The link has already been closed or freed
		return;
	}
	ASSERT(Self->m_BufferEvent == a_BufferEvent);
	ASSERT(Self->m_Callbacks != nullptr);

	// Read all the incoming data, in 1024-byte chunks:
	char data[1024];
	size_t length;
	for (;;)
	{
		cLinkTlsContextPtr tlsContext;
		{
			cCSLock Lock(Self->m_CS);
			if (Self->m_Self == nullptr)
			{
				break;
			}
			tlsContext = Self->m_TlsContext;
		}
		length = bufferevent_read(a_BufferEvent, data, sizeof(data));
		if (length == 0)
		{
			break;
		}
		if (tlsContext != nullptr)
		{
			ASSERT(tlsContext->IsLink(Self.get()));
			tlsContext->StoreReceivedData(data, length);
		}
		else
		{
			Self->ReceivedCleartextData(data, length);
		}
	}
}





void cTCPLinkImpl::WriteCallback(bufferevent * a_BufferEvent, void * a_Self)
{
	ASSERT(a_Self != nullptr);
	cTCPLinkImplPtr Self;
	{
		auto * RawSelf = static_cast<cTCPLinkImpl *>(a_Self);
		cCSLock Lock(RawSelf->m_CS);
		Self = RawSelf->m_Self;
	}
	if (Self == nullptr)
	{
		// The link has already been closed or freed
		return;
	}
	ASSERT(Self->m_Callbacks != nullptr);

	// If there's no more data to write and the link has been scheduled for shutdown, do the shutdown:
	auto OutLen = evbuffer_get_length(bufferevent_get_output(Self->m_BufferEvent));
	if ((OutLen == 0) && Self->m_ShouldShutdown.load(std::memory_order_acquire))
	{
		Self->DoActualShutdown();
	}
}





void cTCPLinkImpl::EventCallback(bufferevent * a_BufferEvent, short a_What, void * a_Self)
{
	ASSERT(a_Self != nullptr);
	cTCPLinkImplPtr Self;
	{
		auto * RawSelf = static_cast<cTCPLinkImpl *>(a_Self);
		cCSLock Lock(RawSelf->m_CS);
		Self = RawSelf->m_Self;
	}
	if (Self == nullptr)
	{
		// The link has already been freed
		return;
	}

	// If an error is reported, call the error callback:
	if (a_What & BEV_EVENT_ERROR)
	{
		// Choose the proper callback to call based on whether we were waiting for connection or not:
		int err = EVUTIL_SOCKET_ERROR();
		if (Self->m_ConnectCallbacks != nullptr)
		{
			if (err == 0)
			{
				// This could be a DNS failure
				err = bufferevent_socket_get_dns_error(a_BufferEvent);
			}
			Self->m_ConnectCallbacks->OnError(err, SocketErrorToString(err));
		}
		else
		{
			Self->m_Callbacks->OnError(err, SocketErrorToString(err));
		}
		if (Self->m_Server == nullptr)
		{
			cNetworkSingleton::Get().RemoveLink(Self.get());
		}
		else
		{
			Self->m_Server->RemoveLink(Self.get());
		}
		cTCPLinkImplPtr OldSelf;
		{
			cCSLock Lock(Self->m_CS);
			OldSelf = std::move(Self->m_Self);
		}
		return;
	}

	// Pending connection succeeded, call the connection callback:
	if (a_What & BEV_EVENT_CONNECTED)
	{
		Self->UpdateLocalAddress();
		Self->UpdateRemoteAddress();
		if (Self->m_ConnectCallbacks != nullptr)
		{
			Self->m_ConnectCallbacks->OnConnected(*Self);
			// Reset the connect callbacks so that later errors get reported through the link callbacks:
			Self->m_ConnectCallbacks.reset();
			return;
		}
	}

	// If the connection has been closed, call the link callback and remove the connection:
	if (a_What & BEV_EVENT_EOF)
	{
		// If running in TLS mode and there's data left in the TLS context, report it:
		cLinkTlsContextPtr tlsContext;
		{
			cCSLock Lock(Self->m_CS);
			tlsContext = Self->m_TlsContext;
		}
		if (tlsContext != nullptr)
		{
			tlsContext->FlushBuffers();
		}

		Self->m_Callbacks->OnRemoteClosed();
		if (Self->m_Server != nullptr)
		{
			Self->m_Server->RemoveLink(Self.get());
		}
		else
		{
			cNetworkSingleton::Get().RemoveLink(Self.get());
		}
		cTCPLinkImplPtr OldSelf;
		{
			cCSLock Lock(Self->m_CS);
			OldSelf = std::move(Self->m_Self);
		}
		return;
	}

	// Unknown event, report it:
	LOGWARNING("cTCPLinkImpl: Unhandled LibEvent event %d (0x%x)", a_What, a_What);
	ASSERT(!"cTCPLinkImpl: Unhandled LibEvent event");
}





void cTCPLinkImpl::UpdateAddress(const sockaddr * a_Address, socklen_t a_AddrLen, AString & a_IP, UInt16 & a_Port)
{
	if ((a_Address == nullptr) || (a_AddrLen < static_cast<socklen_t>(sizeof(a_Address->sa_family))))
	{
		return;
	}

	// Based on the family specified in the address, use the correct datastructure to convert to IP string:
	char IP[128] = {};
	switch (a_Address->sa_family)
	{
		case AF_INET:  // IPv4:
		{
			if (a_AddrLen < static_cast<socklen_t>(sizeof(sockaddr_in)))
			{
				return;
			}
			const sockaddr_in * sin = reinterpret_cast<const sockaddr_in *>(a_Address);
			if (evutil_inet_ntop(AF_INET, &(sin->sin_addr), IP, sizeof(IP)) == nullptr)
			{
				return;
			}
			a_Port = ntohs(sin->sin_port);
			break;
		}
		case AF_INET6:  // IPv6
		{
			if (a_AddrLen < static_cast<socklen_t>(sizeof(sockaddr_in6)))
			{
				return;
			}
			const sockaddr_in6 * sin = reinterpret_cast<const sockaddr_in6 *>(a_Address);
			if (evutil_inet_ntop(AF_INET6, &(sin->sin6_addr), IP, sizeof(IP)) == nullptr)
			{
				return;
			}
			a_Port = ntohs(sin->sin6_port);
			break;
		}

		default:
		{
			LOGWARNING("%s: Unknown socket address family: %d", __FUNCTION__, a_Address->sa_family);
			return;
		}
	}
	a_IP.assign(IP);
}





void cTCPLinkImpl::UpdateLocalAddress(void)
{
	if (m_BufferEvent == nullptr)
	{
		return;
	}
	sockaddr_storage sa = {};
	socklen_t salen = static_cast<socklen_t>(sizeof(sa));
	if (getsockname(bufferevent_getfd(m_BufferEvent), reinterpret_cast<sockaddr *>(&sa), &salen) == 0)
	{
		UpdateAddress(reinterpret_cast<const sockaddr *>(&sa), salen, m_LocalIP, m_LocalPort);
	}
}





void cTCPLinkImpl::UpdateRemoteAddress(void)
{
	if (m_BufferEvent == nullptr)
	{
		return;
	}
	sockaddr_storage sa = {};
	socklen_t salen = static_cast<socklen_t>(sizeof(sa));
	if (getpeername(bufferevent_getfd(m_BufferEvent), reinterpret_cast<sockaddr *>(&sa), &salen) == 0)
	{
		UpdateAddress(reinterpret_cast<const sockaddr *>(&sa), salen, m_RemoteIP, m_RemotePort);
	}
}





void cTCPLinkImpl::DoActualShutdown(void)
{
	if (m_BufferEvent == nullptr)
	{
		return;
	}
	#ifdef _WIN32
		shutdown(bufferevent_getfd(m_BufferEvent), SD_SEND);
	#else
		shutdown(bufferevent_getfd(m_BufferEvent), SHUT_WR);
	#endif
	bufferevent_disable(m_BufferEvent, EV_WRITE);
}





bool cTCPLinkImpl::SendRaw(const void * a_Data, size_t a_Length)
{
	if (m_BufferEvent == nullptr)
	{
		return false;
	}
	return (bufferevent_write(m_BufferEvent, a_Data, a_Length) == 0);
}





void cTCPLinkImpl::ReceivedCleartextData(const char * a_Data, size_t a_Length)
{
	ASSERT(m_Callbacks != nullptr);
	m_Callbacks->OnReceivedData(a_Data, a_Length);
}





////////////////////////////////////////////////////////////////////////////////
// cTCPLinkImpl::cLinkTlsContext:

cTCPLinkImpl::cLinkTlsContext::cLinkTlsContext(cTCPLinkImpl & a_Link):
	m_Link(a_Link)
{
}





void cTCPLinkImpl::cLinkTlsContext::SetSelf(cLinkTlsContextWPtr a_Self)
{
	cCSLock Lock(m_CSTls);
	m_Self = std::move(a_Self);
}





void cTCPLinkImpl::cLinkTlsContext::ResetSelf(void)
{
	cCSLock Lock(m_CSTls);
	m_Self.reset();
}





void cTCPLinkImpl::cLinkTlsContext::ShutdownAndDetach(void)
{
	cCSLock Lock(m_CSTls);
	if (m_HandshakeState == eHandshakeState::Ready)
	{
		FlushPendingCleartext();
		NotifyClose();
	}
	m_Self.reset();
}





void cTCPLinkImpl::cLinkTlsContext::StoreReceivedData(const char * a_Data, size_t a_NumBytes)
{
	cLinkTlsContextPtr Self;
	{
		cCSLock Lock(m_CSTls);
		Self = m_Self.lock();
		if (Self == nullptr)
		{
			return;
		}
		m_EncryptedData.append(a_Data, a_NumBytes);
	}

	// Try to finish a pending handshake:
	TryFinishHandshaking();

	// Flush any cleartext data that can be "received":
	FlushBuffers();
}





void cTCPLinkImpl::cLinkTlsContext::FlushBuffers(void)
{
	cLinkTlsContextPtr Self;
	{
		cCSLock Lock(m_CSTls);
		Self = m_Self.lock();
		if (Self == nullptr)
		{
			return;
		}
		// If the handshake hasn't finished notifying OnTlsHandshakeCompleted yet, bail out:
		if (m_HandshakeState != eHandshakeState::Ready)
		{
			return;
		}
		// Flush any pending queued outgoing cleartext first:
		if (!m_CleartextData.empty())
		{
			FlushPendingCleartext();
			if (m_Self.expired())
			{
				return;
			}
		}
	}

	char Buffer[1024];
	for (;;)
	{
		int NumBytes = 0;
		{
			cCSLock Lock(m_CSTls);
			if (m_Self.expired() || (m_HandshakeState != eHandshakeState::Ready))
			{
				return;
			}
			NumBytes = ReadPlain(Buffer, sizeof(Buffer));
		}
		if (NumBytes <= 0)
		{
			break;
		}
		// Invoke user callback outside m_CSTls to prevent cross-thread AB-BA deadlocks:
		m_Link.ReceivedCleartextData(Buffer, static_cast<size_t>(NumBytes));
	}
}





size_t cTCPLinkImpl::cLinkTlsContext::WriteAllPlain(const void * a_Data, size_t a_Length, bool & a_IsFatalError)
{
	a_IsFatalError = false;
	const char * Ptr = static_cast<const char *>(a_Data);
	size_t TotalWritten = 0;
	while (TotalWritten < a_Length)
	{
		const int Written = WritePlain(Ptr + TotalWritten, a_Length - TotalWritten);
		if (Written > 0)
		{
			TotalWritten += static_cast<size_t>(Written);
			continue;
		}
		if ((Written != MBEDTLS_ERR_SSL_WANT_READ) && (Written != MBEDTLS_ERR_SSL_WANT_WRITE))
		{
			a_IsFatalError = true;
		}
		break;
	}
	return TotalWritten;
}





bool cTCPLinkImpl::cLinkTlsContext::FlushPendingCleartext(void)
{
	if (m_CleartextData.empty())
	{
		return true;
	}
	bool IsFatal = false;
	const size_t Written = WriteAllPlain(m_CleartextData.data(), m_CleartextData.size(), IsFatal);
	if (Written > 0)
	{
		m_CleartextData.erase(0, Written);
	}
	return !IsFatal;
}





void cTCPLinkImpl::cLinkTlsContext::TryFinishHandshaking(void)
{
	cLinkTlsContextPtr Self;
	bool JustCompleted = false;
	{
		cCSLock Lock(m_CSTls);
		Self = m_Self.lock();
		if (Self == nullptr)
		{
			return;
		}
		// Only drive the handshake while in Handshaking state; another thread in NotifyingHandshake
		// is already delivering OnTlsHandshakeCompleted() and will flush buffers upon completion:
		if (m_HandshakeState != eHandshakeState::Handshaking)
		{
			return;
		}
		if (!HasHandshaken())
		{
			Handshake();
		}
		if (HasHandshaken())
		{
			m_HandshakeState = eHandshakeState::NotifyingHandshake;
			JustCompleted = true;
		}
	}

	if (JustCompleted)
	{
		// Notify callback outside m_CSTls so callbacks may call Send() or Close() safely:
		m_Link.GetCallbacks()->OnTlsHandshakeCompleted();
		{
			cCSLock Lock(m_CSTls);
			m_HandshakeState = eHandshakeState::Ready;
			if (!m_Self.expired())
			{
				FlushPendingCleartext();
			}
		}
		// Drain any encrypted application bytes that arrived while OnTlsHandshakeCompleted() ran:
		FlushBuffers();
	}
}





bool cTCPLinkImpl::cLinkTlsContext::Send(const void * a_Data, size_t a_Length)
{
	cLinkTlsContextPtr Self;
	bool NeedHandshakeRetry = false;
	bool Ok = true;
	{
		cCSLock Lock(m_CSTls);
		Self = m_Self.lock();
		if (Self == nullptr)
		{
			return false;
		}

		// If the handshake hasn't finished notifying yet, queue the data:
		if (m_HandshakeState != eHandshakeState::Ready)
		{
			m_CleartextData.append(reinterpret_cast<const char *>(a_Data), a_Length);
			NeedHandshakeRetry = (m_HandshakeState == eHandshakeState::Handshaking);
		}
		else if (!m_CleartextData.empty())
		{
			// Preserve ordering when prior cleartext is queued (e.g. WANT_READ or WANT_WRITE):
			m_CleartextData.append(reinterpret_cast<const char *>(a_Data), a_Length);
			Ok = FlushPendingCleartext();
		}
		else
		{
			// The connection is all set up, write the cleartext data into the SSL context:
			bool IsFatal = false;
			const size_t Written = WriteAllPlain(a_Data, a_Length, IsFatal);
			if (!IsFatal && (Written < a_Length))
			{
				m_CleartextData.append(static_cast<const char *>(a_Data) + Written, a_Length - Written);
			}
			Ok = !IsFatal;
		}
	}

	if (NeedHandshakeRetry)
	{
		TryFinishHandshaking();
		return true;
	}

	FlushBuffers();
	return Ok;
}





int cTCPLinkImpl::cLinkTlsContext::ReceiveEncrypted(unsigned char * a_Buffer, size_t a_NumBytes)
{
	cCSLock Lock(m_CSTls);
	auto Self = m_Self.lock();
	if (Self == nullptr)
	{
		return MBEDTLS_ERR_SSL_WANT_READ;
	}

	// If there's nothing queued in the buffer, report empty buffer:
	if (m_EncryptedData.empty())
	{
		return MBEDTLS_ERR_SSL_WANT_READ;
	}

	// Copy as much data as possible to the provided buffer:
	size_t BytesToCopy = std::min(a_NumBytes, m_EncryptedData.size());
	memcpy(a_Buffer, m_EncryptedData.data(), BytesToCopy);
	m_EncryptedData.erase(0, BytesToCopy);
	return static_cast<int>(BytesToCopy);
}





int cTCPLinkImpl::cLinkTlsContext::SendEncrypted(const unsigned char * a_Buffer, size_t a_NumBytes)
{
	if (!m_Link.SendRaw(a_Buffer, a_NumBytes))
	{
		return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
	}
	return static_cast<int>(a_NumBytes);
}





////////////////////////////////////////////////////////////////////////////////
// cNetwork API:

bool cNetwork::Connect(
	const AString & a_Host,
	UInt16 a_Port,
	cNetwork::cConnectCallbacksPtr a_ConnectCallbacks,
	cTCPLink::cCallbacksPtr a_LinkCallbacks
)
{
	// Add a connection request to the queue:
	cTCPLinkImplPtr Conn = cTCPLinkImpl::Connect(a_Host, a_Port, std::move(a_LinkCallbacks), std::move(a_ConnectCallbacks));
	return (Conn != nullptr);
}





