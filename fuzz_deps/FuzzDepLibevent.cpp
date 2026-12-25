// FuzzDepLibevent.cpp
// libFuzzer harness for vendored lib/libevent (2.1.13-stable):
// Tests evutil_parse_sockaddr_port, evhttp URI / query / encode / decode / htmlescape parsers,
// and evbuffer streaming / readln / search / pullup / prepend operations.

#include <event2/buffer.h>
#include <event2/http.h>
#include <event2/keyvalq_struct.h>
#include <event2/util.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

namespace
{

void FuzzSockaddr(const std::string & str)
{
	struct sockaddr_storage ss{};
	int outLen = sizeof(ss);
	if (evutil_parse_sockaddr_port(str.c_str(), reinterpret_cast<struct sockaddr *>(&ss), &outLen) == 0)
	{
		char hostBuf[128];
		if (ss.ss_family == AF_INET)
		{
			auto * sin = reinterpret_cast<const struct sockaddr_in *>(&ss);
			(void)evutil_inet_ntop(AF_INET, &sin->sin_addr, hostBuf, sizeof(hostBuf));
		}
		else if (ss.ss_family == AF_INET6)
		{
			auto * sin6 = reinterpret_cast<const struct sockaddr_in6 *>(&ss);
			(void)evutil_inet_ntop(AF_INET6, &sin6->sin6_addr, hostBuf, sizeof(hostBuf));
		}
	}
}

void FuzzHttpUriAndQuery(const std::string & str, uint8_t flags)
{
	unsigned parseFlags = ((flags & 0x01) != 0) ? EVHTTP_URI_NONCONFORMANT : 0;
	struct evhttp_uri * uri = evhttp_uri_parse_with_flags(str.c_str(), parseFlags);
	if (uri != nullptr)
	{
		(void)evhttp_uri_get_scheme(uri);
		(void)evhttp_uri_get_userinfo(uri);
		(void)evhttp_uri_get_host(uri);
		(void)evhttp_uri_get_port(uri);
		(void)evhttp_uri_get_path(uri);
		(void)evhttp_uri_get_query(uri);
		(void)evhttp_uri_get_fragment(uri);

		char joinBuf[4096];
		(void)evhttp_uri_join(uri, joinBuf, sizeof(joinBuf));
		evhttp_uri_free(uri);
	}

	struct evkeyvalq params;
	if (evhttp_parse_query(str.c_str(), &params) == 0)
	{
		evhttp_clear_headers(&params);
	}
	if (evhttp_parse_query_str(str.c_str(), &params) == 0)
	{
		evhttp_clear_headers(&params);
	}

	char * encoded = evhttp_uriencode(str.c_str(), static_cast<ev_ssize_t>(str.size()), (flags & 0x02) != 0);
	if (encoded != nullptr)
	{
		size_t decodedLen = 0;
		char * decoded = evhttp_uridecode(encoded, (flags & 0x04) != 0, &decodedLen);
		std::free(decoded);
		std::free(encoded);
	}

	{
		size_t decodedLen = 0;
		char * decoded = evhttp_uridecode(str.c_str(), (flags & 0x08) != 0, &decodedLen);
		std::free(decoded);
	}

	char * escaped = evhttp_htmlescape(str.c_str());
	std::free(escaped);
}

void FuzzEvbuffer(const uint8_t * Data, size_t Size, uint8_t flags)
{
	struct evbuffer * buf = evbuffer_new();
	if (buf == nullptr)
	{
		return;
	}

	// Add data in chunks & test prepend to create multi-chain evbuffers:
	size_t chunk = 1 + (flags % 64);
	size_t offset = 0;
	bool prependNext = false;
	while (offset < Size)
	{
		size_t n = std::min(chunk, Size - offset);
		if (prependNext)
		{
			(void)evbuffer_prepend(buf, Data + offset, n);
		}
		else
		{
			(void)evbuffer_add(buf, Data + offset, n);
		}
		prependNext = !prependNext;
		offset += n;
	}

	// Test search, copyout, pullup:
	if (Size >= 2)
	{
		(void)evbuffer_search(buf, reinterpret_cast<const char *>(Data), std::min<size_t>(Size, 4), nullptr);
	}
	char copyBuf[128];
	(void)evbuffer_copyout(buf, copyBuf, sizeof(copyBuf));
	(void)evbuffer_pullup(buf, static_cast<ev_ssize_t>(std::min<size_t>(Size, 256)));

	// Test readln across all EOL styles:
	static const enum evbuffer_eol_style kEolStyles[] = {
		EVBUFFER_EOL_ANY,
		EVBUFFER_EOL_CRLF,
		EVBUFFER_EOL_CRLF_STRICT,
		EVBUFFER_EOL_LF,
		EVBUFFER_EOL_NUL
	};
	auto eolStyle = kEolStyles[flags % 5];
	int lines = 0;
	while (lines++ < 32)
	{
		size_t lineLen = 0;
		char * line = evbuffer_readln(buf, &lineLen, eolStyle);
		if (line == nullptr)
		{
			break;
		}
		std::free(line);
	}

	(void)evbuffer_drain(buf, evbuffer_get_length(buf));
	evbuffer_free(buf);
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * Data, size_t Size)
{
	if (Size < 2 || Size > 32768)
	{
		return 0;
	}

	const uint8_t mode = Data[0] % 3;
	const uint8_t flags = Data[1];
	const uint8_t * payload = Data + 2;
	const size_t payloadSize = Size - 2;

	if (mode == 0)
	{
		std::string s(reinterpret_cast<const char *>(payload), payloadSize);
		FuzzSockaddr(s);
	}
	else if (mode == 1)
	{
		std::string s(reinterpret_cast<const char *>(payload), payloadSize);
		FuzzHttpUriAndQuery(s, flags);
	}
	else
	{
		FuzzEvbuffer(payload, payloadSize, flags);
	}

	return 0;
}
