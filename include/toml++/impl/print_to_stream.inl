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

#include "print_to_stream.hpp"
#include "source_region.hpp"
#include "date_time.hpp"
#include "toml_formatter.hpp"
#include "value.hpp"
#include "array.hpp"
#include "table.hpp"
TOML_DISABLE_WARNINGS;
#include <ostream>
#if TOML_FLOAT_CHARCONV
#include <charconv>
#else
#include <cstdio>
#include <cstdlib>
#endif
TOML_ENABLE_WARNINGS;
#include "header_start.hpp"

TOML_ANON_NAMESPACE_START
{
	// zero for decimal
	TOML_CONST_GETTER
	TOML_INTERNAL_LINKAGE
	unsigned bits_per_digit(value_flags format) noexcept
	{
		static constexpr auto format_mask =
			value_flags::format_as_binary | value_flags::format_as_octal | value_flags::format_as_hexadecimal;

		switch (format & format_mask)
		{
			case value_flags::format_as_binary: return 1u;
			case value_flags::format_as_octal: return 3u;
			case value_flags::format_as_hexadecimal: return 4u;
			default: return 0u;
		}
	}

	// passes the digits to put, last to first
	template <typename Func>
	TOML_INTERNAL_LINKAGE
	void for_each_digit(unsigned long long magnitude, unsigned digit_bits, Func&& put) noexcept
	{
		if (digit_bits)
		{
			const auto mask = (1ull << digit_bits) - 1u;
			do
			{
				put("0123456789ABCDEF"[magnitude & mask]);
				magnitude >>= digit_bits;
			}
			while (magnitude);
			return;
		}

		for (; magnitude >= 10u; magnitude /= 10u)
			put(static_cast<char>('0' + (magnitude % 10u)));
		put(static_cast<char>('0' + magnitude));
	}

	template <typename T>
	TOML_INTERNAL_LINKAGE
	void print_wide_integer_to_stream(std::ostream & stream, T val, value_flags format, size_t min_digits)
	{
		auto magnitude = static_cast<unsigned long long>(val);
		if (val < T{})
			magnitude = 0u - magnitude;

		static constexpr size_t max_padding = 16;
		char buf[max_padding + (sizeof(T) * CHAR_BIT)];
		char* const last = buf + sizeof(buf);
		char* digits	 = last;
		for_each_digit(magnitude,
					   val > T{} ? bits_per_digit(format) : 0u,
					   [&](char digit) noexcept { *--digits = digit; });

		const auto len = static_cast<size_t>(last - digits);
		size_t padding = min_digits > len ? min_digits - len : 0u;
		if (val < T{})
			impl::print_to_stream(stream, '-');
		for (; padding > max_padding; padding--)
			impl::print_to_stream(stream, '0');
		std::memset(digits - padding, '0', padding);
		impl::print_to_stream(stream, digits - padding, len + padding);
	}

	template <typename T>
	TOML_INTERNAL_LINKAGE
	void print_integer_to_stream(std::ostream & stream, T val, value_flags format, size_t min_digits)
	{
		using wide_type = std::conditional_t<std::is_signed_v<T>, long long, unsigned long long>;
		print_wide_integer_to_stream(stream, static_cast<wide_type>(val), format, min_digits);
	}

	TOML_INTERNAL_LINKAGE
	char* write_decimal(char* out, uint_least32_t val, size_t min_digits) noexcept
	{
		char digits[10];
		size_t len = {};
		do
		{
			digits[len++] = static_cast<char>('0' + (val % 10u));
			val /= 10u;
		}
		while (val);
		for (; min_digits > len; min_digits--)
			*out++ = '0';
		while (len)
			*out++ = digits[--len];
		return out;
	}

	TOML_INTERNAL_LINKAGE
	char* write_date(char* out, toml::date val) noexcept
	{
		out	   = write_decimal(out, val.year, 4u);
		*out++ = '-';
		out	   = write_decimal(out, val.month, 2u);
		*out++ = '-';
		return write_decimal(out, val.day, 2u);
	}

	TOML_INTERNAL_LINKAGE
	char* write_time(char* out, toml::time val) noexcept
	{
		out	   = write_decimal(out, val.hour, 2u);
		*out++ = ':';
		out	   = write_decimal(out, val.minute, 2u);
		*out++ = ':';
		out	   = write_decimal(out, val.second, 2u);
		if (!val.nanosecond || val.nanosecond > 999999999u)
			return out;

		*out++		  = '.';
		auto ns		  = val.nanosecond;
		size_t digits = 9u;
		while (ns % 10u == 0u)
		{
			ns /= 10u;
			digits--;
		}
		return write_decimal(out, ns, digits);
	}

	TOML_INTERNAL_LINKAGE
	char* write_time_offset(char* out, toml::time_offset val) noexcept
	{
		if (!val.minutes)
		{
			*out++ = 'Z';
			return out;
		}

		auto mins = static_cast<int>(val.minutes);
		*out++	  = mins < 0 ? '-' : '+';
		if (mins < 0)
			mins = -mins;
		out	   = write_decimal(out, static_cast<uint_least32_t>(mins / 60), 2u);
		*out++ = ':';
		return write_decimal(out, static_cast<uint_least32_t>(mins % 60), 2u);
	}

	TOML_INTERNAL_LINKAGE
	char* write_date_time(char* out, const toml::date_time& val) noexcept
	{
		out	   = write_date(out, val.date);
		*out++ = 'T';
		out	   = write_time(out, val.time);
		if (val.offset)
			out = write_time_offset(out, *val.offset);
		return out;
	}

	struct float_digits
	{
		char digits[std::numeric_limits<double>::max_digits10];
		size_t count;
		int exponent;
	};

	// printf takes its decimal point from setlocale(), so non-digits are skipped
	TOML_INTERNAL_LINKAGE
	float_digits read_scientific(const char* text) noexcept
	{
		float_digits result{};
		bool in_exponent	   = {};
		bool negative_exponent = {};
		for (; *text; text++)
		{
			const char c = *text;
			if (c == 'e')
				in_exponent = true;
			else if (c == '-')
				negative_exponent = true;
			else if (c < '0' || c > '9')
				continue;
			else if (in_exponent)
				result.exponent = (result.exponent * 10) + (c - '0');
			else if (result.count < sizeof(result.digits))
				result.digits[result.count++] = c;
		}
		if (negative_exponent)
			result.exponent = -result.exponent;
		return result;
	}

	template <typename T>
	TOML_INTERNAL_LINKAGE
	auto float_bits(T val) noexcept
	{
		using bits_type = std::conditional_t<sizeof(T) == sizeof(uint32_t), uint32_t, uint64_t>;
		static_assert(sizeof(T) == sizeof(bits_type));

		bits_type bits = {};
		std::memcpy(&bits, &val, sizeof(T));
		return bits;
	}

	// signbit() gets broken by g++ -ffast-math
	template <typename T>
	TOML_INTERNAL_LINKAGE
	bool is_negative(T val) noexcept
	{
		return (float_bits(val) >> ((sizeof(T) * CHAR_BIT) - 1u)) != 0u;
	}

	// val is positive. with denormals-are-zero set, a subnormal compares equal to zero, and clang turns
	// a test for all bits zero into that comparison
	template <typename T>
	TOML_INTERNAL_LINKAGE
	bool is_subnormal(T val) noexcept
	{
		const auto bits = float_bits(val);
		return bits && bits < float_bits((std::numeric_limits<T>::min)());
	}

#if TOML_FLOAT_CHARCONV

	template <typename T>
	TOML_INTERNAL_LINKAGE
	float_digits rounded_digits(T val, int precision) noexcept
	{
		char buf[33];
		*std::to_chars(buf, buf + sizeof(buf) - 1, val, std::chars_format::scientific, precision).ptr = '\0';
		return read_scientific(buf);
	}

	template <typename T>
	TOML_INTERNAL_LINKAGE
	float_digits shortest_digits(T val) noexcept
	{
		char buf[33];
		*std::to_chars(buf, buf + sizeof(buf) - 1, val, std::chars_format::scientific).ptr = '\0';
		return read_scientific(buf);
	}

#else

	template <typename T>
	TOML_INTERNAL_LINKAGE
	float_digits rounded_digits(T val, int precision) noexcept
	{
		char buf[64];
		std::snprintf(buf, sizeof(buf), "%.*e", precision, static_cast<double>(val)); // NOLINT(*-pro-type-vararg)
		return read_scientific(buf);
	}

	template <typename T>
	TOML_INTERNAL_LINKAGE
	T read_back(const float_digits& val) noexcept
	{
		// strtod takes its decimal point from setlocale(), so the digits go in without one
		char text[32];
		std::memcpy(text, val.digits, val.count);
		char* out	  = text + val.count;
		*out++		  = 'e';
		auto exponent = val.exponent - static_cast<int>(val.count - 1u);
		if (exponent < 0)
		{
			*out++	 = '-';
			exponent = -exponent;
		}
		*write_decimal(out, static_cast<uint_least32_t>(exponent), 1u) = '\0';

		if constexpr (std::is_same_v<T, float>)
			return std::strtof(text, nullptr);
		else
			return std::strtod(text, nullptr);
	}

	template <typename T>
	TOML_INTERNAL_LINKAGE
	float_digits shortest_digits(T val) noexcept
	{
		using limits = std::numeric_limits<T>;

		for (int precision = val < (limits::min)() ? 0 : limits::digits10 - 1;; precision++)
		{
			auto result = rounded_digits(val, precision);
			if (precision + 1 >= limits::max_digits10)
				return result;

			const auto back = read_back<T>(result);
			if (float_bits(back) == float_bits(val))
				return result;

			// the gap below a power of two is half the one above it, so past digits10 the nearest candidate can
			// fall outside while the next one up reads back
			if (precision >= limits::digits10 && back < val)
			{
				size_t i = result.count;
				while (i && result.digits[i - 1u] == '9')
					result.digits[--i] = '0';
				if (i)
					result.digits[i - 1u]++;
				else
				{
					result.digits[0] = '1';
					result.exponent++;
				}
				if (float_bits(read_back<T>(result)) == float_bits(val))
					return result;
			}
		}
	}

#endif

	// floats print in fixed form inside this window, given here as values and as decimal exponents
	TOML_INTERNAL_LINKAGE
	constexpr double fixed_form_min = 1e-4;
	TOML_INTERNAL_LINKAGE
	constexpr double fixed_form_max = 1e16;
	TOML_INTERNAL_LINKAGE
	constexpr int fixed_form_min_exponent = -4;
	TOML_INTERNAL_LINKAGE
	constexpr int fixed_form_max_exponent = 16;

	// the significant digits of %g, which relaxed precision follows
	TOML_INTERNAL_LINKAGE
	constexpr int relaxed_digits = 6;

	TOML_INTERNAL_LINKAGE
	constexpr uint64_t short_decimal_scale = 100000000; // eight decimals

	// the value times short_decimal_scale, if its shortest text has at most eight decimals. zero for any other value,
	// and for some small ones that do
	TOML_CONST_GETTER
	TOML_INTERNAL_LINKAGE
	uint64_t short_decimal(double val) noexcept
	{
		static constexpr int mantissa_bits	 = 52;
		static constexpr int exponent_bias	 = 1023;
		static constexpr uint64_t hidden_bit = uint64_t{ 1 } << mantissa_bits;

		// below 1e7 this grid has 15 digits, so only one text on it can read back as the value
		static constexpr double min = 0.00390625; // 2^-8, so that shift is at most 60
		if (!(val >= min && val < 1e7))
			return {};

		// val is mantissa / 2^shift
		const auto bits		= float_bits(val);
		const auto mantissa = (bits & (hidden_bit - 1u)) | hidden_bit;
		const auto shift	= mantissa_bits + exponent_bias - static_cast<int>(bits >> mantissa_bits);

		// in integers, because floating-point arithmetic depends on the rounding mode and sets exception flags.
		// the product of mantissa and the scale is high * 2^low_bits + low
		static constexpr int low_bits	   = 26;
		static constexpr uint64_t low_mask = (uint64_t{ 1 } << low_bits) - 1u;
		const auto low_product			   = (mantissa & low_mask) * short_decimal_scale;
		const auto high					   = ((mantissa >> low_bits) * short_decimal_scale) + (low_product >> low_bits);
		const auto low					   = low_product & low_mask;

		const auto high_shift = shift - low_bits;
		const auto digits	  = high >> high_shift;
		const auto remainder  = ((high - (digits << high_shift)) << low_bits) + low;

		// a text reads back if it is nearer than half the gap between values. the gap is smaller below a power of two,
		// but the powers of two in this range have no remainder
		static constexpr auto half_gap = short_decimal_scale / 2u;
		if (remainder < half_gap)
			return digits;
		return (uint64_t{ 1 } << shift) - remainder < half_gap ? digits + 1u : 0u;
	}

	TOML_INTERNAL_LINKAGE
	char* write_short_decimal(char* out, uint64_t digits) noexcept
	{
		out	   = write_decimal(out, static_cast<uint_least32_t>(digits / short_decimal_scale), 1u);
		*out++ = '.';

		auto fraction	= static_cast<uint_least32_t>(digits % short_decimal_scale);
		size_t decimals = 8u;
		for (; decimals > 1u && fraction % 10u == 0u; fraction /= 10u)
			decimals--;
		return write_decimal(out, fraction, decimals);
	}

#if TOML_FLOAT_CHARCONV

	// val is positive and not zero
	TOML_INTERNAL_LINKAGE
	char* write_shortest_double(char* out, char* end, double val, bool point_before_exponent) noexcept
	{
		// the shortest text reads back, so comparing the value with the bounds matches comparing the text
		const bool fixed  = val >= fixed_form_min && val < fixed_form_max;
		char* const first = out;
		out = std::to_chars(first, end, val, fixed ? std::chars_format::fixed : std::chars_format::scientific).ptr;
		if (fixed)
		{
			if (!std::memchr(first, '.', static_cast<size_t>(out - first)))
			{
				*out++ = '.';
				*out++ = '0';
			}
			return out;
		}

		if (point_before_exponent && first[1] == 'e')
		{
			std::memmove(first + 3, first + 1, static_cast<size_t>(out - first - 1));
			first[1] = '.';
			first[2] = '0';
			out += 2;
		}
		return out;
	}

#endif

	TOML_INTERNAL_LINKAGE
	char* write_scientific(char* out, const float_digits& val, bool point_before_exponent) noexcept
	{
		*out++ = val.digits[0];
		if (val.count > 1u)
		{
			*out++ = '.';
			std::memcpy(out, val.digits + 1, val.count - 1u);
			out += val.count - 1u;
		}
		else if (point_before_exponent)
		{
			*out++ = '.';
			*out++ = '0';
		}
		*out++ = 'e';
		*out++ = val.exponent < 0 ? '-' : '+';
		return write_decimal(out, static_cast<uint_least32_t>(val.exponent < 0 ? -val.exponent : val.exponent), 2u);
	}

	TOML_INTERNAL_LINKAGE
	char* write_fixed(char* out, const float_digits& val) noexcept
	{
		if (val.exponent < 0)
		{
			*out++ = '0';
			*out++ = '.';
			for (int i = val.exponent + 1; i < 0; i++)
				*out++ = '0';
			std::memcpy(out, val.digits, val.count);
			return out + val.count;
		}

		const auto whole = static_cast<size_t>(val.exponent) + 1u;
		for (size_t i = 0; i < whole; i++)
			*out++ = i < val.count ? val.digits[i] : '0';
		*out++ = '.';
		if (whole >= val.count)
		{
			*out++ = '0';
			return out;
		}
		std::memcpy(out, val.digits + whole, val.count - whole);
		return out + (val.count - whole);
	}

	// val is positive and not zero
	template <typename T>
	TOML_INTERNAL_LINKAGE
	char* write_decimal_float(char* out, T val, bool relaxed_precision, bool point_before_exponent) noexcept
	{
		auto decimal = shortest_digits(val);
		if (relaxed_precision && decimal.count > static_cast<size_t>(relaxed_digits))
			decimal = rounded_digits(val, relaxed_digits - 1);
		while (decimal.count > 1u && decimal.digits[decimal.count - 1u] == '0')
			decimal.count--;

		if (decimal.exponent < fixed_form_min_exponent
			|| decimal.exponent >= (relaxed_precision ? relaxed_digits : fixed_form_max_exponent))
			return write_scientific(out, decimal, point_before_exponent);

		return write_fixed(out, decimal);
	}

	// python's repr() layout, or %g's when relaxed
	template <typename T, size_t N>
	TOML_INTERNAL_LINKAGE
	char* write_float(char (&buf)[N], T val, bool relaxed_precision, bool point_before_exponent) noexcept
	{
		static_assert(N >= 32u);

		char* out = buf;
		if (is_negative(val))
		{
			*out++ = '-';
			val	   = -val;
		}

		if constexpr (std::is_same_v<T, double>)
		{
			const auto digits = relaxed_precision ? 0u : short_decimal(val);
			if (digits)
				return write_short_decimal(out, digits);
		}

#if TOML_FLOAT_CHARCONV
		// libstdc++'s to_chars writes a subnormal as zero when denormals-are-zero is set
		if (val >= (std::numeric_limits<T>::min)())
		{
			// fixed form keeps integer digits the shortest text drops once the gap between values passes 2,
			// which happens below 1e16 for floats
			if constexpr (std::is_same_v<T, double>)
			{
				if (!relaxed_precision)
					return write_shortest_double(out, buf + N, val, point_before_exponent);
			}
			return write_decimal_float(out, val, relaxed_precision, point_before_exponent);
		}
#endif

		const bool zero = val < (std::numeric_limits<T>::min)() && !is_subnormal(val);
		if (zero)
		{
			*out++ = '0';
			*out++ = '.';
			*out++ = '0';
			return out;
		}

		[[maybe_unused]] const impl::default_fenv fenv;
		return write_decimal_float(out, val, relaxed_precision, point_before_exponent);
	}

	template <typename T>
	TOML_INTERNAL_LINKAGE
	void print_floating_point_to_stream(std::ostream & stream, T val, bool relaxed_precision)
	{
		switch (impl::fpclassify(static_cast<double>(val)))
		{
			case impl::fp_class::neg_inf: impl::print_to_stream(stream, "-inf"sv); break;

			case impl::fp_class::pos_inf: impl::print_to_stream(stream, "inf"sv); break;

			case impl::fp_class::nan: impl::print_to_stream(stream, "nan"sv); break;

			case impl::fp_class::ok:
			{
				char buf[32];
				const auto end = write_float(buf, val, relaxed_precision, false);
				impl::print_to_stream(stream, buf, static_cast<size_t>(end - buf));
			}
			break;

			default: TOML_UNREACHABLE;
		}
	}
}
TOML_ANON_NAMESPACE_END;

TOML_IMPL_NAMESPACE_START
{
	TOML_EXTERNAL_LINKAGE
	TOML_ATTR(nonnull)
	void TOML_CALLCONV print_to_stream(std::ostream & stream, const char* val, size_t len)
	{
		stream.write(val, static_cast<std::streamsize>(len));
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, std::string_view val)
	{
		stream.write(val.data(), static_cast<std::streamsize>(val.length()));
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, const std::string& val)
	{
		stream.write(val.data(), static_cast<std::streamsize>(val.length()));
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, char val)
	{
		stream.put(val);
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, signed char val, value_flags format, size_t min_digits)
	{
		TOML_ANON_NAMESPACE::print_integer_to_stream(stream, val, format, min_digits);
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, signed short val, value_flags format, size_t min_digits)
	{
		TOML_ANON_NAMESPACE::print_integer_to_stream(stream, val, format, min_digits);
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, signed int val, value_flags format, size_t min_digits)
	{
		TOML_ANON_NAMESPACE::print_integer_to_stream(stream, val, format, min_digits);
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, signed long val, value_flags format, size_t min_digits)
	{
		TOML_ANON_NAMESPACE::print_integer_to_stream(stream, val, format, min_digits);
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream,
									   signed long long val,
									   value_flags format,
									   size_t min_digits)
	{
		TOML_ANON_NAMESPACE::print_integer_to_stream(stream, val, format, min_digits);
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, unsigned char val, value_flags format, size_t min_digits)
	{
		TOML_ANON_NAMESPACE::print_integer_to_stream(stream, val, format, min_digits);
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, unsigned short val, value_flags format, size_t min_digits)
	{
		TOML_ANON_NAMESPACE::print_integer_to_stream(stream, val, format, min_digits);
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, unsigned int val, value_flags format, size_t min_digits)
	{
		TOML_ANON_NAMESPACE::print_integer_to_stream(stream, val, format, min_digits);
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, unsigned long val, value_flags format, size_t min_digits)
	{
		TOML_ANON_NAMESPACE::print_integer_to_stream(stream, val, format, min_digits);
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream,
									   unsigned long long val,
									   value_flags format,
									   size_t min_digits)
	{
		TOML_ANON_NAMESPACE::print_integer_to_stream(stream, val, format, min_digits);
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, float val, value_flags, bool relaxed_precision)
	{
		TOML_ANON_NAMESPACE::print_floating_point_to_stream(stream, val, relaxed_precision);
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, double val, value_flags, bool relaxed_precision)
	{
		TOML_ANON_NAMESPACE::print_floating_point_to_stream(stream, val, relaxed_precision);
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, bool val)
	{
		print_to_stream(stream, val ? "true"sv : "false"sv);
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, const toml::date& val)
	{
		char buf[64];
		print_to_stream(stream, buf, static_cast<size_t>(TOML_ANON_NAMESPACE::write_date(buf, val) - buf));
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, const toml::time& val)
	{
		char buf[64];
		print_to_stream(stream, buf, static_cast<size_t>(TOML_ANON_NAMESPACE::write_time(buf, val) - buf));
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, const toml::time_offset& val)
	{
		char buf[64];
		print_to_stream(stream, buf, static_cast<size_t>(TOML_ANON_NAMESPACE::write_time_offset(buf, val) - buf));
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, const toml::date_time& val)
	{
		char buf[64];
		print_to_stream(stream, buf, static_cast<size_t>(TOML_ANON_NAMESPACE::write_date_time(buf, val) - buf));
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, const source_position& val)
	{
		print_to_stream(stream, "line "sv);
		print_to_stream(stream, val.line);
		print_to_stream(stream, ", column "sv);
		print_to_stream(stream, val.column);
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, const source_region& val)
	{
		print_to_stream(stream, val.begin);
		if (val.begin != val.end)
		{
			print_to_stream(stream, " to "sv);
			print_to_stream(stream, val.end);
		}
		if (val.path)
		{
			print_to_stream(stream, " of '"sv);
			print_to_stream(stream, *val.path);
			print_to_stream(stream, '\'');
		}
	}

#if TOML_ENABLE_FORMATTERS

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, const array& arr)
	{
		stream << toml_formatter{ arr };
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, const table& tbl)
	{
		stream << toml_formatter{ tbl };
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, const value<std::string>& val)
	{
		stream << toml_formatter{ val };
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, const value<int64_t>& val)
	{
		stream << toml_formatter{ val };
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, const value<double>& val)
	{
		stream << toml_formatter{ val };
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, const value<bool>& val)
	{
		stream << toml_formatter{ val };
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, const value<date>& val)
	{
		stream << toml_formatter{ val };
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, const value<time>& val)
	{
		stream << toml_formatter{ val };
	}

	TOML_EXTERNAL_LINKAGE
	void TOML_CALLCONV print_to_stream(std::ostream & stream, const value<date_time>& val)
	{
		stream << toml_formatter{ val };
	}

#endif
}
TOML_IMPL_NAMESPACE_END;

#include "header_end.hpp"
