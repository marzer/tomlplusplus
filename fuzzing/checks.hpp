// SPDX-License-Identifier: MIT
//
// Parsing and comparison helpers shared by the fuzz harnesses

#pragma once

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

#include <toml++/toml.hpp>

namespace fuzz
{
	using namespace std::string_view_literals;

	struct outcome
	{
		toml::table table;
		std::optional<toml::parse_error> error;
	};

	template <typename ParseCall>
	outcome outcome_of(ParseCall&& call)
	{
#if TOML_EXCEPTIONS
		try
		{
			return { call(), {} };
		}
		catch (const toml::parse_error& err)
		{
			return { {}, err };
		}
#else
		auto result = call();
		if (!result)
			return { {}, std::move(result).error() };
		return { std::move(result).table(), {} };
#endif
	}

	template <typename... Args>
	outcome parse(Args&&... args)
	{
		return outcome_of([&]() { return toml::parse(static_cast<Args&&>(args)...); });
	}

	inline std::string describe(const outcome& result)
	{
		if (!result.error)
			return "no error";
		const auto& where = result.error->source();
		return std::to_string(where.begin.line) + ":" + std::to_string(where.begin.column) + " to "
			 + std::to_string(where.end.line) + ":" + std::to_string(where.end.column) + ": "
			 + std::string{ result.error->description() };
	}

	inline bool same_position(const toml::source_region& lhs, const toml::source_region& rhs)
	{
		return lhs.begin == rhs.begin && lhs.end == rhs.end;
	}

	inline bool same(const toml::node& lhs, const toml::node& rhs, bool exact)
	{
		if (lhs.type() != rhs.type())
			return false;
		if (exact && !same_position(lhs.source(), rhs.source()))
			return false;

		if (const auto* tbl = lhs.as_table())
		{
			const auto& other = *rhs.as_table();
			if (tbl->size() != other.size() || (exact && tbl->is_inline() != other.is_inline()))
				return false;
			auto counterpart = other.begin();
			for (auto&& [key, value] : *tbl)
			{
				if (key != counterpart->first || !same(value, counterpart->second, exact))
					return false;
				if (exact && !same_position(key.source(), counterpart->first.source()))
					return false;
				++counterpart;
			}
			return true;
		}

		if (const auto* arr = lhs.as_array())
		{
			const auto& other = *rhs.as_array();
			if (arr->size() != other.size())
				return false;
			for (std::size_t i = 0; i < arr->size(); i++)
			{
				if (!same((*arr)[i], other[i], exact))
					return false;
			}
			return true;
		}

		if (const auto* number = lhs.as_floating_point())
		{
			const double a = number->get();
			const double b = rhs.as_floating_point()->get();
			return std::isnan(a) ? std::isnan(b) : (a == b && std::signbit(a) == std::signbit(b));
		}

		return toml::impl::node_deep_equality(&lhs, &rhs);
	}

	[[noreturn]] inline void fail(std::string_view what, std::string_view input, std::string_view detail)
	{
		for (const auto text : { what, "\ninput:\n"sv, input, "\ndetail:\n"sv, detail, "\n"sv })
		{
			if (!text.empty())
				std::fwrite(text.data(), 1, text.size(), stderr);
		}
		std::abort();
	}

	// each check is its own function so that a fuzzing service reports their failures separately

	[[gnu::noinline]] inline void check_same(std::string_view what,
											 std::string_view doc,
											 const outcome& expected,
											 const outcome& actual)
	{
		const auto expected_error = describe(expected);
		const auto actual_error	  = describe(actual);
		if (expected_error != actual_error)
			fail(what, doc, "different errors\n" + expected_error + "\n" + actual_error);
		if (!same(expected.table, actual.table, true))
			fail(what, doc, "different tables"sv);
	}

	[[gnu::noinline]] inline void check_round_trip(std::string_view input, const toml::table& tbl)
	{
		for (const auto flags :
			 { toml::toml_formatter::default_flags,
			   toml::format_flags::none,
			   toml::format_flags::allow_literal_strings | toml::format_flags::allow_multi_line_strings
				   | toml::format_flags::allow_real_tabs_in_strings | toml::format_flags::allow_unicode_strings,
			   toml::toml_formatter::default_flags | toml::format_flags::terse_key_value_pairs
				   | toml::format_flags::force_multi_line_arrays })
		{
			std::ostringstream stream;
			stream << toml::toml_formatter{ tbl, flags };
			const auto printed	= stream.str();
			const auto reparsed = parse(std::string_view{ printed });
			if (reparsed.error)
				fail("printed TOML does not parse"sv, input, printed + "\n" + describe(reparsed));
			if (!same(tbl, reparsed.table, false))
				fail("printed TOML parses to a different table"sv, input, printed);
		}
	}
}
