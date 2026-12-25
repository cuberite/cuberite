#pragma once

#include <type_traits>

#ifdef __clang__
	#pragma clang diagnostic push
	#pragma clang diagnostic ignored "-Wsign-conversion"
	#pragma clang diagnostic ignored "-Wsigned-enum-bitfield"
	#pragma clang diagnostic ignored "-Wfloat-equal"
	#pragma clang diagnostic ignored "-Wundefined-func-template"
#endif

#include <fmt/format.h>
#include <fmt/printf.h>

#ifdef __clang__
	#pragma clang diagnostic pop
#endif

// Allow formatting enums as their underlying integer type (preserves fmt < 10 behavior):
template <typename EnumType>
struct fmt::formatter<EnumType, char, std::enable_if_t<std::is_enum_v<EnumType>>> :
	fmt::formatter<std::underlying_type_t<EnumType>>
{
	template <typename FormatContext>
	auto format(EnumType a_Value, FormatContext & a_Ctx) const
	{
		return fmt::formatter<std::underlying_type_t<EnumType>>::format(
			static_cast<std::underlying_type_t<EnumType>>(a_Value), a_Ctx
		);
	}
};

