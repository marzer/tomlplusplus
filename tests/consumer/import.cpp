// This file is a part of toml++ and is subject to the the terms of the MIT license.
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
// See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT

#ifdef _MSC_VER
// msvc 14.52 bug: C3774 in <optional> without this
#include <compare>
#endif

import tomlplusplus;

template <typename Flags>
constexpr bool has_flag_operators(Flags a, Flags b)
{
	Flags flags = a;
	flags |= b;
	flags &= ~a;
	flags ^= a;
	return flags == (a | b) && (flags ^ b) == a && !(a & b);
}

static_assert(has_flag_operators(toml::format_flags::indent_sub_tables, toml::format_flags::indent_array_elements));
static_assert(has_flag_operators(toml::value_flags::format_as_binary, toml::value_flags::format_as_octal));

int main()
{
	// enough values and inline tables to fail if msvc destroys a parser scope guard twice (#288)
	toml::parse_result result = toml::parse("a = 1\nb = { c = 2 }\nd = { e = 3 }\nanswer = 42");
	return result["answer"].value_or(0) == 42 ? 0 : 1;
}
