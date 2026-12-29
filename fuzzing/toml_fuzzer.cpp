#include <cstddef>
#include <cstdint>
#include <istream>
#include <sstream>
#include <streambuf>
#include <string>
#include <string_view>

#include "checks.hpp"

using namespace fuzz;

namespace
{
	// printed output grows with the square of the document's size
	constexpr std::size_t max_document_size = 4096;

	struct chunked_streambuf : std::streambuf
	{
		std::string data;
		std::size_t position = {};
		std::size_t chunk_size;

		chunked_streambuf(std::string_view source, std::size_t chunk) : data{ source }, chunk_size{ chunk }
		{}

	  protected:
		int_type underflow() override
		{
			if (position >= data.size())
				return traits_type::eof();
			const auto remaining = data.size() - position;
			const auto count	 = remaining < chunk_size ? remaining : chunk_size;
			setg(&data[position], &data[position], &data[position] + count);
			position += count;
			return traits_type::to_int_type(*gptr());
		}
	};

	[[gnu::noinline]] void check_streams(std::string_view doc, const outcome& from_string)
	{
		std::istringstream seekable{ std::string{ doc } };
		chunked_streambuf chunks{ doc, 1u + doc.size() % 37u };
		std::istream unseekable{ &chunks };
		for (std::istream* stream : { static_cast<std::istream*>(&seekable), &unseekable })
			check_same("string and stream differ"sv, doc, from_string, parse(*stream));
	}

	[[gnu::noinline]] void check_other_formats(const toml::table& tbl)
	{
		const auto print = [](auto&& formatter)
		{
			std::ostringstream stream;
			stream << formatter;
		};
		print(toml::json_formatter{ tbl });
		print(toml::json_formatter{ tbl, toml::format_flags::none });
		print(toml::yaml_formatter{ tbl });
		print(toml::yaml_formatter{ tbl, toml::format_flags::none });
	}
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size)
{
	if (size > max_document_size)
		return 0;

	const std::string_view doc{ reinterpret_cast<const char*>(data), size };
	const auto from_string = parse(doc);
	check_streams(doc, from_string);
	if (from_string.error)
		return 0;

	check_round_trip(doc, from_string.table);
	check_other_formats(from_string.table);
	return 0;
}
