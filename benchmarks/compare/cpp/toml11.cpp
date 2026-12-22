// This file is a part of toml++ and is subject to the the terms of the MIT license.
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
// See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT

#include "harness.hpp"
#include <toml.hpp>

int main(int argc, char** argv)
{
	return run_benchmark(
		argc,
		argv,
		[](const std::string& text)
		{
			// parse_str is slower, because toml11 often copies the name it gives the source
			std::istringstream stream{ text };
			return toml::parse(stream);
		},
		[](const toml::value& document) { return toml::format(document); });
}
