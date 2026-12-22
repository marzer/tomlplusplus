// This file is a part of toml++ and is subject to the the terms of the MIT license.
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
// See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT

#include "../../documents.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>

namespace
{
	struct generated_document
	{
		const char* name;
		std::string (*generate)(size_t, generate::maximums);
	};

	struct document_group
	{
		const char* name;
		size_t size; // of each document, in bytes
	};

	constexpr generated_document generated_documents[] = {
		{ "mixed.toml", generate::mixed },	   { "strings.toml", generate::strings },
		{ "numbers.toml", generate::numbers }, { "unicode.toml", generate::unicode },
		{ "nested.toml", generate::nested },   { "tables.toml", generate::tables }
	};
	constexpr document_group groups[] = { { "small", 20000 }, { "large", 1000000 } };

	// some libraries reject deeper nesting, or write a large exponent as hundreds of zeros
	constexpr generate::maximums max = { 15, 20 };
}

int main(int argc, char** argv)
{
	if (argc != 2)
	{
		std::cerr << "usage: " << argv[0] << " <directory>\n";
		return 1;
	}

	for (const auto& group : groups)
	{
		const auto directory = std::filesystem::path{ argv[1] } / group.name;
		std::filesystem::create_directories(directory);
		for (const auto& document : generated_documents)
		{
			const auto path = directory / document.name;
			std::ofstream file{ path, std::ios::binary };
			file << document.generate(group.size, max);
			file.close();
			if (file.fail())
			{
				std::cerr << "could not write " << path << "\n";
				return 1;
			}
		}
	}
	return 0;
}
