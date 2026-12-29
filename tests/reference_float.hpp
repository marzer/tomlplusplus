// This file is a part of toml++ and is subject to the the terms of the MIT license.
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
// See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT
#pragma once

#include <charconv>
#include <cmath>
#include <cstddef>
#include <string>
#include <tuple>
#include <utility>

// the text a float should print as; it needs a standard library with floating-point std::to_chars
template <typename T>
std::string reference_float(T val, bool relaxed)
{
	std::string text = std::signbit(val) ? "-" : "";
	val				 = std::abs(val);
	if (val == T{})
		return text + "0.0";

	const auto scientific = [&](auto... precision)
	{
		char buf[64];
		const auto str = std::string{ buf, std::to_chars(buf, buf + sizeof(buf), val, precision...).ptr };
		const auto e   = str.find('e');
		return std::pair{ str.substr(0, 1) + (e > 1u ? str.substr(2u, e - 2u) : std::string{}),
						  std::stoi(str.substr(e + 1u)) };
	};

	auto [digits, exponent] = scientific(std::chars_format::scientific);
	if (relaxed && digits.length() > 6u)
		std::tie(digits, exponent) = scientific(std::chars_format::scientific, 5);
	while (digits.length() > 1u && digits.back() == '0')
		digits.pop_back();

	if (exponent < -4 || exponent >= (relaxed ? 6 : 16))
	{
		text += digits.substr(0, 1);
		if (digits.length() > 1u)
			text += "." + digits.substr(1);
		const auto magnitude = std::to_string(exponent < 0 ? -exponent : exponent);
		return text + (exponent < 0 ? "e-" : "e+") + (magnitude.length() < 2u ? "0" : "") + magnitude;
	}
	if (exponent < 0)
		return text + "0." + std::string(static_cast<std::size_t>(-exponent - 1), '0') + digits;

	const auto whole = static_cast<std::size_t>(exponent) + 1u;
	if (digits.length() <= whole)
		return text + digits + std::string(whole - digits.length(), '0') + ".0";
	return text + digits.substr(0, whole) + "." + digits.substr(whole);
}
