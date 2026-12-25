
// tolua++.h

// Redirection file, needed because ToLua++ generates the Bindings.cpp file with >> #include "tolua++.h" <<
// Only used from Bindings.cpp




#include "tolua++/include/tolua++.h"

#ifdef __cplusplus
#include <cmath>
#include <limits>
#include <type_traits>

/** Converts a Lua lua_Number (double) to a C++ arithmetic or enum type without float-cast-overflow UB
when Lua passes NaN, +/-Inf, or out-of-range doubles (e.g. 1e20) into tolua++-generated bindings. */
template <typename T>
inline T tolua_safe_number_cast(lua_Number a_Val)
{
	using RawT = std::remove_cv_t<T>;
	if constexpr ((std::is_same_v<RawT, double>) || (std::is_same_v<RawT, long double>))
	{
		return static_cast<T>(a_Val);
	}
	else if constexpr (std::is_same_v<RawT, float>)
	{
		if (!std::isfinite(a_Val))
		{
			return static_cast<float>(a_Val);
		}
		constexpr double MaxF = static_cast<double>(std::numeric_limits<float>::max());
		if (a_Val > MaxF)
		{
			return std::numeric_limits<float>::infinity();
		}
		if (a_Val < -MaxF)
		{
			return -std::numeric_limits<float>::infinity();
		}
		return static_cast<float>(a_Val);
	}
	else if constexpr (std::is_enum_v<RawT>)
	{
		using Underlying = std::underlying_type_t<RawT>;
		return static_cast<T>(tolua_safe_number_cast<Underlying>(a_Val));
	}
	else if constexpr (std::is_same_v<RawT, bool>)
	{
		return (a_Val != 0.0);
	}
	else if constexpr (std::is_integral_v<RawT>)
	{
		if (!std::isfinite(a_Val))
		{
			return static_cast<T>(0);
		}
		if constexpr (sizeof(RawT) >= 8)
		{
			if constexpr (std::is_signed_v<RawT>)
			{
				// -2^63 and +2^63 are exact in IEEE-754 double (+2^63 is 1 above INT64_MAX):
				if (a_Val <= -9223372036854775808.0)
				{
					return std::numeric_limits<RawT>::min();
				}
				if (a_Val >= 9223372036854775808.0)
				{
					return std::numeric_limits<RawT>::max();
				}
				return static_cast<T>(a_Val);
			}
			else
			{
				// 0.0 and +2^64 are exact in IEEE-754 double (+2^64 is 1 above UINT64_MAX):
				if (a_Val <= 0.0)
				{
					return static_cast<T>(0);
				}
				if (a_Val >= 18446744073709551616.0)
				{
					return std::numeric_limits<RawT>::max();
				}
				return static_cast<T>(a_Val);
			}
		}
		else
		{
			// All 32-bit and narrower integer bounds are exact in IEEE-754 double:
			constexpr double MinD = static_cast<double>(std::numeric_limits<RawT>::min());
			constexpr double MaxD = static_cast<double>(std::numeric_limits<RawT>::max());
			if (a_Val <= MinD)
			{
				return std::numeric_limits<RawT>::min();
			}
			if (a_Val >= MaxD)
			{
				return std::numeric_limits<RawT>::max();
			}
			return static_cast<T>(a_Val);
		}
	}
	else
	{
		return static_cast<T>(a_Val);
	}
}
#endif  // __cplusplus

#ifdef _MSC_VER
	// Disable specific warnings for the generated Bindings.cpp file:
	#pragma warning(disable: 4800)  // 'int' : forcing value to bool 'true' or 'false' (performance warning)
#endif  // _MSC_VER




