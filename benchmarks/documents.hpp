// This file is a part of toml++ and is subject to the the terms of the MIT license.
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
// See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT

#pragma once

#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

namespace generate
{
	using namespace std::string_view_literals;

	constexpr std::string_view words[] = { "apple",	  "brave",	"cloud",  "delta",	"ember",   "fable",	 "grove",
										   "harbour", "island", "jungle", "kettle", "lantern", "meadow", "nectar",
										   "orbit",	  "pebble", "quartz", "river",	"saddle",  "timber", "umber",
										   "valley",  "willow", "xenon",  "yonder", "zephyr" };

	constexpr char32_t non_ascii_ranges[][2] = { { 0x00C0, 0x00D6 },  { 0x00D8, 0x00F6 }, { 0x0391, 0x03A1 },
												 { 0x03B1, 0x03C9 },  { 0x0410, 0x044F }, { 0x05D0, 0x05EA },
												 { 0x3041, 0x3096 },  { 0x4E00, 0x9FFF }, { 0xAC00, 0xD7A3 },
												 { 0x1F600, 0x1F64F } };

	enum class content
	{
		mixed,
		strings,
		numbers
	};

	struct maximums
	{
		size_t exponent = 299; // of a float
		size_t depth	= 100; // of nested values
	};

	class generator
	{
		std::string out_;
		uint64_t state_;
		size_t counter_ = {};
		bool unicode_	= {};
		maximums max_	= {};

		uint64_t next() noexcept
		{
			auto z = (state_ += 0x9E3779B97F4A7C15u);
			z	   = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9u;
			z	   = (z ^ (z >> 27)) * 0x94D049BB133111EBu;
			return z ^ (z >> 31);
		}

		size_t below(size_t n) noexcept
		{
#if SIZE_MAX < UINT64_MAX
			return static_cast<size_t>(next() % n);
#else
			return next() % n;
#endif
		}

		bool one_in(size_t n) noexcept
		{
			return below(n) == 0u;
		}

		void append_utf8(char32_t cp)
		{
			if (cp < 0x800u)
			{
				out_ += static_cast<char>(0xC0u | (cp >> 6));
				out_ += static_cast<char>(0x80u | (cp & 0x3Fu));
				return;
			}
			if (cp < 0x10000u)
			{
				out_ += static_cast<char>(0xE0u | (cp >> 12));
				out_ += static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
				out_ += static_cast<char>(0x80u | (cp & 0x3Fu));
				return;
			}
			out_ += static_cast<char>(0xF0u | (cp >> 18));
			out_ += static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu));
			out_ += static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
			out_ += static_cast<char>(0x80u | (cp & 0x3Fu));
		}

		void word()
		{
			if (!unicode_ || one_in(2u))
			{
				out_ += words[below(std::size(words))];
				return;
			}
			const auto& range  = non_ascii_ranges[below(std::size(non_ascii_ranges))];
			const size_t first = range[0];
			const size_t last  = range[1];
			for (auto i = 2u + below(5u); i > 0u; i--)
				append_utf8(static_cast<char32_t>(first + below(last - first + 1u)));
		}

		void sentence(size_t count)
		{
			for (size_t i = 0; i < count; i++)
			{
				if (i)
					out_ += ' ';
				word();
			}
		}

		void comment()
		{
			out_ += "# "sv;
			sentence(2u + below(10u));
		}

		void key()
		{
			counter_++;
			if (one_in(10u))
			{
				out_ += '"';
				word();
				out_ += ' ';
				out_ += std::to_string(counter_);
				out_ += '"';
				return;
			}
			out_ += words[below(std::size(words))];
			out_ += '-';
			out_ += std::to_string(counter_);
		}

		std::string new_key()
		{
			std::string text;
			std::swap(text, out_);
			key();
			std::swap(text, out_);
			return text;
		}

		void digits(uint64_t value, uint64_t base)
		{
			char buffer[64] = {};
			auto pos		= std::size(buffer);
			do
			{
				buffer[--pos] = "0123456789abcdef"[value % base];
				value /= base;
			}
			while (value);
			out_.append(buffer + pos, std::size(buffer) - pos);
		}

		void random_digits(size_t count)
		{
			for (; count > 0u; count--)
				out_ += static_cast<char>('0' + below(10u));
		}

		void padded(uint64_t value, size_t width)
		{
			const auto text = std::to_string(value);
			if (text.size() < width)
				out_.append(width - text.size(), '0');
			out_ += text;
		}

		void integer()
		{
			const auto bits	 = next();
			const auto value = bits >> (1u + below(62u));
			switch (below(10u))
			{
				case 0:
					out_ += "0x"sv;
					digits(value, 16u);
					return;

				case 1:
					out_ += "0o"sv;
					digits(value, 8u);
					return;

				case 2:
					out_ += "0b"sv;
					digits(value >> 32, 2u);
					return;

				case 3:
					out_ += '-';
					digits(value, 10u);
					return;

				case 4:
				{
					const auto text = std::to_string(value);
					for (size_t i = 0; i < text.size(); i++)
					{
						if (i && (text.size() - i) % 3u == 0u)
							out_ += '_';
						out_ += text[i];
					}
					return;
				}

				default: digits(value, 10u); return;
			}
		}

		void floating_point()
		{
			static constexpr std::string_view specials[] = { "inf"sv, "-inf"sv, "+inf"sv, "nan"sv, "-nan"sv, "+nan"sv };
			if (one_in(50u))
			{
				out_ += specials[below(std::size(specials))];
				return;
			}

			if (one_in(4u))
				out_ += '-';
			digits(below(1000000u), 10u);

			const auto fraction = !one_in(5u);
			if (fraction)
			{
				out_ += '.';
				random_digits(1u + below(8u));
			}

			if (fraction && !one_in(4u))
				return;
			out_ += one_in(2u) ? 'e' : 'E';
			if (one_in(3u))
				out_ += one_in(2u) ? '-' : '+';
			digits(below(max_.exponent + 1u), 10u);
		}

		void date()
		{
			padded(1900u + below(200u), 4u);
			out_ += '-';
			padded(1u + below(12u), 2u);
			out_ += '-';
			padded(1u + below(28u), 2u);
		}

		void time()
		{
			padded(below(24u), 2u);
			out_ += ':';
			padded(below(60u), 2u);
			out_ += ':';
			padded(below(60u), 2u);
			if (!one_in(3u))
				return;
			out_ += '.';
			random_digits(1u + below(9u));
		}

		void date_time()
		{
			date();
			out_ += one_in(4u) ? ' ' : 'T';
			time();
			switch (below(4u))
			{
				case 0: return;

				case 1: out_ += 'Z'; return;

				default:
					out_ += one_in(2u) ? '+' : '-';
					padded(below(24u), 2u);
					out_ += ':';
					padded(below(60u), 2u);
					return;
			}
		}

		void basic_string(size_t length)
		{
			static constexpr std::string_view escapes[] = { "\\n"sv,  "\\t"sv,	   "\\\""sv,
															"\\\\"sv, "\\u00E9"sv, "\\U0001F600"sv };
			out_ += '"';
			for (size_t i = 0; i < length; i++)
			{
				if (i)
					out_ += ' ';
				if (one_in(8u))
					out_ += escapes[below(std::size(escapes))];
				else
					word();
			}
			out_ += '"';
		}

		void literal_string(size_t length)
		{
			out_ += '\'';
			sentence(length);
			out_ += '\'';
		}

		void multi_line_string(size_t lines, bool literal)
		{
			const auto delimiter = literal ? "'''"sv : R"(""")"sv;
			out_ += delimiter;
			out_ += '\n';
			for (; lines > 0u; lines--)
			{
				sentence(2u + below(10u));
				out_ += '\n';
			}
			out_ += delimiter;
		}

		void number_array()
		{
			const auto floats = one_in(2u);
			out_ += '[';
			for (auto i = 4u + below(29u); i > 0u; i--)
			{
				if (floats)
					floating_point();
				else
					integer();
				if (i > 1u)
					out_ += ", "sv;
			}
			out_ += ']';
		}

		void array(size_t depth)
		{
			const auto count	  = below(8u);
			const auto multi_line = !depth && count > 4u && one_in(2u);
			out_ += '[';
			for (size_t i = 0; i < count; i++)
			{
				if (multi_line)
					out_ += "\n\t"sv;
				else if (i)
					out_ += ' ';
				value(content::mixed, depth + 1u);
				if (multi_line || i + 1u < count)
					out_ += ',';
			}
			if (multi_line)
				out_ += '\n';
			out_ += ']';
		}

		void inline_table(size_t depth)
		{
			const auto count = below(5u);
			if (!count)
			{
				out_ += "{}"sv;
				return;
			}
			out_ += "{ "sv;
			for (size_t i = 0; i < count; i++)
			{
				if (i)
					out_ += ", "sv;
				key();
				out_ += " = "sv;
				value(content::mixed, depth + 1u);
			}
			out_ += " }"sv;
		}

		void value(content kind, size_t depth)
		{
			if (kind == content::strings)
			{
				switch (below(4u))
				{
					case 0: basic_string(4u + below(36u)); return;
					case 1: literal_string(4u + below(36u)); return;
					case 2: multi_line_string(2u + below(8u), false); return;
					default: multi_line_string(2u + below(8u), true); return;
				}
			}

			if (kind == content::numbers)
			{
				switch (below(10u))
				{
					case 0:
					case 1:
					case 2: integer(); return;
					case 3:
					case 4:
					case 5: floating_point(); return;
					case 6: date(); return;
					case 7: date_time(); return;
					default: number_array(); return;
				}
			}

			switch (below(depth < 3u ? 20u : 16u))
			{
				case 0:
				case 1:
				case 2: basic_string(1u + below(10u)); return;
				case 3:
				case 4: literal_string(1u + below(10u)); return;
				case 5:
				case 6:
				case 7: integer(); return;
				case 8:
				case 9: floating_point(); return;
				case 10: out_ += one_in(2u) ? "true"sv : "false"sv; return;
				case 11: date(); return;
				case 12: time(); return;
				case 13:
				case 14: date_time(); return;
				case 15:
				{
					if (depth)
					{
						basic_string(1u + below(10u));
						return;
					}
					const auto lines = 2u + below(6u);
					multi_line_string(lines, one_in(2u));
					return;
				}
				case 16:
				case 17:
				case 18: array(depth); return;
				default: inline_table(depth); return;
			}
		}

		void key_value(content kind, std::string_view indent)
		{
			out_ += indent;
			key();
			if (one_in(8u))
			{
				out_ += '.';
				key();
			}
			out_ += " = "sv;
			value(kind, 0u);
			if (one_in(6u))
			{
				out_ += ' ';
				comment();
			}
			out_ += '\n';
		}

		void key_values(content kind, size_t min, size_t max, std::string_view indent)
		{
			for (auto i = min + below(max - min + 1u); i > 0u; i--)
				key_value(kind, indent);
		}

	  public:
		generator(uint64_t seed, bool unicode, maximums max) noexcept //
			: state_{ seed },
			  unicode_{ unicode },
			  max_{ max }
		{}

		std::string sections(size_t size, content kind)
		{
			while (out_.size() < size)
			{
				if (one_in(4u))
				{
					comment();
					out_ += '\n';
				}

				const auto name = new_key();
				out_ += '[';
				out_ += name;
				out_ += "]\n"sv;
				key_values(kind, 4u, 16u, {});

				for (auto i = below(3u); i > 0u; i--)
				{
					out_ += "\n["sv;
					out_ += name;
					out_ += '.';
					key();
					out_ += "]\n"sv;
					key_values(kind, 2u, 8u, "\t"sv);
				}

				if (one_in(3u))
				{
					std::string header{ "\n[["sv };
					header += name;
					header += '.';
					header += new_key();
					header += "]]\n"sv;
					for (auto i = 2u + below(5u); i > 0u; i--)
					{
						out_ += header;
						key_values(kind, 1u, 6u, "\t"sv);
					}
				}

				out_ += '\n';
			}
			return std::move(out_);
		}

		std::string nested(size_t size)
		{
			while (out_.size() < size)
			{
				out_ += '[';
				key();
				out_ += "]\n"sv;
				for (auto i = 8u + below(16u); i > 0u; i--)
				{
					key();
					switch (below(4u))
					{
						case 0:
						{
							const auto depth = 1u + below(max_.depth);
							out_ += " = "sv;
							out_.append(depth, '[');
							integer();
							out_.append(depth, ']');
							break;
						}

						case 1:
						{
							const auto depth = 1u + below(max_.depth);
							out_ += " = "sv;
							for (auto d = depth; d > 0u; d--)
							{
								out_ += "{ "sv;
								key();
								out_ += " = "sv;
							}
							integer();
							for (auto d = depth; d > 0u; d--)
								out_ += " }"sv;
							break;
						}

						case 2:
						{
							const auto depth = 1u + below(max_.depth / 2u);
							out_ += " = "sv;
							for (auto d = depth; d > 0u; d--)
							{
								out_ += "[{ "sv;
								key();
								out_ += " = "sv;
							}
							integer();
							for (auto d = depth; d > 0u; d--)
								out_ += " }]"sv;
							break;
						}

						default:
							for (auto d = 1u + below(max_.depth * 2u / 5u); d > 0u; d--)
							{
								out_ += '.';
								key();
							}
							out_ += " = "sv;
							integer();
							break;
					}
					out_ += '\n';
				}
				out_ += '\n';
			}
			return std::move(out_);
		}

		std::string tables(size_t size)
		{
			while (out_.size() < size)
			{
				out_ += '[';
				key();
				for (auto i = below(4u); i > 0u; i--)
				{
					out_ += '.';
					key();
				}
				out_ += "]\n"sv;
				key_values(content::mixed, 1u, 3u, {});

				if (one_in(4u))
				{
					std::string header{ "[["sv };
					header += new_key();
					header += "]]\n"sv;
					for (auto i = 4u + below(16u); i > 0u; i--)
					{
						out_ += header;
						key_values(content::mixed, 1u, 3u, {});
					}
				}

				out_ += '\n';
			}
			return std::move(out_);
		}
	};

	inline std::string mixed(size_t size, maximums max = {})
	{
		return generator{ 1u, false, max }.sections(size, content::mixed);
	}

	inline std::string strings(size_t size, maximums max = {})
	{
		return generator{ 2u, false, max }.sections(size, content::strings);
	}

	inline std::string numbers(size_t size, maximums max = {})
	{
		return generator{ 3u, false, max }.sections(size, content::numbers);
	}

	inline std::string unicode(size_t size, maximums max = {})
	{
		return generator{ 4u, true, max }.sections(size, content::mixed);
	}

	inline std::string nested(size_t size, maximums max = {})
	{
		return generator{ 5u, false, max }.nested(size);
	}

	inline std::string tables(size_t size, maximums max = {})
	{
		return generator{ 6u, false, max }.tables(size);
	}
}
