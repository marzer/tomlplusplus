// This file is a part of toml++ and is subject to the the terms of the MIT license.
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
// See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT

#include "../documents.hpp"
#include <toml++/toml.hpp>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <new>
#include <optional>
#include <sstream>
#include <streambuf>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

using namespace std::string_view_literals;

namespace
{
	// a dll's allocations don't go through this program's operator new
#if defined(_WIN32) && defined(TOML_SHARED_LIB)
	constexpr bool counts_allocations = false;
#else
	constexpr bool counts_allocations = true;
#endif

	size_t& allocation_count() noexcept
	{
		static size_t count = {};
		return count;
	}
}

void* operator new(size_t size)
{
	allocation_count()++;
	if (void* ptr = std::malloc(size ? size : 1u)) // NOLINT(cppcoreguidelines-no-malloc)
		return ptr;
#if TOML_EXCEPTIONS
	throw std::bad_alloc{};
#else
	std::abort();
#endif
}

void operator delete(void* ptr) noexcept
{
	std::free(ptr); // NOLINT(cppcoreguidelines-no-malloc)
}

void operator delete(void* ptr, size_t) noexcept
{
	std::free(ptr); // NOLINT(cppcoreguidelines-no-malloc)
}

namespace
{
	struct document
	{
		std::string_view name;
		std::string_view text;
	};

	class string_buffer : public std::streambuf
	{
	  public:
		explicit string_buffer(std::string& text) noexcept
		{
			setg(text.data(), text.data(), text.data() + text.size());
		}
	};

	std::string read_file(const char* path)
	{
		const std::ifstream file{ path, std::ios::binary };
		if (!file)
			return {};
		std::ostringstream text;
		text << file.rdbuf();
		return text.str();
	}

	bool write_file(const std::filesystem::path& path, std::string_view text)
	{
		std::ofstream file{ path, std::ios::binary };
		file.write(text.data(), static_cast<std::streamsize>(text.size()));
		file.close();
		return !file.fail();
	}

	template <typename Parse>
	std::optional<toml::table> parse_table(std::string_view name, Parse&& parse)
	{
#if TOML_EXCEPTIONS
		try
		{
			return parse();
		}
		catch (const toml::parse_error& err)
		{
			std::cerr << name << ": " << err << "\n";
			return {};
		}
#else
		auto result = parse();
		if (result)
			return std::move(result).table();
		std::cerr << name << ": " << result.error() << "\n";
		return {};
#endif
	}

	template <typename Func>
	double best_seconds(Func&& func)
	{
		using clock = std::chrono::steady_clock;

		size_t runs = 1;
		for (;; runs *= 2u)
		{
			const auto start = clock::now();
			for (size_t i = 0; i < runs; i++)
				static_cast<void>(func());
			if (std::chrono::duration<double>(clock::now() - start).count() >= 0.1)
				break;
		}

		auto best = std::numeric_limits<double>::infinity();
		for (int i = 0; i < 5; i++)
		{
			const auto start = clock::now();
			for (size_t r = 0; r < runs; r++)
				static_cast<void>(func());
			best =
				std::min(best, std::chrono::duration<double>(clock::now() - start).count() / static_cast<double>(runs));
		}
		return best;
	}

	void report(std::string_view name, size_t bytes, double seconds, std::optional<size_t> allocations = {})
	{
		const auto megabytes = static_cast<double>(bytes) / 1e6;
		std::cout << std::left << std::setw(24) << name << std::right << std::fixed << std::setprecision(2)
				  << std::setw(9) << megabytes << " MB" << std::setprecision(1) << std::setw(10) << megabytes / seconds
				  << " MB/s";
		if (allocations)
			std::cout << std::setw(10) << *allocations << " allocations";
		std::cout << "\n" << std::flush;
	}

	template <typename Parse>
	bool time_parse(std::string_view name, size_t bytes, Parse&& parse)
	{
		const auto before = allocation_count();
		if (!parse_table(name, parse))
			return false;
		const auto allocations = allocation_count() - before;
		report(name,
			   bytes,
			   best_seconds(parse),
			   counts_allocations ? std::optional<size_t>{ allocations } : std::nullopt);
		return true;
	}

	void print_configuration()
	{
		std::cout << "toml++ " << TOML_LIB_MAJOR << '.' << TOML_LIB_MINOR << '.' << TOML_LIB_PATCH;
#if TOML_HEADER_ONLY
		std::cout << ", header-only";
#else
		std::cout << ", compiled library";
#endif
#if TOML_EXCEPTIONS
		std::cout << ", exceptions";
#else
		std::cout << ", no exceptions";
#endif
#if TOML_ENABLE_UNRELEASED_FEATURES
		std::cout << ", unreleased features";
#endif
#if defined(__clang__)
		std::cout << ", clang " << __clang_major__ << '.' << __clang_minor__ << '.' << __clang_patchlevel__;
#elif defined(__GNUC__)
		std::cout << ", gcc " << __GNUC__ << '.' << __GNUC_MINOR__ << '.' << __GNUC_PATCHLEVEL__;
#elif defined(_MSC_FULL_VER)
		std::cout << ", msvc " << _MSC_FULL_VER;
#endif
		std::cout << ", __cplusplus " << __cplusplus;
#ifndef NDEBUG
		std::cout << ", assertions on";
#endif
		std::cout << "\n\n";
	}
}

int main(int argc, char** argv)
{
	std::vector<std::string_view> filters;
	for (int i = 1; i < argc; i++)
		filters.emplace_back(argv[i]);
	const auto selected = [&](std::string_view name) noexcept
	{
		if (filters.empty())
			return true;
		for (auto filter : filters)
			if (name.find(filter) != std::string_view::npos)
				return true;
		return false;
	};

	print_configuration();

	const auto bundled = read_file(TOMLPLUSPLUS_BENCHMARK_DATA);
	const auto mixed   = generate::mixed(8000000u);
	const auto strings = generate::strings(4000000u);
	const auto numbers = generate::numbers(4000000u);
	const auto unicode = generate::unicode(4000000u);
	const auto nested  = generate::nested(2000000u);
	const auto tables  = generate::tables(4000000u);

	const document documents[] = { { "parse/bundled"sv, bundled }, { "parse/mixed"sv, mixed },
								   { "parse/strings"sv, strings }, { "parse/numbers"sv, numbers },
								   { "parse/unicode"sv, unicode }, { "parse/nested"sv, nested },
								   { "parse/tables"sv, tables } };

	for (const auto& doc : documents)
	{
		if (doc.text.empty() || !selected(doc.name))
			continue;
		if (!time_parse(doc.name, doc.text.size(), [&] { return toml::parse(doc.text); }))
			return 1;
	}

	if (selected("parse_stream/mixed"sv))
	{
		auto text		 = mixed;
		const auto parse = [&]
		{
			string_buffer buffer{ text };
			std::istream stream{ &buffer };
			return toml::parse(stream);
		};
		if (!time_parse("parse_stream/mixed"sv, text.size(), parse))
			return 1;
	}

	if (!bundled.empty() && selected("parse_file/bundled"sv))
	{
		if (!time_parse("parse_file/bundled"sv,
						bundled.size(),
						[] { return toml::parse_file(TOMLPLUSPLUS_BENCHMARK_DATA); }))
			return 1;
	}

	if (selected("parse_file/mixed"sv))
	{
		std::error_code ec;
		const auto path = std::filesystem::temp_directory_path(ec) / "tomlplusplus_benchmark.toml";
		if (ec || !write_file(path, mixed))
		{
			std::cerr << "parse_file/mixed: could not write a temporary file\n";
			return 1;
		}
#if TOML_ENABLE_WINDOWS_COMPAT
		const auto native_path = path.wstring();
#else
		const auto native_path = path.string();
#endif
		const auto timed =
			time_parse("parse_file/mixed"sv, mixed.size(), [&] { return toml::parse_file(native_path); });
		std::filesystem::remove(path, ec);
		if (!timed)
			return 1;
	}

#if TOML_ENABLE_FORMATTERS
	const auto format = [&](std::string_view name, auto&& print)
	{
		if (!selected(name))
			return;
		std::ostringstream probe;
		print(probe);
		report(name,
			   probe.str().size(),
			   best_seconds(
				   [&]
				   {
					   std::ostringstream out;
					   print(out);
				   }));
	};
	const auto table = parse_table("mixed"sv, [&] { return toml::parse(mixed); });
	if (!table)
		return 1;
	format("toml_formatter/mixed"sv, [&](std::ostream& out) { out << toml::toml_formatter{ *table }; });
	format("json_formatter/mixed"sv, [&](std::ostream& out) { out << toml::json_formatter{ *table }; });
	format("yaml_formatter/mixed"sv, [&](std::ostream& out) { out << toml::yaml_formatter{ *table }; });
	const auto numbers_table = parse_table("numbers"sv, [&] { return toml::parse(numbers); });
	if (!numbers_table)
		return 1;
	format("toml_formatter/numbers"sv, [&](std::ostream& out) { out << toml::toml_formatter{ *numbers_table }; });
#endif

	return 0;
}
