
// UDPEndpointImpl.cpp

// Implements the cUDPEndpointImpl class representing an implementation of an endpoint in UDP communication

#include "Globals.h"
#include <cerrno>
#include "UDPEndpointImpl.h"
#include "NetworkSingleton.h"
#include "SocketError.h"





////////////////////////////////////////////////////////////////////////////////
// Globals:

namespace UDPEndpointImplHelper
{
	static bool IsValidSocket(evutil_socket_t a_Socket)
	{
#ifdef _WIN32
		return (a_Socket != INVALID_SOCKET);
#else  // _WIN32
		return (a_Socket >= 0);
#endif  // else _WIN32
	}
}





/** Converts a_SrcAddr in IPv4 format to a_DstAddr in IPv6 format (using IPv4-mapped IPv6). */
static void ConvertIPv4ToMappedIPv6(sockaddr_in & a_SrcAddr, sockaddr_in6 & a_DstAddr)
{
	memset(&a_DstAddr, 0, sizeof(a_DstAddr));
	a_DstAddr.sin6_family = AF_INET6;
	a_DstAddr.sin6_addr.s6_addr[10] = 0xff;
	a_DstAddr.sin6_addr.s6_addr[11] = 0xff;
	a_DstAddr.sin6_addr.s6_addr[12] = static_cast<Byte>((a_SrcAddr.sin_addr.s_addr >>  0) & 0xff);
	a_DstAddr.sin6_addr.s6_addr[13] = static_cast<Byte>((a_SrcAddr.sin_addr.s_addr >>  8) & 0xff);
	a_DstAddr.sin6_addr.s6_addr[14] = static_cast<Byte>((a_SrcAddr.sin_addr.s_addr >> 16) & 0xff);
	a_DstAddr.sin6_addr.s6_addr[15] = static_cast<Byte>((a_SrcAddr.sin_addr.s_addr >> 24) & 0xff);
	a_DstAddr.sin6_port = a_SrcAddr.sin_port;
}





////////////////////////////////////////////////////////////////////////////////
// cUDPSendAfterLookup:

/** A hostname-to-IP resolver callback that sends the data stored within to the resolved IP address.
This is used for sending UDP datagrams to hostnames, so that the cUDPEndpoint::Send() doesn't block.
Instead an instance of this callback is queued for resolving and the data is sent once the IP is resolved. */
class cUDPSendAfterLookup:
	public cNetwork::cResolveNameCallbacks
{
public:
	cUDPSendAfterLookup(const AString & a_Data, UInt16 a_Port, std::weak_ptr<cUDPEndpointImpl> a_Endpoint):
		m_Data(a_Data),
		m_Port(a_Port),
		m_Endpoint(std::move(a_Endpoint)),
		m_AddrIPv4{},
		m_HasIPv4(false),
		m_AddrIPv6{},
		m_HasIPv6(false)
	{
	}

protected:
	/** The data to send after the hostname is resolved. */
	AString m_Data;

	/** The port to which to send the data. */
	UInt16 m_Port;

	/** Weak reference to the owning endpoint so Close() cannot cause FD use-after-close. */
	std::weak_ptr<cUDPEndpointImpl> m_Endpoint;

	/** The IPv4 address resolved, if any. */
	sockaddr_in m_AddrIPv4;

	/** Set to true if the name resolved to an IPv4 address. */
	bool m_HasIPv4;

	/** The IPv6 address resolved, if any. */
	sockaddr_in6 m_AddrIPv6;

	/** Set to true if the name resolved to an IPv6 address. */
	bool m_HasIPv6;


	// cNetwork::cResolveNameCallbacks overrides:
	virtual void OnNameResolved(const AString & a_Name, const AString & a_PI) override
	{
		// Not needed
	}

	virtual bool OnNameResolvedV4(const AString & a_Name, const sockaddr_in * a_IP) override
	{
		if (!m_HasIPv4)
		{
			m_AddrIPv4 = *a_IP;
			m_AddrIPv4.sin_port = htons(m_Port);
			m_HasIPv4 = true;
		}

		// Don't want OnNameResolved() callback
		return false;
	}

	virtual bool OnNameResolvedV6(const AString & a_Name, const sockaddr_in6 * a_IP) override
	{
		if (!m_HasIPv6)
		{
			m_AddrIPv6 = *a_IP;
			m_AddrIPv6.sin6_port = htons(m_Port);
			m_HasIPv6 = true;
		}

		// Don't want OnNameResolved() callback
		return false;
	}

	virtual void OnFinished(void) override
	{
		auto Endpoint = m_Endpoint.lock();
		if (Endpoint == nullptr)
		{
			return;
		}
		Endpoint->SendResolved(m_Data, m_HasIPv4, m_AddrIPv4, m_HasIPv6, m_AddrIPv6);
	}

	virtual void OnError(int a_ErrorCode, const AString & a_ErrorMsg) override
	{
		// Nothing needed
	}
};





////////////////////////////////////////////////////////////////////////////////
// cUDPEndpointImpl:

cUDPEndpointImpl::cUDPEndpointImpl(UInt16 a_Port, cUDPEndpoint::cCallbacks & a_Callbacks):
	Super(a_Callbacks),
	m_Port(0),
	m_MainSock(-1),
	m_IsMainSockIPv6(true),
	m_SecondarySock(-1),
	m_MainEvent(nullptr),
	m_SecondaryEvent(nullptr)
{
	Open(a_Port);
}





cUDPEndpointImpl::~cUDPEndpointImpl()
{
	Close();
}





void cUDPEndpointImpl::Close(void)
{
	event * MainEvent = nullptr;
	event * SecondaryEvent = nullptr;
	evutil_socket_t MainSock = -1;
	evutil_socket_t SecondarySock = -1;

	{
		cCSLock Lock(m_CS);
		if (
			(m_Port == 0) &&
			(m_MainEvent == nullptr) &&
			(m_SecondaryEvent == nullptr) &&
			!UDPEndpointImplHelper::IsValidSocket(m_MainSock) &&
			!UDPEndpointImplHelper::IsValidSocket(m_SecondarySock)
		)
		{
			// Already closed
			return;
		}

		// Detach handles under lock, then free outside m_CS so cross-thread event_free()
		// cannot deadlock with an in-flight RawCallback invoking IsOpen, GetPort, Send, or Close:
		MainEvent = m_MainEvent;
		m_MainEvent = nullptr;
		SecondaryEvent = m_SecondaryEvent;
		m_SecondaryEvent = nullptr;
		MainSock = m_MainSock;
		m_MainSock = -1;
		SecondarySock = m_SecondarySock;
		m_SecondarySock = -1;
		m_Port = 0;
	}

	// Close the LibEvent handles outside m_CS:
	if (MainEvent != nullptr)
	{
		event_free(MainEvent);
	}
	if (SecondaryEvent != nullptr)
	{
		event_free(SecondaryEvent);
	}

	// Close the OS sockets:
	if (UDPEndpointImplHelper::IsValidSocket(MainSock))
	{
		evutil_closesocket(MainSock);
	}
	if (UDPEndpointImplHelper::IsValidSocket(SecondarySock))
	{
		evutil_closesocket(SecondarySock);
	}
}





bool cUDPEndpointImpl::IsOpen(void) const
{
	cCSLock Lock(m_CS);
	return (m_Port != 0);
}





UInt16 cUDPEndpointImpl::GetPort(void) const
{
	cCSLock Lock(m_CS);
	return m_Port;
}





bool cUDPEndpointImpl::Send(const AString & a_Payload, const AString & a_Host, UInt16 a_Port)
{
	cCSLock Lock(m_CS);
	if ((m_Port == 0) || !UDPEndpointImplHelper::IsValidSocket(m_MainSock))
	{
		return false;
	}

	// If a_Host is an IP address, send the data directly:
	sockaddr_storage sa;
	int salen = static_cast<int>(sizeof(sa));
	memset(&sa, 0, sizeof(sa));
	if (evutil_parse_sockaddr_port(a_Host.c_str(), reinterpret_cast<sockaddr *>(&sa), &salen) != 0)
	{
		// a_Host is a hostname, we need to do a lookup first:
		auto queue = std::make_shared<cUDPSendAfterLookup>(a_Payload, a_Port, weak_from_this());
		return cNetwork::HostnameToIP(a_Host, queue);
	}

	// a_Host is an IP address and has been parsed into "sa"
	// Insert the correct port and send data:
	int NumSent;
	switch (sa.ss_family)
	{
		case AF_INET:
		{
			reinterpret_cast<sockaddr_in *>(&sa)->sin_port = htons(a_Port);
			if (m_IsMainSockIPv6)
			{
				if (UDPEndpointImplHelper::IsValidSocket(m_SecondarySock))
				{
					// The secondary socket, which is always IPv4, is present:
					NumSent = static_cast<int>(sendto(m_SecondarySock, a_Payload.data(), a_Payload.size(), 0, reinterpret_cast<const sockaddr *>(&sa), static_cast<socklen_t>(salen)));
				}
				else
				{
					// Need to convert IPv4 to IPv6 address before sending:
					sockaddr_in6 IPv6;
					ConvertIPv4ToMappedIPv6(*reinterpret_cast<sockaddr_in *>(&sa), IPv6);
					NumSent = static_cast<int>(sendto(m_MainSock, a_Payload.data(), a_Payload.size(), 0, reinterpret_cast<const sockaddr *>(&IPv6), static_cast<socklen_t>(sizeof(IPv6))));
				}
			}
			else
			{
				NumSent = static_cast<int>(sendto(m_MainSock, a_Payload.data(), a_Payload.size(), 0, reinterpret_cast<const sockaddr *>(&sa), static_cast<socklen_t>(salen)));
			}
			break;
		}

		case AF_INET6:
		{
			reinterpret_cast<sockaddr_in6 *>(&sa)->sin6_port = htons(a_Port);
			NumSent = static_cast<int>(sendto(m_MainSock, a_Payload.data(), a_Payload.size(), 0, reinterpret_cast<const sockaddr *>(&sa), static_cast<socklen_t>(salen)));
			break;
		}
		default:
		{
			LOGD("UDP sendto: Invalid address family for address \"%s\".", a_Host.c_str());
			return false;
		}
	}
	return (NumSent > 0);
}





void cUDPEndpointImpl::SendResolved(
	const AString & a_Data,
	bool a_HasIPv4, const sockaddr_in & a_AddrIPv4,
	bool a_HasIPv6, const sockaddr_in6 & a_AddrIPv6
)
{
	cCSLock Lock(m_CS);
	if ((m_Port == 0) || !UDPEndpointImplHelper::IsValidSocket(m_MainSock))
	{
		return;
	}

	if (m_IsMainSockIPv6)
	{
		if (a_HasIPv6)
		{
			sendto(m_MainSock, a_Data.data(), a_Data.size(), 0, reinterpret_cast<const sockaddr *>(&a_AddrIPv6), static_cast<socklen_t>(sizeof(a_AddrIPv6)));
		}
		else if (a_HasIPv4)
		{
			if (UDPEndpointImplHelper::IsValidSocket(m_SecondarySock))
			{
				sendto(m_SecondarySock, a_Data.data(), a_Data.size(), 0, reinterpret_cast<const sockaddr *>(&a_AddrIPv4), static_cast<socklen_t>(sizeof(a_AddrIPv4)));
			}
			else
			{
				sockaddr_in AddrV4 = a_AddrIPv4;
				sockaddr_in6 AddrV6 = {};
				ConvertIPv4ToMappedIPv6(AddrV4, AddrV6);
				sendto(m_MainSock, a_Data.data(), a_Data.size(), 0, reinterpret_cast<const sockaddr *>(&AddrV6), static_cast<socklen_t>(sizeof(AddrV6)));
			}
		}
		else
		{
			LOGD("UDP endpoint queued sendto: Name not resolved");
		}
	}
	else
	{
		if (!a_HasIPv4)
		{
			LOGD("UDP endpoint queued sendto: Name not resolved to IPv4 for an IPv4-only socket");
			return;
		}
		sendto(m_MainSock, a_Data.data(), a_Data.size(), 0, reinterpret_cast<const sockaddr *>(&a_AddrIPv4), static_cast<socklen_t>(sizeof(a_AddrIPv4)));
	}
}





void cUDPEndpointImpl::EnableBroadcasts(void)
{
	cCSLock Lock(m_CS);
	ASSERT(m_Port != 0);
	if ((m_Port == 0) || !UDPEndpointImplHelper::IsValidSocket(m_MainSock))
	{
		return;
	}

	// Enable broadcasts on the main socket:
	// Some OSes use ints, others use chars, so we try both
	int broadcastInt = 1;
	char broadcastChar = 1;
	// (Note that Windows uses const char * for option values, while Linux uses const void *)
	if (setsockopt(m_MainSock, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char *>(&broadcastInt), sizeof(broadcastInt)) == -1)
	{
		if (setsockopt(m_MainSock, SOL_SOCKET, SO_BROADCAST, &broadcastChar, sizeof(broadcastChar)) == -1)
		{
			int err = EVUTIL_SOCKET_ERROR();
			LOGWARNING("Cannot enable broadcasts on port %d: %d (%s)", m_Port, err, SocketErrorToString(err).c_str());
			return;
		}

		// Enable broadcasts on the secondary socket, if opened (use char, it worked for primary):
		if (UDPEndpointImplHelper::IsValidSocket(m_SecondarySock))
		{
			if (setsockopt(m_SecondarySock, SOL_SOCKET, SO_BROADCAST, &broadcastChar, sizeof(broadcastChar)) == -1)
			{
				int err = EVUTIL_SOCKET_ERROR();
				LOGWARNING("Cannot enable broadcasts on port %d (secondary): %d (%s)", m_Port, err, SocketErrorToString(err).c_str());
			}
		}
		return;
	}

	// Enable broadcasts on the secondary socket, if opened (use int, it worked for primary):
	if (UDPEndpointImplHelper::IsValidSocket(m_SecondarySock))
	{
		if (setsockopt(m_SecondarySock, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char *>(&broadcastInt), sizeof(broadcastInt)) == -1)
		{
			int err = EVUTIL_SOCKET_ERROR();
			LOGWARNING("Cannot enable broadcasts on port %d (secondary): %d (%s)", m_Port, err, SocketErrorToString(err).c_str());
		}
	}
}





void cUDPEndpointImpl::Open(UInt16 a_Port)
{
	cCSLock Lock(m_CS);
	ASSERT(m_Port == 0);  // Must not be already open

	// Make sure the cNetwork internals are innitialized:
	cNetworkSingleton::Get();

	// Set up the main socket:
	// It should listen on IPv6 with IPv4 fallback, when available; IPv4 when IPv6 is not available.
	bool NeedsTwoSockets = false;
	m_IsMainSockIPv6 = true;
	m_MainSock = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);

	int err;
	if (!UDPEndpointImplHelper::IsValidSocket(m_MainSock))
	{
		// Failed to create IPv6 socket, create an IPv4 one instead:
		m_IsMainSockIPv6 = false;
		err = EVUTIL_SOCKET_ERROR();
		LOGD("UDP: Failed to create IPv6 MainSock: %d (%s)", err, SocketErrorToString(err).c_str());
		m_MainSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
		if (!UDPEndpointImplHelper::IsValidSocket(m_MainSock))
		{
			err = EVUTIL_SOCKET_ERROR();
			m_MainSock = -1;
			Lock.Unlock();
			m_Callbacks.OnError(err, fmt::format(FMT_STRING("Cannot create UDP socket for port {}: {} ({})"),
				a_Port, err, SocketErrorToString(err))
			);
			return;
		}

		// Allow the port to be reused right after the socket closes:
		if (evutil_make_listen_socket_reuseable(m_MainSock) != 0)
		{
			err = EVUTIL_SOCKET_ERROR();
			LOG("UDP Port %d cannot be made reusable: %d (%s). Restarting the server might not work.",
				a_Port, err, SocketErrorToString(err).c_str()
			);
		}

		// Bind to all interfaces:
		sockaddr_in name;
		memset(&name, 0, sizeof(name));
		name.sin_family = AF_INET;
		name.sin_port = ntohs(a_Port);
		if (bind(m_MainSock, reinterpret_cast<const sockaddr *>(&name), sizeof(name)) != 0)
		{
			err = EVUTIL_SOCKET_ERROR();
			evutil_closesocket(m_MainSock);
			m_MainSock = -1;
			Lock.Unlock();
			m_Callbacks.OnError(err, fmt::format(FMT_STRING("Cannot bind UDP port {}: {} ({})"),
				a_Port, err, SocketErrorToString(err))
			);
			return;
		}
	}
	else
	{
		// IPv6 socket created, switch it into "dualstack" mode:
		UInt32 Zero = 0;
		#ifdef _WIN32
			// WinXP doesn't support this feature, so if the setting fails, create another socket later on:
			int res = setsockopt(m_MainSock, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char *>(&Zero), sizeof(Zero));
			err = EVUTIL_SOCKET_ERROR();
			NeedsTwoSockets = ((res == SOCKET_ERROR) && (err == WSAENOPROTOOPT));
		#else
			setsockopt(m_MainSock, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char *>(&Zero), sizeof(Zero));
		#endif

		// Allow the port to be reused right after the socket closes:
		if (evutil_make_listen_socket_reuseable(m_MainSock) != 0)
		{
			err  = EVUTIL_SOCKET_ERROR();
			LOG("UDP Port %d cannot be made reusable: %d (%s). Restarting the server might not work.",
				a_Port, err, SocketErrorToString(err).c_str()
			);
		}

		// Bind to all interfaces:
		sockaddr_in6 name;
		memset(&name, 0, sizeof(name));
		name.sin6_family = AF_INET6;
		name.sin6_port = ntohs(a_Port);
		if (bind(m_MainSock, reinterpret_cast<const sockaddr *>(&name), sizeof(name)) != 0)
		{
			err = EVUTIL_SOCKET_ERROR();
			evutil_closesocket(m_MainSock);
			m_MainSock = -1;
			Lock.Unlock();
			m_Callbacks.OnError(err, fmt::format(FMT_STRING("Cannot bind to UDP port {}: {} ({})"),
				a_Port, err, SocketErrorToString(err))
			);
			return;
		}
	}
	if (evutil_make_socket_nonblocking(m_MainSock) != 0)
	{
		err = EVUTIL_SOCKET_ERROR();
		evutil_closesocket(m_MainSock);
		m_MainSock = -1;
		Lock.Unlock();
		m_Callbacks.OnError(err, fmt::format(FMT_STRING("Cannot make socket on UDP port {} nonblocking: {} ({})"),
			a_Port, err, SocketErrorToString(err))
		);
		return;
	}
	// Read the actual port number on which the socket is listening BEFORE registering libevent callbacks:
	{
		sockaddr_storage name = {};
		socklen_t namelen = static_cast<socklen_t>(sizeof(name));
		if (getsockname(m_MainSock, reinterpret_cast<sockaddr *>(&name), &namelen) != 0)
		{
			err = EVUTIL_SOCKET_ERROR();
			evutil_closesocket(m_MainSock);
			m_MainSock = -1;
			Lock.Unlock();
			m_Callbacks.OnError(err, fmt::format(FMT_STRING("Cannot query bound UDP port {}: {} ({})"),
				a_Port, err, SocketErrorToString(err))
			);
			return;
		}
		switch (name.ss_family)
		{
			case AF_INET:
			{
				sockaddr_in * sin = reinterpret_cast<sockaddr_in *>(&name);
				m_Port = ntohs(sin->sin_port);
				break;
			}
			case AF_INET6:
			{
				sockaddr_in6 * sin6 = reinterpret_cast<sockaddr_in6 *>(&name);
				m_Port = ntohs(sin6->sin6_port);
				break;
			}
			default:
			{
				evutil_closesocket(m_MainSock);
				m_MainSock = -1;
				Lock.Unlock();
				m_Callbacks.OnError(EAFNOSUPPORT, fmt::format(FMT_STRING("Unsupported address family on UDP port {}"), a_Port));
				return;
			}
		}
		if (m_Port == 0)
		{
			evutil_closesocket(m_MainSock);
			m_MainSock = -1;
			Lock.Unlock();
			m_Callbacks.OnError(EINVAL, fmt::format(FMT_STRING("getsockname returned port 0 for UDP port {}"), a_Port));
			return;
		}
	}

	m_MainEvent = event_new(cNetworkSingleton::Get().GetEventBase(), m_MainSock, EV_READ | EV_PERSIST, RawCallback, this);
	if (m_MainEvent == nullptr)
	{
		evutil_closesocket(m_MainSock);
		m_MainSock = -1;
		m_Port = 0;
		Lock.Unlock();
		m_Callbacks.OnError(ENOMEM, fmt::format(FMT_STRING("Cannot create libevent handle for UDP port {}"), a_Port));
		return;
	}

	// If a secondary socket is required (WinXP dual-stack), initialize it before activating callbacks:
	if (NeedsTwoSockets)
	{
		LOGD("Creating a second UDP socket for IPv4");
		m_SecondarySock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);

		if (!UDPEndpointImplHelper::IsValidSocket(m_SecondarySock))
		{
			// Don't report as an error, the primary socket is working
			err = EVUTIL_SOCKET_ERROR();
			LOGD("Socket creation failed for secondary UDP socket for port %d: %d, %s", m_Port, err, SocketErrorToString(err).c_str());
		}
		else if (evutil_make_listen_socket_reuseable(m_SecondarySock) != 0)
		{
			err = EVUTIL_SOCKET_ERROR();
			LOGD("UDP Port %d cannot be made reusable (second socket): %d (%s). Restarting the server might not work.",
				a_Port, err, SocketErrorToString(err).c_str()
			);
			evutil_closesocket(m_SecondarySock);
			m_SecondarySock = -1;
		}
		else if (evutil_make_socket_nonblocking(m_SecondarySock) != 0)
		{
			err = EVUTIL_SOCKET_ERROR();
			LOGD("evutil_make_socket_nonblocking() failed for secondary UDP socket: %d, %s", err, SocketErrorToString(err).c_str());
			evutil_closesocket(m_SecondarySock);
			m_SecondarySock = -1;
		}
		else
		{
			sockaddr_in name;
			memset(&name, 0, sizeof(name));
			name.sin_family = AF_INET;
			name.sin_port = ntohs(m_Port);
			if (bind(m_SecondarySock, reinterpret_cast<const sockaddr *>(&name), sizeof(name)) != 0)
			{
				err = EVUTIL_SOCKET_ERROR();
				LOGD("Cannot bind secondary socket to UDP port %d: %d (%s)", m_Port, err, SocketErrorToString(err).c_str());
				evutil_closesocket(m_SecondarySock);
				m_SecondarySock = -1;
			}
			else
			{
				m_SecondaryEvent = event_new(cNetworkSingleton::Get().GetEventBase(), m_SecondarySock, EV_READ | EV_PERSIST, RawCallback, this);
				if (m_SecondaryEvent == nullptr)
				{
					evutil_closesocket(m_SecondarySock);
					m_SecondarySock = -1;
				}
			}
		}
	}

	// Activate events only after all members (m_Port, sockets, events) are fully initialized:
	event_add(m_MainEvent, nullptr);
	if (m_SecondaryEvent != nullptr)
	{
		event_add(m_SecondaryEvent, nullptr);
	}
}





void cUDPEndpointImpl::RawCallback(evutil_socket_t a_Socket, short a_What, void * a_Self)
{
	cUDPEndpointImpl * Self = reinterpret_cast<cUDPEndpointImpl *>(a_Self);
	Self->Callback(a_Socket, a_What);
}





void cUDPEndpointImpl::Callback(evutil_socket_t a_Socket, short a_What)
{
	if ((a_What & EV_READ) != 0)
	{
		// Receive datagram from the socket:
		char buf[64 KiB];
		sockaddr_storage sa = {};
		socklen_t salen = static_cast<socklen_t>(sizeof(sa));
		auto len = recvfrom(a_Socket, buf, sizeof(buf), 0, reinterpret_cast<sockaddr *>(&sa), &salen);
		if (len >= 0)
		{
			// Convert the remote IP address to a string:
			char RemoteHost[128] = {};
			UInt16 RemotePort = 0;
			switch (sa.ss_family)
			{
				case AF_INET:
				{
					if (salen < static_cast<socklen_t>(sizeof(sockaddr_in)))
					{
						return;
					}
					auto sin = reinterpret_cast<sockaddr_in *>(&sa);
					if (evutil_inet_ntop(sa.ss_family, &sin->sin_addr, RemoteHost, sizeof(RemoteHost)) == nullptr)
					{
						return;
					}
					RemotePort = ntohs(sin->sin_port);
					break;
				}
				case AF_INET6:
				{
					if (salen < static_cast<socklen_t>(sizeof(sockaddr_in6)))
					{
						return;
					}
					auto sin = reinterpret_cast<sockaddr_in6 *>(&sa);
					if (evutil_inet_ntop(sa.ss_family, &sin->sin6_addr, RemoteHost, sizeof(RemoteHost)) == nullptr)
					{
						return;
					}
					RemotePort = ntohs(sin->sin6_port);
					break;
				}
				default:
				{
					return;
				}
			}

			// Call the callback:
			m_Callbacks.OnReceivedData(buf, static_cast<size_t>(len), RemoteHost, RemotePort);
		}
	}
}





////////////////////////////////////////////////////////////////////////////////
// cNetwork API:

cUDPEndpointPtr cNetwork::CreateUDPEndpoint(UInt16 a_Port, cUDPEndpoint::cCallbacks & a_Callbacks)
{
	return std::make_shared<cUDPEndpointImpl>(a_Port, a_Callbacks);
}




