
// SocketError.h

// Declares the thread-safe SocketErrorToString() helper for converting OS socket error codes to strings





#pragma once

#ifndef _WIN32
	#include <string.h>
#endif





namespace SocketErrorDetail
{
	#ifndef _WIN32
		/** Formats the result of GNU strerror_r() (which returns char *). */
		inline AString FormatStrerrorResult(const char * a_Result, const char * a_Buf, int a_ErrCode)
		{
			UNUSED(a_Buf);
			if ((a_Result != nullptr) && (a_Result[0] != '\0'))
			{
				return AString(a_Result);
			}
			return fmt::format(FMT_STRING("Socket error {}"), a_ErrCode);
		}

		/** Formats the result of XSI or POSIX strerror_r() (which returns int). */
		inline AString FormatStrerrorResult(int a_Result, const char * a_Buf, int a_ErrCode)
		{
			if ((a_Result == 0) && (a_Buf[0] != '\0'))
			{
				return AString(a_Buf);
			}
			return fmt::format(FMT_STRING("Socket error {}"), a_ErrCode);
		}
	#endif
}





/** Converts a platform socket error code (errno on POSIX, WSAGetLastError() on Windows)
into a human-readable string in a thread-safe manner. */
inline AString SocketErrorToString(int a_ErrCode)
{
	#ifdef _WIN32
		char ErrorBuf[512] = {};
		const DWORD MsgLen = FormatMessageA(
			FORMAT_MESSAGE_FROM_SYSTEM |
			FORMAT_MESSAGE_IGNORE_INSERTS |
			FORMAT_MESSAGE_MAX_WIDTH_MASK,
			nullptr,
			static_cast<DWORD>(a_ErrCode),
			MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
			ErrorBuf,
			static_cast<DWORD>(sizeof(ErrorBuf) - 1),
			nullptr
		);
		if (MsgLen == 0)
		{
			return fmt::format(FMT_STRING("Socket error {}"), a_ErrCode);
		}
		// Strip trailing CR, LF, and space characters added by FormatMessageA:
		size_t Len = static_cast<size_t>(MsgLen);
		while ((Len > 0) && ((ErrorBuf[Len - 1] == '\r') || (ErrorBuf[Len - 1] == '\n') || (ErrorBuf[Len - 1] == ' ')))
		{
			--Len;
		}
		if (Len == 0)
		{
			return fmt::format(FMT_STRING("Socket error {}"), a_ErrCode);
		}
		return AString(ErrorBuf, Len);
	#else
		char ErrorBuf[256] = {};
		return SocketErrorDetail::FormatStrerrorResult(strerror_r(a_ErrCode, ErrorBuf, sizeof(ErrorBuf)), ErrorBuf, a_ErrCode);
	#endif
}
