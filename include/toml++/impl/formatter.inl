//# This file is a part of toml++ and is subject to the the terms of the MIT license.
//# Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
//# See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT
#pragma once

#include "preprocessor.hpp"
//# {{
#if !TOML_IMPLEMENTATION
#error This is an implementation-only header.
#endif
//# }}
#if TOML_ENABLE_FORMATTERS

#include "formatter.hpp"
#include "print_to_stream.inl"
#include "value.hpp"
#include "table.hpp"
#include "array.hpp"
#include "unicode.hpp"
#include "parse_result.hpp"
#include "simd.hpp"
TOML_DISABLE_WARNINGS;
#include <ostream>
TOML_ENABLE_WARNINGS;
#include "header_start.hpp"

TOML_IMPL_NAMESPACE_START
{
	TOML_CONST_GETTER
	constexpr bool is_non_ascii_unprintable(char32_t c, string_dialect dialect) noexcept
	{
		return (c >= U'\x80' && c <= U'\x9F') || is_non_ascii_vertical_whitespace(c)
			|| (dialect == string_dialect::yaml && (c == U'\xFEFF' || c == U'\xFFFE' || c == U'\xFFFF'));
	}

	class formatter_buffer
	{
	  private:
		formatter& formatter_;
		size_t length_ = {};
		char chars_[4096];

		void append(std::string_view str) noexcept
		{
			std::char_traits<char>::copy(chars_ + length_, str.data(), str.length());
			length_ += str.length();
		}

		TOML_NEVER_INLINE
		void flush_and_write(std::string_view str)
		{
			flush();
			if (str.length() > sizeof(chars_))
				formatter_.stream_->write(str.data(), static_cast<std::streamsize>(str.length()));
			else
				append(str);
		}

	  public:
		TOML_NODISCARD_CTOR
		explicit formatter_buffer(formatter& f) noexcept //
			: formatter_{ f }
		{
			formatter_.buffer_ = this;
		}

		~formatter_buffer() noexcept
		{
			formatter_.buffer_ = nullptr;
		}

		void write(char c)
		{
			if TOML_UNLIKELY(length_ == sizeof(chars_))
				flush();
			chars_[length_++] = c;
		}

		void write(std::string_view str)
		{
			if TOML_LIKELY(str.length() <= sizeof(chars_) - length_)
				append(str);
			else
				flush_and_write(str);
		}

		void write_quoted(std::string_view str, char quot)
		{
			if TOML_UNLIKELY(str.length() + 2u > sizeof(chars_) - length_)
			{
				write(quot);
				write(str);
				write(quot);
				return;
			}
			chars_[length_++] = quot;
			append(str);
			chars_[length_++] = quot;
		}

		void flush()
		{
			const auto length = length_;
			if (!length)
				return;
			length_ = {};
			formatter_.stream_->write(chars_, static_cast<std::streamsize>(length));
		}

		// a separate function, so that chars_ doesn't add 4 KB to the stack frame of formatter::print_string()
		TOML_NEVER_INLINE
		TOML_ATTR(cold)
		static void print_string(formatter& f,
								 std::string_view str,
								 bool allow_multi_line,
								 bool allow_bare,
								 bool allow_literal_whitespace,
								 string_dialect dialect)
		{
			formatter_buffer buffer{ f };
			f.print_string(str, allow_multi_line, allow_bare, allow_literal_whitespace, dialect);
			buffer.flush();
		}

		TOML_DELETE_DEFAULTS(formatter_buffer);
	};

	enum class TOML_CLOSED_FLAGS_ENUM formatted_string_traits : unsigned
	{
		none		  = 0,
		line_breaks	  = 1u << 0, // \n
		tabs		  = 1u << 1, // \t
		control_chars = 1u << 2, // also includes the non-ascii code points that are always escaped
		single_quotes = 1u << 3,
		non_bare	  = 1u << 4, // anything not satisfying "is bare key character"
		non_ascii	  = 1u << 5, // any codepoint >= 128
		malformed	  = 1u << 6	 // not valid utf-8
	};
	TOML_MAKE_FLAGS(formatted_string_traits);
}
TOML_IMPL_NAMESPACE_END;

TOML_ANON_NAMESPACE_START
{
	TOML_INTERNAL_LINKAGE
	char* write_unicode_escape(char* out, char prefix, uint_least32_t value, int digits) noexcept
	{
		*out++ = '\\';
		*out++ = prefix;
		while (digits-- > 0)
			*out++ = "0123456789ABCDEF"[(value >> (digits * 4)) & 0xFu];
		return out;
	}

	// the date or time is at buf + 1, which leaves room for the opening quote
	TOML_INTERNAL_LINKAGE
	std::string_view quote_date_or_time(char* buf, char* end, format_flags flags) noexcept
	{
		if (!(flags & format_flags::quote_dates_and_times))
			return { buf + 1, static_cast<size_t>(end - buf) - 1u };

		const auto quot = !!(flags & format_flags::allow_literal_strings) ? '\'' : '"';
		*buf			= quot;
		*end++			= quot;
		return { buf, static_cast<size_t>(end - buf) };
	}

	// the format_as flag of the base an integer prints in, or none for decimal
	TOML_CONST_GETTER
	TOML_INTERNAL_LINKAGE
	value_flags printed_integer_format(int64_t val, value_flags flags, format_flags allowed) noexcept
	{
		static constexpr auto format_mask =
			value_flags::format_as_binary | value_flags::format_as_octal | value_flags::format_as_hexadecimal;

		if (val < 0)
			return {};

		const auto format	  = flags & format_mask;
		format_flags required = {};
		switch (format)
		{
			case value_flags::format_as_binary: required = format_flags::allow_binary_integers; break;
			case value_flags::format_as_octal: required = format_flags::allow_octal_integers; break;
			case value_flags::format_as_hexadecimal: required = format_flags::allow_hexadecimal_integers; break;
			default: return {};
		}
		return !!(allowed & required) ? format : value_flags{};
	}

	// passes the characters of the integer to put, last to first
	template <typename Func>
	TOML_INTERNAL_LINKAGE
	void for_each_integer_char(const value<int64_t>& val, format_flags allowed, Func&& put) noexcept
	{
		const auto format = printed_integer_format(*val, val.flags(), allowed);
		auto magnitude	  = static_cast<unsigned long long>(*val);
		if (*val < 0)
			magnitude = 0u - magnitude;

		for_each_digit(magnitude, bits_per_digit(format), put);
		switch (format)
		{
			case value_flags::format_as_binary: put('b'); break;
			case value_flags::format_as_octal: put('o'); break;
			case value_flags::format_as_hexadecimal: put('x'); break;
			default:
				if (*val < 0)
					put('-');
				return;
		}
		put('0');
	}

	TOML_CONST_GETTER
	TOML_INTERNAL_LINKAGE
	constexpr impl::formatted_string_traits ascii_traits(char c) noexcept
	{
		using impl::formatted_string_traits;

		switch (c)
		{
			case '\n': return formatted_string_traits::line_breaks;
			case '\t': return formatted_string_traits::tabs;
			case '\'': return formatted_string_traits::single_quotes;
			default: break;
		}

		auto traits = formatted_string_traits::none;
		if TOML_UNLIKELY(impl::is_control_character(c))
			traits |= formatted_string_traits::control_chars;
		if (!impl::is_ascii_bare_key_character(static_cast<char32_t>(c)))
			traits |= formatted_string_traits::non_bare;
		return traits;
	}

	TOML_PURE_GETTER
	TOML_INTERNAL_LINKAGE
	constexpr std::string_view ascii_escape(char c, bool real_tabs_allowed, bool multi_line) noexcept
	{
		switch (c)
		{
			case '"': return R"(\")"sv;
			case '\\': return R"(\\)"sv;
			case '\x7F': return R"(\u007F)"sv;
			case '\t': return real_tabs_allowed ? ""sv : R"(\t)"sv;
			case '\n': return multi_line ? ""sv : R"(\n)"sv;
			default:
				if TOML_LIKELY(static_cast<unsigned char>(c) > 0x1Fu)
					return {};
				return impl::control_char_escapes[static_cast<unsigned char>(c)];
		}
	}

	struct byte_table
	{
		unsigned char traits[256]; // formatted_string_traits
		bool has_escape[128];
	};

	TOML_CONST_GETTER
	TOML_INTERNAL_LINKAGE
	constexpr byte_table make_byte_table() noexcept
	{
		byte_table table{};
		for (unsigned i = 0; i < 128u; i++)
		{
			const auto c		= static_cast<char>(i);
			table.traits[i]		= static_cast<unsigned char>(ascii_traits(c));
			table.has_escape[i] = !ascii_escape(c, false, false).empty();
		}
		for (unsigned i = 128u; i < 256u; i++)
			table.traits[i] = static_cast<unsigned char>(impl::formatted_string_traits::non_ascii);
		return table;
	}

	TOML_INTERNAL_LINKAGE
	constexpr byte_table string_bytes = make_byte_table();

#if TOML_HAS_SSE2

	// true if a string of eight bytes or more is all printable ascii with no single quote. false for a shorter one
	TOML_PURE_GETTER
	TOML_INTERNAL_LINKAGE
	bool is_plain_text(std::string_view str) noexcept
	{
		const auto is_plain = [](__m128i block) noexcept
		{
			const auto equal = [&](char c) noexcept { return _mm_cmpeq_epi8(block, _mm_set1_epi8(c)); };

			// bytes from 0x80 compare as negative
			const auto controls = _mm_cmplt_epi8(block, _mm_set1_epi8(0x20));
			return !_mm_movemask_epi8(_mm_or_si128(controls, _mm_or_si128(equal(0x7F), equal('\''))));
		};
		const auto load = [](const char* bytes) noexcept
		{ return _mm_loadu_si128(reinterpret_cast<const __m128i*>(bytes)); };
		const auto load_half = [](const char* bytes) noexcept
		{ return _mm_loadl_epi64(reinterpret_cast<const __m128i*>(bytes)); };

		const char* it		  = str.data();
		const char* const end = it + str.length();
		if (str.length() < 8u)
			return false;
		if (str.length() < 16u)
			return is_plain(_mm_unpacklo_epi64(load_half(it), load_half(end - 8)));

		for (; end - it > 16; it += 16)
			if (!is_plain(load(it)))
				return false;
		return is_plain(load(end - 16));
	}

#endif

	TOML_PURE_GETTER
	TOML_INTERNAL_LINKAGE
	impl::formatted_string_traits scan_ascii_traits(std::string_view str, [[maybe_unused]] bool allow_bare) noexcept
	{
#if TOML_HAS_SSE2
		if (!allow_bare && is_plain_text(str))
			return impl::formatted_string_traits::non_bare;
#endif

		unsigned found = {};
		for (const auto c : str)
			found |= string_bytes.traits[static_cast<unsigned char>(c)];
		return static_cast<impl::formatted_string_traits>(found);
	}

	TOML_PURE_GETTER
	TOML_INTERNAL_LINKAGE
	impl::formatted_string_traits scan_string_traits(std::string_view str,
													 impl::string_dialect dialect,
													 bool allow_bare) noexcept
	{
		using impl::formatted_string_traits;

		formatted_string_traits traits = {};

		// ascii fast path
		if (dialect == impl::string_dialect::json)
		{
			// JSON always uses double quotes. print_escaped_ascii handles the escapes.
			if (impl::is_ascii(str.data(), str.length()))
				return formatted_string_traits::non_bare;
		}
		else if (const auto found = scan_ascii_traits(str, allow_bare); !(found & formatted_string_traits::non_ascii))
			return found;

		// unicode slow path
		traits |= formatted_string_traits::non_ascii;
		impl::utf8_decoder decoder;
		for (auto c : str)
		{
			decoder(c);

			if TOML_UNLIKELY(decoder.error())
				break;

			if (!decoder.has_codepoint())
				continue;

			if (decoder.codepoint <= U'\x7F')
			{
				traits |= ascii_traits(static_cast<char>(decoder.codepoint));
				continue;
			}

			if TOML_UNLIKELY(impl::is_non_ascii_unprintable(decoder.codepoint, dialect))
				traits |= formatted_string_traits::control_chars;

			// U+FEFF can't be bare: at the start of a document it reads back as a BOM
			if (!impl::is_bare_key_character(decoder.codepoint)
				|| impl::is_non_ascii_horizontal_whitespace(decoder.codepoint) || decoder.codepoint == U'\xFEFF')
				traits |= formatted_string_traits::non_bare;
		}

		// if the unicode is malformed just treat the string as a single-line non-literal and
		// escape all non-ascii characters (to keep the output parseable and help with diagnostics)
		if (decoder.error() || decoder.needs_more_input())
		{
			traits &= ~formatted_string_traits::line_breaks;
			traits |= formatted_string_traits::control_chars | formatted_string_traits::non_bare
					| formatted_string_traits::malformed;
		}

		return traits;
	}

	TOML_INTERNAL_LINKAGE
	void print_escaped_ascii(impl::formatter_buffer & buffer,
							 std::string_view str,
							 bool real_tabs_allowed,
							 bool multi_line)
	{
		const char* run		  = str.data();
		const char* const end = str.data() + str.length();
		for (auto it = run; it != end; it++)
		{
			if TOML_LIKELY(!string_bytes.has_escape[static_cast<unsigned char>(*it)])
				continue;

			const auto escape = ascii_escape(*it, real_tabs_allowed, multi_line);
			if (escape.empty())
				continue;

			if (run != it)
				buffer.write({ run, static_cast<size_t>(it - run) });
			buffer.write(escape);
			run = it + 1;
		}
		if (run != end)
			buffer.write({ run, static_cast<size_t>(end - run) });
	}

	TOML_INTERNAL_LINKAGE
	void print_escaped_unicode(impl::formatter_buffer & buffer,
							   std::string_view str,
							   bool real_tabs_allowed,
							   bool multi_line,
							   bool unicode_allowed,
							   impl::string_dialect dialect)
	{
		impl::utf8_decoder decoder;
		const char* run		 = str.data();
		const char* cp_start = str.data();
		const char* cp_end	 = cp_start;
		const auto print_run = [&]()
		{
			if (run != cp_start)
				buffer.write({ run, static_cast<size_t>(cp_start - run) });
			run = cp_end;
		};
		const auto escape_raw_bytes = [&]()
		{
			print_run();
			for (; cp_start != cp_end; cp_start++)
			{
				char escape[6];
				write_unicode_escape(escape, 'u', static_cast<uint8_t>(*cp_start), 4);
				buffer.write({ escape, sizeof(escape) });
			}
		};
		for (auto c : str)
		{
			decoder(c);
			cp_end++;

			// if the decoder encounters malformed unicode just escape each byte as \u00XX and carry on
			if (decoder.error())
			{
				escape_raw_bytes();
				decoder.reset();
				continue;
			}

			if (!decoder.has_codepoint())
				continue;

			std::string_view escape;
			char unicode_escape[12];
			const auto cp = static_cast<uint_least32_t>(decoder.codepoint);
			if (cp <= 0x7Fu)
				escape = ascii_escape(static_cast<char>(cp), real_tabs_allowed, multi_line);
			else if (!unicode_allowed || impl::is_non_ascii_unprintable(decoder.codepoint, dialect))
			{
				char* escape_end = unicode_escape;
				if (cp > 0xFFFFu && dialect == impl::string_dialect::json)
				{
					const auto offset = cp - 0x10000u;
					escape_end		  = write_unicode_escape(escape_end, 'u', 0xD800u + (offset >> 10), 4);
					escape_end		  = write_unicode_escape(escape_end, 'u', 0xDC00u + (offset & 0x3FFu), 4);
				}
				else if (cp > 0xFFFFu)
					escape_end = write_unicode_escape(escape_end, 'U', cp, 8);
				else
					escape_end = write_unicode_escape(escape_end, 'u', cp, 4);
				escape = { unicode_escape, static_cast<size_t>(escape_end - unicode_escape) };
			}

			if (!escape.empty())
			{
				print_run();
				buffer.write(escape);
			}
			cp_start = cp_end;
		}
		escape_raw_bytes();
	}
}
TOML_ANON_NAMESPACE_END;

TOML_IMPL_NAMESPACE_START
{
	TOML_EXTERNAL_LINKAGE
	formatter::formatter(const node* source_node,
						 [[maybe_unused]] const parse_result* source_pr,
						 const formatter_constants& constants,
						 const formatter_config& config) noexcept //
#if TOML_ENABLE_PARSER && !TOML_EXCEPTIONS
		: source_{ source_pr && *source_pr ? &source_pr->table() : source_node },
		  result_{ source_pr },
#elif TOML_EXCEPTIONS
		: source_{ source_pr ? source_pr : source_node },
#else
		: source_{ source_node },
#endif
		  constants_{ &constants },
		  config_{ config }
	{
#if TOML_ENABLE_PARSER && !TOML_EXCEPTIONS
		TOML_ASSERT_ASSUME(source_ || result_);
#else
		TOML_ASSERT_ASSUME(source_);
#endif

		config_.flags = (config_.flags | constants_->mandatory_flags) & ~constants_->ignored_flags;

		int_format_mask_ = config_.flags
						 & (format_flags::allow_binary_integers | format_flags::allow_octal_integers
							| format_flags::allow_hexadecimal_integers);
	}

	TOML_EXTERNAL_LINKAGE
	void formatter::attach(std::ostream & stream) noexcept
	{
		indent_		   = {};
		naked_newline_ = true;
		stream_		   = &stream;
		buffer_		   = {};
	}

	TOML_EXTERNAL_LINKAGE
	void formatter::detach() noexcept
	{
		stream_ = nullptr;
	}

	TOML_EXTERNAL_LINKAGE
	void formatter::print_newline(bool force)
	{
		if (naked_newline_ && !force)
			return;

		print_unformatted('\n');
		naked_newline_ = true;
	}

	TOML_EXTERNAL_LINKAGE
	void formatter::print_indent()
	{
		for (int i = 0; i < indent_; i++)
			print_unformatted(config_.indent);
	}

	TOML_EXTERNAL_LINKAGE
	void formatter::print_unformatted(char c)
	{
		if TOML_LIKELY(buffer_)
			buffer_->write(c);
		else
			print_to_stream(*stream_, c);
		naked_newline_ = false;
	}

	TOML_EXTERNAL_LINKAGE
	void formatter::print_unformatted(std::string_view str)
	{
		if TOML_LIKELY(buffer_)
			buffer_->write(str);
		else
			print_to_stream(*stream_, str);
		naked_newline_ = false;
	}

	TOML_EXTERNAL_LINKAGE
	void formatter::print_string(std::string_view str,
								 bool allow_multi_line,
								 bool allow_bare,
								 bool allow_literal_whitespace)
	{
		print_string(str, allow_multi_line, allow_bare, allow_literal_whitespace, string_dialect::toml);
	}

	TOML_EXTERNAL_LINKAGE
	void formatter::print_string(std::string_view str,
								 bool allow_multi_line,
								 bool allow_bare,
								 bool allow_literal_whitespace,
								 string_dialect dialect)
	{
		if TOML_UNLIKELY(!buffer_)
		{
			formatter_buffer::print_string(*this, str, allow_multi_line, allow_bare, allow_literal_whitespace, dialect);
			return;
		}

		if (str.empty())
		{
			print_unformatted(literal_strings_allowed() ? "''"sv : "\"\""sv);
			return;
		}

		// pre-scan the string to determine how we should output it
		auto traits				   = TOML_ANON_NAMESPACE::scan_string_traits(str, dialect, allow_bare);
		const auto unicode_allowed = unicode_strings_allowed() && !(traits & formatted_string_traits::malformed);

		// strings with line breaks, tabs, single-quotes or anything that gets escaped can't be bare
		if (!allow_bare
			|| !!(traits
				  & (formatted_string_traits::line_breaks | formatted_string_traits::tabs
					 | formatted_string_traits::single_quotes | formatted_string_traits::control_chars)))
			traits |= formatted_string_traits::non_bare;

		// if the string meets the requirements of being 'bare' we can emit a bare string
		// (bare strings are composed of letters and numbers; no whitespace, control chars, quotes, etc)
		if (!(traits & formatted_string_traits::non_bare)
			&& (!(traits & formatted_string_traits::non_ascii) || unicode_allowed))
		{
			print_unformatted(str);
			return;
		}
		const auto real_tabs_allowed = allow_literal_whitespace && real_tabs_in_strings_allowed();

		// determine if this should be a multi-line string (triple-quotes)
		const auto multi_line = allow_literal_whitespace	 //
							 && allow_multi_line			 //
							 && multi_line_strings_allowed() //
							 && !!(traits & formatted_string_traits::line_breaks);

		// the parser trims a newline immediately following the opening delimiter of a multi-line string
		const auto leading_newline = multi_line && str[0] == '\n';

		// determine if this should be a literal string (single-quotes with no escaping)
		// (three or more consecutive single-quotes can't appear in a multi-line literal string)
		const auto literal = literal_strings_allowed()										  //
						  && !(traits & formatted_string_traits::control_chars)				  //
						  && (!(traits & formatted_string_traits::single_quotes)			  //
							  || (multi_line && str.find("'''"sv) == std::string_view::npos)) //
						  && (!(traits & formatted_string_traits::tabs) || real_tabs_allowed) //
						  && (!(traits & formatted_string_traits::line_breaks) || multi_line) //
						  && (!(traits & formatted_string_traits::non_ascii) || unicode_allowed);

		// literal strings (single quotes, no escape codes)
		if (literal)
		{
			if (!multi_line)
			{
				buffer_->write_quoted(str, '\'');
				naked_newline_ = false;
				return;
			}

			print_unformatted("'''"sv);
			if (leading_newline)
				print_unformatted('\n');
			print_unformatted(str);
			print_unformatted("'''"sv);
			return;
		}

		// anything from here down is a non-literal string, so requires iteration and escaping.
		const auto quot = multi_line ? R"(""")"sv : R"(")"sv;
		print_unformatted(quot);
		if (leading_newline)
			print_unformatted('\n');

		if (!(traits & formatted_string_traits::non_ascii))
			TOML_ANON_NAMESPACE::print_escaped_ascii(*buffer_, str, real_tabs_allowed, multi_line);
		else
			TOML_ANON_NAMESPACE::print_escaped_unicode(*buffer_,
													   str,
													   real_tabs_allowed,
													   multi_line,
													   unicode_allowed,
													   dialect);

		print_unformatted(quot);
	}

	TOML_EXTERNAL_LINKAGE
	void formatter::print(const value<std::string>& val)
	{
		print_string(val.get());
	}

	TOML_EXTERNAL_LINKAGE
	void formatter::print(const value<int64_t>& val)
	{
		char buf[2u + (sizeof(int64_t) * CHAR_BIT)]; // "0b" and the digits
		char* const end = buf + sizeof(buf);
		char* begin		= end;
		TOML_ANON_NAMESPACE::for_each_integer_char(val, int_format_mask_, [&](char c) noexcept { *--begin = c; });
		print_unformatted(std::string_view{ begin, static_cast<size_t>(end - begin) });
	}

	TOML_EXTERNAL_LINKAGE
	void formatter::print(const value<double>& val)
	{
		std::string_view inf_nan;
		switch (fpclassify(*val))
		{
			case fp_class::neg_inf: inf_nan = constants_->float_neg_inf; break;
			case fp_class::pos_inf: inf_nan = constants_->float_pos_inf; break;
			case fp_class::nan: inf_nan = constants_->float_nan; break;
			case fp_class::ok:
			{
				char buf[32];
				const auto end = TOML_ANON_NAMESPACE::write_float(buf, *val, relaxed_float_precision(), false);
				print_unformatted(std::string_view{ buf, static_cast<size_t>(end - buf) });
				return;
			}
			default: TOML_UNREACHABLE;
		}

		const bool quoted = !!(config_.flags & format_flags::quote_infinities_and_nans);
		if (quoted)
			print_unformatted('"');
		print_unformatted(inf_nan);
		if (quoted)
			print_unformatted('"');
	}

	TOML_EXTERNAL_LINKAGE
	void formatter::print(const value<bool>& val)
	{
		print_unformatted(*val ? constants_->bool_true : constants_->bool_false);
	}

	TOML_EXTERNAL_LINKAGE
	void formatter::print(const value<date>& val)
	{
		char buf[64];
		const auto end = TOML_ANON_NAMESPACE::write_date(buf + 1, *val);
		print_unformatted(TOML_ANON_NAMESPACE::quote_date_or_time(buf, end, config_.flags));
	}

	TOML_EXTERNAL_LINKAGE
	void formatter::print(const value<time>& val)
	{
		char buf[64];
		const auto end = TOML_ANON_NAMESPACE::write_time(buf + 1, *val);
		print_unformatted(TOML_ANON_NAMESPACE::quote_date_or_time(buf, end, config_.flags));
	}

	TOML_EXTERNAL_LINKAGE
	void formatter::print(const value<date_time>& val)
	{
		char buf[64];
		const auto end = TOML_ANON_NAMESPACE::write_date_time(buf + 1, *val);
		print_unformatted(TOML_ANON_NAMESPACE::quote_date_or_time(buf, end, config_.flags));
	}

	TOML_EXTERNAL_LINKAGE
	void formatter::print_value(const node& val_node, node_type type)
	{
		TOML_ASSUME(type > node_type::array);
		switch (type)
		{
			case node_type::string: print(static_cast<const value<std::string>&>(val_node)); break;
			case node_type::integer: print(static_cast<const value<int64_t>&>(val_node)); break;
			case node_type::floating_point: print(static_cast<const value<double>&>(val_node)); break;
			case node_type::boolean: print(static_cast<const value<bool>&>(val_node)); break;
			case node_type::date: print(static_cast<const value<date>&>(val_node)); break;
			case node_type::time: print(static_cast<const value<time>&>(val_node)); break;
			case node_type::date_time: print(static_cast<const value<date_time>&>(val_node)); break;
			default: TOML_UNREACHABLE;
		}
	}

#if TOML_ENABLE_PARSER && !TOML_EXCEPTIONS

	TOML_EXTERNAL_LINKAGE
	bool formatter::dump_failed_parse_result()
	{
		if (!result_ || *result_)
			return false;

		stream() << result_->error();
		return true;
	}

#else

	TOML_EXTERNAL_LINKAGE
	TOML_ATTR(const)
	bool formatter::dump_failed_parse_result()
	{
		return false;
	}

#endif
}
TOML_IMPL_NAMESPACE_END;

#include "header_end.hpp"
#endif // TOML_ENABLE_FORMATTERS
