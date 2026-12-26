
// UDPEndpointImpl.h

// Declares the cUDPEndpointImpl class representing an implementation of an endpoint in UDP communication





#pragma once

#include "Network.h"
#include "CriticalSection.h"
#include <event2/event.h>





// fwd:
class cUDPEndpointImpl;
typedef std::shared_ptr<cUDPEndpointImpl> cUDPEndpointImplPtr;





class cUDPEndpointImpl:
	public cUDPEndpoint,
	public std::enable_shared_from_this<cUDPEndpointImpl>
{
	using Super = cUDPEndpoint;

public:

	/** Creates a new instance of the endpoint, with the specified callbacks.
	Tries to open on the specified port; if it fails, the endpoint is left in the "closed" state.
	If a_Port is 0, the OS is free to assign any port number it likes to the endpoint. */
	cUDPEndpointImpl(UInt16 a_Port, cUDPEndpoint::cCallbacks & a_Callbacks);

	virtual ~cUDPEndpointImpl() override;

	// cUDPEndpoint overrides:
	virtual void Close(void) override;
	virtual bool IsOpen(void) const override;
	virtual UInt16 GetPort(void) const override;
	virtual bool Send(const AString & a_Payload, const AString & a_Host, UInt16 a_Port) override;
	virtual void EnableBroadcasts(void) override;

	/** Sends a datagram to a resolved IPv4 or IPv6 address under m_CS so Close() cannot
	race with async DNS callbacks and reuse closed file descriptors. */
	void SendResolved(
		const AString & a_Data,
		bool a_HasIPv4, const sockaddr_in & a_AddrIPv4,
		bool a_HasIPv6, const sockaddr_in6 & a_AddrIPv6
	);

protected:
	/** Protects endpoint socket and event state across Close, IsOpen, GetPort, Send, and EnableBroadcasts. */
	mutable cCriticalSection m_CS;

	/** The local port on which the endpoint is open.
	If this is zero, it means the endpoint is closed - either opening has failed, or it has been closed explicitly. */
	UInt16 m_Port TSA_GUARDED_BY(m_CS);

	/** The primary underlying OS socket. */
	evutil_socket_t m_MainSock TSA_GUARDED_BY(m_CS);

	/** True if m_MainSock is in the IPv6 namespace (needs IPv6 addresses for sending). */
	bool m_IsMainSockIPv6 TSA_GUARDED_BY(m_CS);

	/** The secondary OS socket (if primary doesn't support dualstack). */
	evutil_socket_t m_SecondarySock TSA_GUARDED_BY(m_CS);

	/** The LibEvent handle for the primary socket. */
	event * m_MainEvent TSA_GUARDED_BY(m_CS);

	/** The LibEvent handle for the secondary socket. */
	event * m_SecondaryEvent TSA_GUARDED_BY(m_CS);


	/** Creates and opens the socket on the specified port.
	If a_Port is 0, the OS is free to assign any port number it likes to the endpoint.
	If the opening fails, the OnError() callback is called and the endpoint is left "closed" (IsOpen() returns false). */
	void Open(UInt16 a_Port);

	/** The callback that LibEvent calls when an event occurs on one of the sockets.
	Calls Callback() on a_Self. */
	static void RawCallback(evutil_socket_t a_Socket, short a_What, void * a_Self);

	/** The callback that is called when an event occurs on one of the sockets. */
	void Callback(evutil_socket_t a_Socket, short a_What);
};




