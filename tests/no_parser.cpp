// This file is a part of toml++ and is subject to the the terms of the MIT license.
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
// See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT

#define TOML_ENABLE_PARSER 0
#include <toml++/toml.hpp>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string_view>
#include <utility>

namespace
{
	int failures = {};

	template <typename T>
	void expect(T&& printable, std::string_view expected)
	{
		std::ostringstream text;
		text << std::forward<T>(printable);
		if (text.str() == expected)
			return;
		std::cerr << "expected:\n" << expected << "\n\nactual:\n" << text.str() << "\n\n";
		failures++;
	}
}

int main()
{
	const auto tbl = toml::table{ { "a", toml::array{ 1, 2.5, "three" } },
								  { "b", toml::table{ { "c", true }, { "d", toml::date{ 1979, 5, 27 } } } } };

	expect(tbl,
		   "a = [ 1, 2.5, 'three' ]\n"
		   "\n"
		   "[b]\n"
		   "c = true\n"
		   "d = 1979-05-27");

	expect(toml::json_formatter{ tbl },
		   "{\n"
		   "    \"a\" : [\n"
		   "        1,\n"
		   "        2.5,\n"
		   "        \"three\"\n"
		   "    ],\n"
		   "    \"b\" : {\n"
		   "        \"c\" : true,\n"
		   "        \"d\" : \"1979-05-27\"\n"
		   "    }\n"
		   "}");

	expect(toml::yaml_formatter{ tbl },
		   "a: \n"
		   "  - 1\n"
		   "  - 2.5\n"
		   "  - three\n"
		   "b: \n"
		   "  c: true\n"
		   "  d: '1979-05-27'");

	expect(tbl["b"]["d"], "1979-05-27");
	expect(tbl.at_path("a[2]"), "'three'");
	expect(toml::path{ "b.c" }, "b.c");

	return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
