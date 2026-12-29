// This file is a part of toml++ and is subject to the the terms of the MIT license.
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
// See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT

#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace custom
{
	template <typename T>
	class optional
	{
		std::optional<T> value_;

	  public:
		constexpr optional() noexcept = default;

		template <
			typename U,
			std::enable_if_t<!std::is_same_v<std::decay_t<U>, optional> && std::is_constructible_v<T, U>, int> = 0>
		constexpr optional(U&& value) : value_{ std::forward<U>(value) }
		{}

		template <typename... Args>
		T& emplace(Args&&... args)
		{
			return value_.emplace(std::forward<Args>(args)...);
		}

		constexpr bool has_value() const noexcept
		{
			return value_.has_value();
		}

		constexpr explicit operator bool() const noexcept
		{
			return value_.has_value();
		}

		constexpr const T& operator*() const& noexcept
		{
			return *value_;
		}

		constexpr T&& operator*() && noexcept
		{
			return *std::move(value_);
		}

		constexpr const T* operator->() const noexcept
		{
			return &*value_;
		}

		friend constexpr bool operator==(const optional& lhs, const optional& rhs)
		{
			return lhs.value_ == rhs.value_;
		}

		friend constexpr bool operator<(const optional& lhs, const optional& rhs)
		{
			return lhs.value_ < rhs.value_;
		}

		friend constexpr bool operator<=(const optional& lhs, const optional& rhs)
		{
			return lhs.value_ <= rhs.value_;
		}
	};
}

// apart from optional, because msvc in permissive mode finds its friend operators for these too
namespace custom_numbers
{
	class int24
	{
		int32_t value_ = {};

	  public:
		constexpr int24() noexcept = default;

		explicit constexpr int24(int64_t value) noexcept : value_{ static_cast<int32_t>(value) }
		{}

		constexpr operator int32_t() const noexcept
		{
			return value_;
		}
	};

	class half
	{
		float value_ = {};

	  public:
		constexpr half() noexcept = default;

		template <typename T, std::enable_if_t<std::is_arithmetic_v<T>, int> = 0>
		explicit constexpr half(T value) noexcept : value_{ static_cast<float>(value) }
		{}

		constexpr operator float() const noexcept
		{
			return value_;
		}
	};
}

template <>
class std::numeric_limits<custom_numbers::int24>
{
  public:
	static constexpr custom_numbers::int24 min() noexcept
	{
		return custom_numbers::int24{ -8388608 };
	}

	static constexpr custom_numbers::int24 max() noexcept
	{
		return custom_numbers::int24{ 8388607 };
	}
};

template <>
class std::numeric_limits<custom_numbers::half>
{
  public:
	static constexpr int digits	  = 11;
	static constexpr int digits10 = 3;

	static constexpr custom_numbers::half lowest() noexcept
	{
		return custom_numbers::half{ -65504.0 };
	}

	static constexpr custom_numbers::half max() noexcept
	{
		return custom_numbers::half{ 65504.0 };
	}
};

// after the standard headers, since libstdc++ undefines these
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
static_assert(min(1, 2) == 1);
static_assert(max(1, 2) == 2);

#define TOML_ENABLE_FORMATTERS 0
#define TOML_OPTIONAL_TYPE	   ::custom::optional
#define TOML_SMALL_INT_TYPE	   ::custom_numbers::int24
#define TOML_SMALL_FLOAT_TYPE  ::custom_numbers::half
#include <toml++/toml.hpp>

static_assert(min(1, 2) == 1);
static_assert(max(1, 2) == 2);

static_assert(std::is_same_v<decltype(std::declval<toml::node>().value<int>()), custom::optional<int>>);
static_assert(std::is_same_v<decltype(std::declval<toml::node>().value_exact<double>()), custom::optional<double>>);
static_assert(std::is_same_v<decltype(toml::date_time::offset), custom::optional<toml::time_offset>>);

namespace
{
	int failures = {};

	void check(bool condition, std::string_view description)
	{
		if (condition)
			return;
		std::cerr << "failed: " << description << "\n";
		failures++;
	}

	std::string parse_failure(std::string_view doc)
	{
		std::ostringstream text;
#if TOML_EXCEPTIONS
		try
		{
			(void)toml::parse(doc);
		}
		catch (const toml::parse_error& err)
		{
			text << err;
		}
#else
		if (const auto result = toml::parse(doc); !result)
			text << result.error();
#endif
		return text.str();
	}
}

int main()
{
	const toml::parse_result tbl = toml::parse("ints = [ 8388607, 8388608, -8388608, -8388609 ]\n"
											   "floats = [ 1.5, 65504.0, 65505.0, -65505.0 ]\n"
											   "local = 1979-05-27T07:32:00\n"
											   "offset = 1979-05-27T07:32:00Z\n");

	const auto ints = tbl["ints"];
	check(ints[0].value<custom_numbers::int24>() == custom_numbers::int24{ 8388607 }, "reading the highest int24");
	check(!ints[1].value<custom_numbers::int24>(), "reading an integer above the range of int24");
	check(ints[2].value<custom_numbers::int24>() == custom_numbers::int24{ -8388608 }, "reading the lowest int24");
	check(!ints[3].value<custom_numbers::int24>(), "reading an integer below the range of int24");
	check(ints[1].value_or(custom_numbers::int24{ 7 }) == custom_numbers::int24{ 7 },
		  "falling back to a default int24");

	const auto floats = tbl["floats"];
	check(floats[0].value<custom_numbers::half>() == custom_numbers::half{ 1.5 }, "reading a half");
	check(floats[1].value<custom_numbers::half>() == custom_numbers::half{ 65504.0 }, "reading the highest half");
	check(!floats[2].value<custom_numbers::half>(), "reading a float above the range of half");
	check(!floats[3].value<custom_numbers::half>(), "reading a float below the range of half");

	const auto arr = toml::array{ custom_numbers::int24{ -5 }, custom_numbers::half{ 0.25 } };
	check(arr[0].value_exact<int64_t>() == int64_t{ -5 }, "storing an int24 as an integer");
	check(arr[1].value_exact<double>() == 0.25, "storing a half as a float");

	check(!tbl["local"].value<toml::date_time>()->offset, "reading a local date-time");
	check(tbl["offset"].value<toml::date_time>()->offset == toml::time_offset{}, "reading an offset date-time");

	check(parse_failure("a = 0b2")
			  == "Error while parsing binary integer: expected binary digit, saw '2'\n"
				 "\t(error occurred at line 1, column 7)",
		  "printing a parse error");

	return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
