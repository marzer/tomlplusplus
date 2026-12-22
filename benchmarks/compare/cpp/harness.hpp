// This file is a part of toml++ and is subject to the the terms of the MIT license.
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
// See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT

#pragma once

#include <chrono>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

template <typename Func>
std::vector<double> time_runs(double limit, Func&& func)
{
	using clock	  = std::chrono::steady_clock;
	using seconds = std::chrono::duration<double>;

	std::vector<double> samples;
	const auto start = clock::now();
	do
	{
		const auto before = clock::now();
		static_cast<void>(func());
		samples.push_back(seconds{ clock::now() - before }.count());
	}
	while (seconds{ clock::now() - start }.count() < limit);
	return samples;
}

template <typename Parse, typename Format>
int run_benchmark(int argc, char** argv, Parse&& parse, Format&& format)
{
	if (argc != 4)
	{
		std::cerr << "usage: " << argv[0] << " parse|format <document> <seconds>\n";
		return 1;
	}

	try
	{
		std::ostringstream buffer;
		buffer << std::ifstream{ argv[2], std::ios::binary }.rdbuf();
		const auto text		= buffer.str();
		const auto limit	= std::strtod(argv[3], nullptr);
		const auto document = parse(text);

		const auto samples = std::string_view{ argv[1] } == "format"
							   ? time_runs(limit, [&] { return format(document); })
							   : time_runs(limit, [&] { return parse(text); });

		std::cout << document.size() << "\n";
		for (auto sample : samples)
			std::cout << sample << "\n";
		return 0;
	}
	catch (const std::exception& err)
	{
		std::cerr << err.what() << "\n";
		return 1;
	}
}
