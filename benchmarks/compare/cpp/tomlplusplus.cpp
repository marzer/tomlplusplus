// This file is a part of toml++ and is subject to the the terms of the MIT license.
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
// See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT

#include "harness.hpp"
#include <toml++/toml.h> // toml.hpp doesn't exist before v3.3.0

int main(int argc, char** argv)
{
	return run_benchmark(
		argc,
		argv,
		[](const std::string& text) { return toml::parse(std::string_view{ text }); },
		[](const toml::table& document)
		{
			std::ostringstream out;
			out << document;
			return out.str();
		});
}
