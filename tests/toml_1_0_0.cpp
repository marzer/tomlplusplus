// This file is a part of toml++ and is subject to the the terms of the MIT license.
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
// See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT

#define TOML_LANG_MINOR 0
#include <toml++/toml.hpp>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

// doesn't compile if a header above includes <cxxabi.h>, which declares an alias with this name
namespace abi
{
}

namespace
{
	std::string describe(const toml::parse_error& err)
	{
		return std::to_string(err.source().begin.line) + ":" + std::to_string(err.source().begin.column) + ": "
			 + std::string{ err.description() };
	}

	std::string parse(std::string_view doc)
	{
#if TOML_EXCEPTIONS
		try
		{
			(void)toml::parse(doc);
			return "parsed";
		}
		catch (const toml::parse_error& err)
		{
			return describe(err);
		}
#else
		const auto result = toml::parse(doc);
		return result ? "parsed" : describe(result.error());
#endif
	}
}

int main()
{
	int failures	  = {};
	const auto expect = [&](std::string_view doc, std::string_view expected)
	{
		const auto actual = parse(doc);
		if (actual == expected)
			return;
		std::cerr << doc << "\nexpected: " << expected << "\n  actual: " << actual << "\n\n";
		failures++;
	};

	expect(R"(s = "\e")", R"(1:7: Error while parsing string: unknown escape sequence '\e')");
	expect(R"(s = "\x41")", R"(1:7: Error while parsing string: unknown escape sequence '\x')");

	expect("t = 14:15", "1:10: Error while parsing time: encountered end-of-file");
	expect("t = 14:15\n", R"(1:10: Error while parsing time: expected ':', saw '\n')");
	expect("dt = 2010-02-03 14:15", "1:22: Error while parsing time: encountered end-of-file");
	expect("dt = 2010-02-03T14:15Z", "1:22: Error while parsing time: expected ':', saw 'Z'");

	expect("tbl = {\n}", R"(1:8: Error while parsing inline table: expected key or closing '}', saw '\n')");
	expect("tbl = { a = 1,\nb = 2 }",
		   R"(1:15: Error while parsing inline table: expected key or closing '}', saw '\n')");
	expect("tbl = { a = 1 # comment\n}",
		   "1:15: Error while parsing inline table: expected comma or closing '}', saw '#'");
	expect("tbl = { a = 1, }",
		   "1:16: Error while parsing inline table: expected key-value pair, saw closing '}' (dangling comma)");

	expect(R"(s = "\u001B\U00000041")", "parsed");
	expect("t = 14:15:00\ndt = 2010-02-03 14:15:00Z\n", "parsed");
	expect("tbl = {}\n", "parsed");
	expect("tbl = { a = [\n1,\n], b = \"\"\"\nc\"\"\" }\n", "parsed");

	auto printed = toml::table{ { "s", "\x1B" }, { "t", toml::time{ 14, 15 } }, { "tbl", toml::table{ { "a", 1 } } } };
	printed["tbl"].as_table()->is_inline(true);
	std::ostringstream text;
	text << printed;
	expect(text.str(), "parsed");

	return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
