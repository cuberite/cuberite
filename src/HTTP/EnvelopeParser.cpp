
// EnvelopeParser.cpp

// Implements the cEnvelopeParser class representing a parser for RFC-822 envelope headers, used both in HTTP and in MIME

#include "Globals.h"
#include "EnvelopeParser.h"
#include "../FormalKernels.h"





cEnvelopeParser::cEnvelopeParser(cCallbacks & a_Callbacks) :
	m_Callbacks(a_Callbacks),
	m_IsInHeaders(true),
	m_AllowObsFold(true)
{
}





static constexpr size_t MAX_ENVELOPE_LINE_LENGTH = 16384;

size_t cEnvelopeParser::Parse(const char * a_Data, size_t a_Size)
{
	if (!m_IsInHeaders)
	{
		return 0;
	}

	// Start searching 1 char from the end of the already received data, if available:
	auto searchStart = m_IncomingData.size();
	searchStart = (searchStart > 1) ? searchStart - 1 : 0;

	m_IncomingData.append(a_Data, a_Size);

	size_t idxCRLF = m_IncomingData.find("\r\n", searchStart);
	if (idxCRLF == AString::npos)
	{
		if (m_IncomingData.size() > MAX_ENVELOPE_LINE_LENGTH)
		{
			m_IsInHeaders = false;
			return AString::npos;
		}
		// Not a complete line yet, all input consumed:
		return a_Size;
	}

	// Parse as many lines as found:
	size_t Last = 0;
	do
	{
		if ((idxCRLF - Last) > MAX_ENVELOPE_LINE_LENGTH)
		{
			m_IsInHeaders = false;
			return AString::npos;
		}
		if (idxCRLF == Last)
		{
			// This was the last line of the data. Finish whatever value has been cached and return:
			NotifyLast();
			m_IsInHeaders = false;
			const size_t ConsumedTotal = idxCRLF + 2;
			const size_t PriorSize = m_IncomingData.size() - a_Size;
			return (ConsumedTotal >= PriorSize) ? (ConsumedTotal - PriorSize) : 0;
		}
		if (!ParseLine(m_IncomingData.c_str() + Last, idxCRLF - Last))
		{
			// An error has occurred
			m_IsInHeaders = false;
			return AString::npos;
		}
		Last = idxCRLF + 2;
		idxCRLF = m_IncomingData.find("\r\n", idxCRLF + 2);
	} while (idxCRLF != AString::npos);
	m_IncomingData.erase(0, Last);
	if (m_IncomingData.size() > MAX_ENVELOPE_LINE_LENGTH)
	{
		m_IsInHeaders = false;
		return AString::npos;
	}

	// Parsed all lines and still expecting more
	return a_Size;
}





void cEnvelopeParser::Reset(void)
{
	m_IsInHeaders = true;
	m_IncomingData.clear();
	m_LastKey.clear();
	m_LastValue.clear();
}





void cEnvelopeParser::NotifyLast(void)
{
	if (!m_LastKey.empty())
	{
		m_Callbacks.OnHeaderLine(m_LastKey, m_LastValue);
		m_LastKey.clear();
	}
	m_LastValue.clear();
}





bool cEnvelopeParser::ParseLine(const char * a_Data, size_t a_Size)
{
	ASSERT(a_Size > 0);

	// Reject bare CR, bare LF, NUL, and control characters (RFC 9112 section 2.2 / 5.5 smuggling prevention):
	for (size_t i = 0; i < a_Size; ++i)
	{
		const auto Ch = static_cast<unsigned char>(a_Data[i]);
		if ((Ch == '\r') || (Ch == '\n') || ((Ch < 0x20) && (Ch != '\t')) || (Ch == 0x7f))
		{
			return false;
		}
	}

	if ((a_Data[0] == ' ') || (a_Data[0] == '\t'))
	{
		// This line is a continuation for the previous line (obs-fold)
		if (!m_AllowObsFold || m_LastKey.empty())
		{
			return false;
		}
		// Append, including the whitespace in a_Data[0], while capping total unfolded header length:
		if ((m_LastValue.size() > MAX_ENVELOPE_LINE_LENGTH) || (a_Size > (MAX_ENVELOPE_LINE_LENGTH - m_LastValue.size())))
		{
			return false;
		}
		m_LastValue.append(a_Data, a_Size);
		return true;
	}

	// This is a line with a new key:
	NotifyLast();
	for (size_t i = 0; i < a_Size; i++)
	{
		if (a_Data[i] == ':')
		{
			if (i == 0)
			{
				// Empty header field-name
				return false;
			}
			m_LastKey.assign(a_Data, i);
			// Skip optional leading OWS (SP / HTAB) after ':' instead of blindly skipping 1 byte
			// (RFC 9112 section 5.1: OWS is optional; blindly skipping i + 2 dropped the first digit of "Content-Length:15"!):
			size_t ValStart = i + 1;
			while ((ValStart < a_Size) && ((a_Data[ValStart] == ' ') || (a_Data[ValStart] == '\t')))
			{
				++ValStart;
			}
			size_t ValEnd = a_Size;
			while ((ValEnd > ValStart) && ((a_Data[ValEnd - 1] == ' ') || (a_Data[ValEnd - 1] == '\t')))
			{
				--ValEnd;
			}
			m_LastValue.assign(a_Data + ValStart, ValEnd - ValStart);
			return true;
		}
		if (!FormalKernels::IsHttpTokenChar(static_cast<unsigned char>(a_Data[i])))
		{
			// Invalid character (e.g. whitespace or control char) inside header field-name
			return false;
		}
	}  // for i - a_Data[]

	// No colon was found, key-less header??
	return false;
}




