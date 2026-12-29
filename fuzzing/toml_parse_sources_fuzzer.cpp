// SPDX-License-Identifier: MIT
//
// Fuzz harness: toml_parse_sources_fuzzer targets TOML source parsing

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <istream>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <string_view>
#include <utility>

#include <unistd.h>

#include "checks.hpp"

using namespace fuzz;

namespace
{
	constexpr std::size_t max_size = 4096;

	// per-process temp file so concurrent fuzzing processes cannot clash
	const std::string tmp_file_path = []()
	{
		std::string s = "/tmp/tomlpp_fuzz_source_";
		s += std::to_string(static_cast<long>(::getpid()));
		s += ".toml";
		return s;
	}();

	// guaranteed to be missing: the directory does not exist
	constexpr char missing_file_path[] = "/tmp/tomlpp_fuzz_missing_dir_xyz/config.toml";

	// serves the document byte-at-a-time; once fail_at bytes have been
	// served, either throws (the parser's io_error wall, exceptions builds)
	// or poisons the stream with badbit (non-throwing builds)
	class failing_streambuf final : public std::streambuf
	{
		std::string data_;
		std::size_t pos_ = {};
		std::size_t fail_at_;
		std::istream* stream_ = {};

	  public:
		failing_streambuf(std::string_view data, std::size_t fail_at) : data_{ data }, fail_at_{ fail_at }
		{}

		void attach(std::istream& stream)
		{
			stream_ = &stream;
		}

	  protected:
		int_type underflow() override
		{
			if (pos_ >= data_.size())
				return traits_type::eof();
			if (fail_at_ != static_cast<std::size_t>(-1) && pos_ >= fail_at_)
			{
#if TOML_EXCEPTIONS
				throw std::runtime_error{ "fuzz: induced read failure" };
#else
				if (stream_)
					stream_->setstate(std::ios::badbit);
				return traits_type::eof();
#endif
			}
			setg(&data_[pos_], &data_[pos_], &data_[pos_] + 1u);
			pos_++;
			return traits_type::to_int_type(*gptr());
		}
	};

	void introspect_error(const toml::parse_error& err, std::ostream& oss)
	{
		oss << err.description();

		const auto& src = err.source();
		oss << src.begin << src.end << src;
		(void)static_cast<bool>(src.begin);
		(void)(src.begin == src.end);
		(void)(src.begin != src.end);
		(void)(src.begin < src.end);
		(void)(src.begin <= src.end);
		(void)(src.begin > src.end);
		(void)(src.begin >= src.end);
		if (src.path)
			oss << *src.path;
	}

	void introspect_table(const toml::table& tbl, std::ostream& oss)
	{
		for (const auto& [key, node] : tbl)
		{
			(void)key;
			const auto& src = node.source();
			oss << src.begin << src.end << src;
			(void)static_cast<bool>(src.begin);
			(void)(src.begin != src.end);
		}
	}

	void introspect(const outcome& result, std::ostream& oss)
	{
		if (result.error)
			introspect_error(*result.error, oss);
		else
			introspect_table(result.table, oss);
	}

	bool has_path(const toml::source_region& source, std::string_view path)
	{
		return source.path ? *source.path == path : path.empty();
	}

	bool has_path(const toml::node& n, std::string_view path)
	{
		if (!has_path(n.source(), path))
			return false;

		if (const auto* arr = n.as_array())
		{
			for (const auto& elem : *arr)
			{
				if (!has_path(elem, path))
					return false;
			}
		}

		if (const auto* tbl = n.as_table())
		{
			for (auto&& [key, value] : *tbl)
			{
				if (!has_path(key.source(), path) || !has_path(value, path))
					return false;
			}
		}

		return true;
	}

	struct document
	{
		std::string_view text;
		std::string path;
		outcome expected;
	};

	void check_source(std::string_view what,
					  const document& doc,
					  const outcome& actual,
					  std::string_view path,
					  std::ostream& oss)
	{
		introspect(actual, oss);
		check_same(what, doc.text, doc.expected, actual);
		if (actual.error ? !has_path(actual.error->source(), path) : !has_path(actual.table, path))
			fail(what, doc.text, "wrong source path"sv);
	}

	[[gnu::noinline]] void check_strings(const document& doc, std::ostream& oss)
	{
		check_source("a path moved in changes the result"sv,
					 doc,
					 parse(doc.text, std::string{ doc.path }),
					 doc.path,
					 oss);
		check_source("a path copied in changes the result"sv, doc, parse(doc.text, doc.path), doc.path, oss);
	}

#if !TOML_EXCEPTIONS

	[[gnu::noinline]] void check_moved_result(const document& doc, std::ostream& oss)
	{
		toml::parse_result result = toml::parse(doc.text, doc.path);
		toml::parse_result moved{ std::move(result) };
		result = std::move(moved);
		if (result)
		{
			for (const auto& [key, node] : std::as_const(result))
			{
				(void)key;
				oss << node.source().begin << node.source().end;
			}
		}
		check_source("moving a parse_result changes it"sv,
					 doc,
					 outcome_of([&]() { return std::move(result); }),
					 doc.path,
					 oss);
	}

#endif

	[[gnu::noinline]] void check_stream(const document& doc, std::ostream& oss)
	{
		failing_streambuf buf{ doc.text, static_cast<std::size_t>(-1) };
		std::istream stream{ &buf };
		check_source("string and stream differ"sv, doc, parse(stream, doc.path), doc.path, oss);
	}

	[[gnu::noinline]] void check_failing_stream(const document& doc, std::ostream& oss)
	{
		failing_streambuf buf{ doc.text, doc.text.size() / 2u };
		std::istream stream{ &buf };
		buf.attach(stream);
		const auto result = parse(stream, doc.path);
		introspect(result, oss);
#if TOML_EXCEPTIONS
		if (!result.error)
			fail("a stream that throws part-way parses"sv, doc.text, {});
#endif
		if (result.error ? !has_path(result.error->source(), doc.path) : !has_path(result.table, doc.path))
			fail("a stream that fails part-way has the wrong source path"sv, doc.text, {});
	}

	[[gnu::noinline]] void check_missing_file(std::ostream& oss)
	{
		const auto result = outcome_of([]() { return toml::parse_file(missing_file_path); });
		introspect(result, oss);
		if (!result.error)
			fail("a missing file parses"sv, missing_file_path, {});
		if (!has_path(result.error->source(), missing_file_path))
			fail("a missing file has the wrong source path"sv, missing_file_path, {});
	}

	bool write_tmp_file(std::string_view text)
	{
		auto* const file = std::fopen(tmp_file_path.c_str(), "wb");
		if (!file)
			return false;
		const auto written = text.empty() ? std::size_t{} : std::fwrite(text.data(), 1u, text.size(), file);
		return std::fclose(file) == 0 && written == text.size();
	}

	[[gnu::noinline]] void check_file(const document& doc, std::ostream& oss)
	{
		const bool written = write_tmp_file(doc.text);
		const auto result  = outcome_of([]() { return toml::parse_file(tmp_file_path); });
		std::remove(tmp_file_path.c_str());
		if (written)
			check_source("string and file differ"sv, doc, result, tmp_file_path, oss);
	}
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size)
{
	if (size > max_size)
		return 0;

	const auto flags = size ? data[0] : std::uint8_t{};
	std::ostringstream oss;

	const std::string_view input{ reinterpret_cast<const char*>(data), size };
	const auto sep	= input.find('\0');
	const auto path = input.substr(0u, sep == std::string_view::npos ? input.size() : sep);
	const auto text = sep == std::string_view::npos ? std::string_view{} : input.substr(sep + 1u);
	const document doc{ text, std::string{ path }, parse(text) };

	check_strings(doc, oss);
#if !TOML_EXCEPTIONS
	check_moved_result(doc, oss);
#endif
	if ((flags & 1u) != 0u && !text.empty())
		check_failing_stream(doc, oss);
	else
		check_stream(doc, oss);
	if ((flags & 2u) != 0u)
		check_missing_file(oss);
	check_file(doc, oss);
	return 0;
}
