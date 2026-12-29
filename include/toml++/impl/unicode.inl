//# This file is a part of toml++ and is subject to the the terms of the MIT license.
//# Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
//# See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT
#pragma once

//# {{
#include "preprocessor.hpp"
#if !TOML_IMPLEMENTATION
#error This is an implementation-only header.
#endif
//# }}

#include "unicode.hpp"
#include "simd.hpp"
#include "header_start.hpp"

TOML_ANON_NAMESPACE_START
{
	TOML_INTERNAL_LINKAGE
	constexpr uint64_t word_high_bits = 0x8080808080808080ull;

	// the first byte is the lowest, whatever the byte order
	TOML_PURE_GETTER
	TOML_INTERNAL_LINKAGE
	uint64_t load_word(const char* bytes) noexcept
	{
		uint64_t word = {};
		std::memcpy(&word, bytes, 8u);
#if defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
		word = __builtin_bswap64(word);
#endif
		return word;
	}

	TOML_CONST_GETTER
	TOML_INTERNAL_LINKAGE
	unsigned trailing_zeros(uint64_t bits) noexcept
	{
#if TOML_GCC_LIKE
		return static_cast<unsigned>(__builtin_ctzll(bits));
#else
		static constexpr unsigned char positions[64] = {
			0,	1,	48, 2,	57, 49, 28, 3,	61, 58, 50, 42, 38, 29, 17, 4,	62, 55, 59, 36, 53, 51,
			43, 22, 45, 39, 33, 30, 24, 18, 12, 5,	63, 47, 56, 27, 60, 41, 37, 16, 54, 35, 52, 21,
			44, 32, 23, 11, 46, 26, 40, 15, 34, 20, 31, 10, 25, 14, 19, 9,	13, 8,	7,	6
		};
		return positions[((bits & (~bits + 1u)) * 0x03F79D71B4CB0A89ull) >> 58];
#endif
	}

	// how many ascii bytes the first n start with
	TOML_PURE_GETTER
	TOML_INTERNAL_LINKAGE
	size_t ascii_length(const char* bytes, size_t n) noexcept
	{
		size_t i = {};
#if TOML_HAS_SSE2
		for (const size_t end = n - (n % 16u); i < end; i += 16u)
			if (const auto high = static_cast<unsigned>(
					_mm_movemask_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(bytes + i)))))
				return i + trailing_zeros(high);
#endif
		for (; n - i >= 8u; i += 8u)
			if (const auto high = load_word(bytes + i) & word_high_bits)
				return i + (trailing_zeros(high) / 8u);
		while (i < n && static_cast<unsigned char>(bytes[i]) < 0x80u)
			i++;
		return i;
	}
}
TOML_ANON_NAMESPACE_END;

TOML_IMPL_NAMESPACE_START
{
	// inlined, it makes gcc generate a slower loop for the string scan in the formatters
	TOML_PURE_GETTER
	TOML_ATTR(nonnull)
	TOML_NEVER_INLINE
	TOML_EXTERNAL_LINKAGE
	bool is_ascii(const char* str, size_t len) noexcept
	{
		return ascii_length(str, len) == len;
	}
}
TOML_IMPL_NAMESPACE_END;

#include "header_end.hpp"
