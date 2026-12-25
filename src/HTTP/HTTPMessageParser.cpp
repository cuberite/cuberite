
// HTTPMessageParser.cpp

// Implements the cHTTPMessageParser class that parses HTTP messages (request or response) being pushed into the parser,
// and reports the individual parts via callbacks

#include "Globals.h"
#include "HTTPMessageParser.h"





cHTTPMessageParser::cHTTPMessageParser(cHTTPMessageParser::cCallbacks & a_Callbacks):
	m_Callbacks(a_Callbacks),
	m_EnvelopeParser(*this)
{
	Reset();
}





size_t cHTTPMessageParser::Parse(const char * a_Data, size_t a_Size)
{
	// If parsing already finished, errored, or no data was provided, let the caller keep all the data:
	if (m_IsFinished || m_HasHadError || (a_Size == 0))
	{
		return 0;
	}

	// If still waiting for the status line, add to buffer and try parsing it:
	auto inBufferSoFar = m_Buffer.size();
	if (m_FirstLine.empty())
	{
		m_Buffer.append(a_Data, a_Size);
		auto bytesConsumedFirstLine = ParseFirstLine();
		if (bytesConsumedFirstLine == AString::npos)
		{
			return AString::npos;
		}
		ASSERT(bytesConsumedFirstLine <= inBufferSoFar + a_Size);  // Haven't consumed more data than there is in the buffer
		ASSERT(bytesConsumedFirstLine > inBufferSoFar);  // Have consumed at least the previous buffer contents
		if (m_FirstLine.empty())
		{
			// All data used, but not a complete status line yet.
			return a_Size;
		}
		if (m_HasHadError)
		{
			return AString::npos;
		}
		// Status line completed, feed the rest of the buffer into the envelope parser:
		auto bytesConsumedEnvelope = m_EnvelopeParser.Parse(m_Buffer.data(), m_Buffer.size());
		if ((bytesConsumedEnvelope == AString::npos) || m_HasHadError)
		{
			if (!m_HasHadError)
			{
				m_HasHadError = true;
				m_Callbacks.OnError("Failed to parse the envelope");
			}
			return AString::npos;
		}
		ASSERT(bytesConsumedEnvelope <= bytesConsumedFirstLine + a_Size);  // Haven't consumed more data than there was in the buffer
		m_Buffer.erase(0, bytesConsumedEnvelope);
		if (!m_EnvelopeParser.IsInHeaders())
		{
			HeadersFinished();
			if (m_HasHadError)
			{
				return AString::npos;
			}
			// Move remaining buffer data out before ParseBody, as callbacks may call Reset():
			AString BodyData = std::move(m_Buffer);
			m_Buffer.clear();
			auto bytesConsumedBody = ParseBody(BodyData.data(), BodyData.size());
			if (bytesConsumedBody == AString::npos)
			{
				// Error has already been reported by ParseBody, just bail out:
				return AString::npos;
			}
			return bytesConsumedBody + bytesConsumedEnvelope + bytesConsumedFirstLine - inBufferSoFar;
		}
		return a_Size;
	}  // if (m_FirstLine.empty())

	// If still parsing headers, send them to the envelope parser:
	if (m_EnvelopeParser.IsInHeaders())
	{
		auto bytesConsumed = m_EnvelopeParser.Parse(a_Data, a_Size);
		if ((bytesConsumed == AString::npos) || m_HasHadError)
		{
			if (!m_HasHadError)
			{
				m_HasHadError = true;
				m_Callbacks.OnError("Failed to parse the envelope");
			}
			return AString::npos;
		}
		if (!m_EnvelopeParser.IsInHeaders())
		{
			HeadersFinished();
			if (m_HasHadError)
			{
				return AString::npos;
			}
			// Process any data still left as message body:
			auto bytesConsumedBody = ParseBody(a_Data + bytesConsumed, a_Size - bytesConsumed);
			if (bytesConsumedBody == AString::npos)
			{
				// Error has already been reported by ParseBody, just bail out:
				return AString::npos;
			}
			return bytesConsumed + bytesConsumedBody;
		}
		return bytesConsumed;
	}

	// Already parsing the body
	return ParseBody(a_Data, a_Size);
}





void cHTTPMessageParser::Reset(void)
{
	m_HasHadError = false;
	m_IsFinished = false;
	m_FirstLine.clear();
	m_Buffer.clear();
	m_EnvelopeParser.Reset();
	m_TransferEncodingParser.reset();
	m_TransferEncoding.clear();
	m_ContentLength = 0;
	m_HasContentLength = false;
	m_HasTransferEncoding = false;
	m_NumHeaders = 0;
}





size_t cHTTPMessageParser::ParseFirstLine(void)
{
	static constexpr size_t MAX_FIRST_LINE_LENGTH = 16 * 1024;
	auto idxLineEnd = m_Buffer.find("\r\n");
	if (idxLineEnd == AString::npos)
	{
		if (m_Buffer.size() > MAX_FIRST_LINE_LENGTH)
		{
			m_HasHadError = true;
			m_Callbacks.OnError("First line exceeds maximum length");
			return AString::npos;
		}
		// Not a complete line yet
		return m_Buffer.size();
	}
	if (idxLineEnd > MAX_FIRST_LINE_LENGTH)
	{
		m_HasHadError = true;
		m_Callbacks.OnError("First line exceeds maximum length");
		return AString::npos;
	}
	if (idxLineEnd == 0)
	{
		m_HasHadError = true;
		m_Callbacks.OnError("Empty first line");
		return AString::npos;
	}
	// Reject bare CR, bare LF, NUL, and control characters in the start-line (RFC 9112 smuggling prevention):
	for (size_t i = 0; i < idxLineEnd; ++i)
	{
		const auto Ch = static_cast<unsigned char>(m_Buffer[i]);
		if ((Ch < 0x20) || (Ch == 0x7f))
		{
			m_HasHadError = true;
			m_Callbacks.OnError("Invalid control character in first line");
			return AString::npos;
		}
	}
	m_FirstLine = m_Buffer.substr(0, idxLineEnd);
	// RFC 9112 section 5.2: reject obs-fold in HTTP requests; allow in HTTP responses ("HTTP/...")
	const bool IsResponse = (m_FirstLine.size() >= 5) && (m_FirstLine.compare(0, 5, "HTTP/") == 0);
	m_EnvelopeParser.SetAllowObsFold(IsResponse);
	m_Buffer.erase(0, idxLineEnd + 2);
	m_Callbacks.OnFirstLine(m_FirstLine);
	return idxLineEnd + 2;
}





size_t cHTTPMessageParser::ParseBody(const char * a_Data, size_t a_Size)
{
	auto Parser = m_TransferEncodingParser;
	if (Parser == nullptr)
	{
		// We have no Transfer-encoding parser assigned. This should have happened when finishing the envelope
		OnError("No transfer encoding parser");
		return AString::npos;
	}

	// Parse the body using the transfer encoding parser:
	// (Note that TE parser returns the number of bytes left, while we return the number of bytes consumed)
	// Hold a local reference in `Parser` so callbacks calling Reset() cannot destroy it mid-Parse().
	const auto bytesLeft = Parser->Parse(a_Data, a_Size);
	if (bytesLeft == AString::npos)
	{
		return AString::npos;
	}
	return (bytesLeft <= a_Size) ? (a_Size - bytesLeft) : 0;
}





void cHTTPMessageParser::HeadersFinished(void)
{
	if (m_HasContentLength && m_HasTransferEncoding)
	{
		OnError("Conflicting Content-Length and Transfer-Encoding headers");
		return;
	}
	m_TransferEncodingParser = cTransferEncodingParser::Create(*this, m_TransferEncoding, m_ContentLength, m_EnvelopeParser.GetAllowObsFold());
	if (m_TransferEncodingParser == nullptr)
	{
		OnError(fmt::format(FMT_STRING("Unknown transfer encoding: {}"), m_TransferEncoding));
		return;
	}
	m_Callbacks.OnHeadersFinished();
}





void cHTTPMessageParser::OnHeaderLine(const AString & a_Key, const AString & a_Value)
{
	static constexpr size_t MaxHeaderCount = 256;
	static constexpr size_t MaxHeaderLength = 16 KiB;
	if ((++m_NumHeaders > MaxHeaderCount) || (a_Key.size() + a_Value.size() > MaxHeaderLength))
	{
		OnError("HTTP header count or size limit exceeded");
		return;
	}
	m_Callbacks.OnHeaderLine(a_Key, a_Value);
	auto Key = StrToLower(a_Key);
	if (Key == "content-length")
	{
		const AString Trimmed = TrimString(a_Value);
		const bool AllDigits = !Trimmed.empty() && std::all_of(Trimmed.begin(), Trimmed.end(), [](char a_Ch)
		{
			return ((a_Ch >= '0') && (a_Ch <= '9'));
		});
		size_t ParsedLen = 0;
		if (!AllDigits || !StringToInteger(Trimmed, ParsedLen))
		{
			OnError(fmt::format(FMT_STRING("Invalid content length header value: \"{}\""), a_Value));
			return;
		}
		if (m_HasContentLength && (ParsedLen != m_ContentLength))
		{
			OnError("Conflicting duplicate Content-Length headers");
			return;
		}
		m_HasContentLength = true;
		m_ContentLength = ParsedLen;
		return;
	}
	if (Key == "transfer-encoding")
	{
		if (m_HasTransferEncoding)
		{
			OnError("Duplicate Transfer-Encoding headers are not supported");
			return;
		}
		m_HasTransferEncoding = true;
		m_TransferEncoding = StrToLower(TrimString(a_Value));
		if (m_TransferEncoding.empty())
		{
			OnError("Empty Transfer-Encoding header is not valid");
			return;
		}
		return;
	}
}





void cHTTPMessageParser::OnError(const AString & a_ErrorDescription)
{
	m_HasHadError = true;
	m_Callbacks.OnError(a_ErrorDescription);
}





void cHTTPMessageParser::OnBodyData(const void * a_Data, size_t a_Size)
{
	m_Callbacks.OnBodyData(a_Data, a_Size);
}





void cHTTPMessageParser::OnBodyFinished(void)
{
	m_IsFinished = true;
	m_Callbacks.OnBodyFinished();
}




