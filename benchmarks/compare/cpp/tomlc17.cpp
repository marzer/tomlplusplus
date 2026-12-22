// This file is a part of toml++ and is subject to the the terms of the MIT license.
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
// See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT

#include "harness.hpp"
#include <stdexcept>
#include <tomlc17.h>

namespace
{
	class document
	{
		toml_result_t result_;

	  public:
		explicit document(const std::string& text) //
			: result_{ toml_parse(text.c_str(), static_cast<int>(text.size())) }
		{
			if (result_.ok)
				return;
			const std::string message = result_.errmsg;
			toml_free(result_);
			throw std::runtime_error{ message };
		}

		document(const document&)			 = delete;
		document& operator=(const document&) = delete;

		~document() noexcept
		{
			toml_free(result_);
		}

		int size() const noexcept
		{
			return result_.toptab.u.tab.size;
		}
	};
}

int main(int argc, char** argv)
{
	return run_benchmark(
		argc,
		argv,
		[](const std::string& text) { return document{ text }; },
		[](const document&) -> std::string { throw std::logic_error{ "tomlc17 has no formatter" }; });
}
