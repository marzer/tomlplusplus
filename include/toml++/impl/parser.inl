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
#if TOML_ENABLE_PARSER

#include "parser.hpp"
#include "std_optional.hpp"
#include "source_region.hpp"
#include "parse_error.hpp"
#include "date_time.hpp"
#include "value.hpp"
#include "array.hpp"
#include "table.hpp"
#include "unicode.inl"
#include "simd.hpp"
TOML_DISABLE_WARNINGS;
#include <istream>
#include <fstream>
#if TOML_FLOAT_CHARCONV
#include <charconv>
#endif
#include <cstdlib>
#include <exception>
TOML_ENABLE_WARNINGS;
#include "header_start.hpp"
TOML_DISABLE_MSVC_WARNING(4702);

//#---------------------------------------------------------------------------------------------------------------------
//# UTF8 STREAMS
//#---------------------------------------------------------------------------------------------------------------------

TOML_ANON_NAMESPACE_START
{
	TOML_INTERNAL_LINKAGE
	constexpr auto utf8_byte_order_mark = "\xEF\xBB\xBF"sv;

	TOML_INTERNAL_LINKAGE
	constexpr size_t utf8_byte_order_mark_length = utf8_byte_order_mark.length();

	class utf8_byte_stream
	{
	  private:
		static constexpr size_t block_size = 32u;

		std::istream* source_ = {};
#if TOML_COMPILER_HAS_EXCEPTIONS
		// rethrown where the error for a failed read would be reported
		std::exception_ptr failure_;

		TOML_PURE_INLINE_GETTER
		bool reached_end() const noexcept
		{
			return (source_->rdstate() & (std::istream::badbit | std::istream::eofbit)) == std::istream::eofbit;
		}
#endif

		// false if the stream call threw; the exception is kept in failure_
		template <typename Func>
		bool guarded([[maybe_unused]] bool end_is_failure, Func&& stream_call) noexcept(!TOML_COMPILER_HAS_EXCEPTIONS)
		{
#if TOML_COMPILER_HAS_EXCEPTIONS
			try
			{
				static_cast<Func&&>(stream_call)();
				return true;
			}
#if defined(__GLIBCXX__)
			// glibc cancels threads by unwinding with this, and aborts the process if it's swallowed
			catch (__cxxabiv1::__forced_unwind&)
			{
				throw;
			}
#endif
			catch (...)
			{
				if (!failure_ && (end_is_failure || !reached_end()))
					failure_ = std::current_exception();
				return false;
			}
#else
			static_cast<Func&&>(stream_call)();
			return true;
#endif
		}

		TOML_NODISCARD
		size_t read(char* dest, size_t num) noexcept(!TOML_COMPILER_HAS_EXCEPTIONS)
		{
			guarded(false, [&]() { source_->read(dest, static_cast<std::streamsize>(num)); });
			return static_cast<size_t>(source_->gcount());
		}

		TOML_NODISCARD
		std::istream::int_type peek() noexcept(!TOML_COMPILER_HAS_EXCEPTIONS)
		{
			auto next = std::istream::traits_type::eof();
			guarded(false, [&]() { next = source_->peek(); });
			return next;
		}

		// in_avail() can call the streambuf's showmanyc(), which may throw
		TOML_NODISCARD
		bool available(std::streamsize& held) noexcept(!TOML_COMPILER_HAS_EXCEPTIONS)
		{
			return guarded(true, [&]() { held = source_->rdbuf()->in_avail(); });
		}

		// the first block has room for a byte order mark, and the ones after it end at multiples of block_size
		TOML_CONST_GETTER
		static constexpr size_t rest_of_block(uint64_t offset) noexcept
		{
			return offset < utf8_byte_order_mark_length ? utf8_byte_order_mark_length - static_cast<size_t>(offset)
														: block_size - static_cast<size_t>(offset % block_size);
		}

	  public:
		TOML_NODISCARD_CTOR
		utf8_byte_stream() noexcept = default;

		TOML_NODISCARD_CTOR
		explicit utf8_byte_stream(std::istream& stream) noexcept //
			: source_{ &stream }
		{}

		TOML_PURE_INLINE_GETTER
		bool error() const noexcept
		{
			return !!(source_->rdstate() & std::istream::badbit);
		}

		TOML_PURE_INLINE_GETTER
		bool eof() const noexcept
		{
			return !!(source_->rdstate() & std::istream::eofbit);
		}

#if TOML_COMPILER_HAS_EXCEPTIONS

		void rethrow_failure() const
		{
			if (failure_)
				std::rethrow_exception(failure_);
		}

#endif

		// istream::read keeps nothing of a read the streambuf throws in, so this takes only what the stream holds,
		// or the rest of the block from one that holds nothing even after a peek
		TOML_NODISCARD
		TOML_ATTR(nonnull)
		size_t operator()(char* dest, size_t num, uint64_t offset) noexcept(!TOML_COMPILER_HAS_EXCEPTIONS)
		{
#if TOML_COMPILER_HAS_EXCEPTIONS
			if (failure_)
				return {};
#endif
			if (source_->good())
			{
				std::streamsize held = {};
				if (!available(held))
					return {};
				// msvc's peek returns 0 when the streambuf throws
				if (held <= 0 && (peek() == std::istream::traits_type::eof() || !source_->good() || !available(held)))
					return {};
				const auto limit = held > 0 ? held : static_cast<std::streamsize>(rest_of_block(offset));
				num				 = static_cast<size_t>(impl::min(static_cast<std::streamsize>(num), limit));
			}
			return read(dest, num);
		}
	};

	struct utf8_codepoint
	{
		char32_t value;
		char bytes[4];
		size_t count;

		TOML_PURE_INLINE_GETTER
		constexpr operator char32_t() const noexcept
		{
			return value;
		}
	};
	static_assert(std::is_trivially_default_constructible_v<utf8_codepoint>
				  && std::is_trivially_copyable_v<utf8_codepoint>);
	static_assert(std::is_standard_layout_v<utf8_codepoint>);

	struct lookahead_pos
	{
		uint64_t offset;
		size_t count;
		char32_t value;
	};

	TOML_INTERNAL_LINKAGE
	constexpr char32_t eof_mark = static_cast<char32_t>(0x110000u);

	TOML_INTERNAL_LINKAGE
	constexpr char32_t wall_mark = static_cast<char32_t>(0x110001u);

	enum class TOML_CLOSED_ENUM wall_kind : unsigned char
	{
		invalid,
		cut_sequence,
		zero_bytes,
		io_error
	};

	enum class TOML_CLOSED_FLAGS_ENUM run_class : unsigned char
	{
		comment		   = 1,
		basic_string   = 2,
		literal_string = 4,
		bare_key	   = 8
	};

	struct run_table
	{
		unsigned char classes[256];
	};

	TOML_CONST_GETTER
	TOML_INTERNAL_LINKAGE
	constexpr run_table make_run_table() noexcept
	{
		run_table table{};
		for (unsigned i = 0; i < 0x80u; i++)
		{
			const auto c	 = static_cast<char32_t>(i);
			unsigned classes = {};
			if (!impl::is_ascii_vertical_whitespace(c) && !impl::is_nontab_control_character(c))
			{
				classes |= static_cast<unsigned>(run_class::comment);
				if (c != U'"' && c != U'\\')
					classes |= static_cast<unsigned>(run_class::basic_string);
				if (c != U'\'')
					classes |= static_cast<unsigned>(run_class::literal_string);
			}
			if (impl::is_ascii_bare_key_character(c))
				classes |= static_cast<unsigned>(run_class::bare_key);
			table.classes[i] = static_cast<unsigned char>(classes);
		}
		for (unsigned i = 0x80u; i < 0x100u; i++)
			table.classes[i] = static_cast<unsigned char>(static_cast<unsigned>(run_class::comment)
														  | static_cast<unsigned>(run_class::basic_string)
														  | static_cast<unsigned>(run_class::literal_string));
		return table;
	}

	TOML_INTERNAL_LINKAGE
	constexpr run_table run_bytes = make_run_table();

	TOML_CONST_GETTER
	TOML_INTERNAL_LINKAGE
	constexpr uint64_t word_of(uint64_t byte) noexcept
	{
		return 0x0101010101010101ull * byte;
	}

	TOML_CONST_GETTER
	TOML_INTERNAL_LINKAGE
	constexpr size_t count_high_bits(uint64_t bits) noexcept
	{
		return static_cast<size_t>(((bits >> 7) * word_of(1u)) >> 56);
	}

	// for words of ascii bytes: the bytes equal to c, as their high bits
	TOML_CONST_GETTER
	TOML_INTERNAL_LINKAGE
	constexpr uint64_t bytes_equal(uint64_t ascii, unsigned c) noexcept
	{
		return ~((ascii ^ word_of(c)) + word_of(0x7Fu)) & word_high_bits;
	}

	// the bytes of a word that end a comment or string run, as their high bits
	template <run_class Class>
	TOML_CONST_GETTER
	TOML_INTERNAL_LINKAGE
	constexpr uint64_t run_stops(uint64_t word) noexcept
	{
		const auto ascii = word & ~word_high_bits;
		auto delimiters	 = bytes_equal(ascii, 0x7Fu);
		if constexpr (Class == run_class::basic_string)
			delimiters |= bytes_equal(ascii, '"') | bytes_equal(ascii, '\\');
		if constexpr (Class == run_class::literal_string)
			delimiters |= bytes_equal(ascii, '\'');
		const auto controls = ~((ascii + word_of(0x60u)) | word | bytes_equal(ascii, '\t')) & word_high_bits;
		return controls | (delimiters & ~word);
	}

#if TOML_HAS_SSE2

	TOML_CONST_GETTER
	TOML_INTERNAL_LINKAGE
	constexpr unsigned count_bits(unsigned bits) noexcept
	{
		bits = bits - ((bits >> 1) & 0x55555555u);
		bits = (bits & 0x33333333u) + ((bits >> 2) & 0x33333333u);
		return (((bits + (bits >> 4)) & 0x0F0F0F0Fu) * 0x01010101u) >> 24;
	}

	// the bytes of a block that end a comment or string run and the bytes that are not ascii, as a movemask
	template <run_class Class>
	TOML_NODISCARD
	TOML_INTERNAL_LINKAGE
	unsigned run_stops_and_non_ascii(__m128i bytes) noexcept
	{
		const auto equal = [&](char c) noexcept { return _mm_cmpeq_epi8(bytes, _mm_set1_epi8(c)); };

		// bytes from 0x80 compare as negative
		const auto controls = _mm_andnot_si128(equal('\t'), _mm_cmplt_epi8(bytes, _mm_set1_epi8(0x20)));
		auto stops			= _mm_or_si128(controls, equal(0x7F));
		if constexpr (Class == run_class::basic_string)
			stops = _mm_or_si128(stops, _mm_or_si128(equal('"'), equal('\\')));
		if constexpr (Class == run_class::literal_string)
			stops = _mm_or_si128(stops, equal('\''));
		return static_cast<unsigned>(_mm_movemask_epi8(stops));
	}

	// the bytes of a block that end an ascii bare key, as a movemask
	TOML_NODISCARD
	TOML_INTERNAL_LINKAGE
	unsigned bare_key_stops(__m128i bytes) noexcept
	{
		const auto equal	= [](__m128i block, char c) noexcept { return _mm_cmpeq_epi8(block, _mm_set1_epi8(c)); };
		const auto in_range = [](__m128i block, char first, char last) noexcept
		{
			return _mm_and_si128(_mm_cmpgt_epi8(block, _mm_set1_epi8(static_cast<char>(first - 1))),
								 _mm_cmplt_epi8(block, _mm_set1_epi8(static_cast<char>(last + 1))));
		};

		const auto letters = in_range(_mm_or_si128(bytes, _mm_set1_epi8(0x20)), 'a', 'z');
		auto symbols	   = _mm_or_si128(equal(bytes, '-'), equal(bytes, '_'));
#if TOML_LANG_UNRELEASED // toml/issues/644 ('+' in bare keys)
		symbols = _mm_or_si128(symbols, equal(bytes, '+'));
#endif
		const auto allowed = _mm_or_si128(_mm_or_si128(letters, in_range(bytes, '0', '9')), symbols);
		return static_cast<unsigned>(_mm_movemask_epi8(allowed)) ^ 0xFFFFu;
	}

#endif

	// the transitions of utf8_decoder, packed so that a step is a load and a shift. a state is the shift that extracts
	// the next one
	struct utf8_steps
	{
		static constexpr unsigned state_bits = 6;
		static constexpr uint64_t state_mask = 63;
		static constexpr uint64_t error		 = state_bits;

		uint64_t steps[256];

		TOML_PURE_INLINE_GETTER
		constexpr uint64_t next(uint64_t state, char byte) const noexcept
		{
			return (steps[static_cast<unsigned char>(byte)] >> state) & state_mask;
		}
	};

	TOML_CONST_GETTER
	TOML_INTERNAL_LINKAGE
	constexpr utf8_steps make_utf8_steps() noexcept
	{
		// the decoder numbers its states in multiples of the number of byte types, and 12 is an error
		constexpr unsigned types	   = 12;
		constexpr unsigned states	   = 9;
		constexpr auto& decoder_states = impl::utf8_decoder::state_table;

		utf8_steps table{};
		for (unsigned byte = 0; byte < 256u; byte++)
		{
			for (unsigned state = 0; state < states; state++)
			{
				const uint64_t next = decoder_states[256u + (state * types) + decoder_states[byte]] / types;
				table.steps[byte] |= (next * utf8_steps::state_bits) << (state * utf8_steps::state_bits);
			}
		}
		return table;
	}

	TOML_INTERNAL_LINKAGE
	constexpr utf8_steps utf8_bytes = make_utf8_steps();

	struct run_span
	{
		const char* data;
		size_t length;
		size_t continuation;
	};

	class source_reader
	{
	  private:
		static constexpr uint64_t no_offset	   = static_cast<uint64_t>(-1);
		static constexpr size_t string_chunk   = 4096;
		static constexpr size_t initial_window = 256;

		// pos_, valid_ and filled_ index data_; base_, line_start_, wall_ and kept_ are offsets into the document,
		// 64-bit because a stream can outgrow size_t
		utf8_codepoint current_ = {};
		const char* data_		= {};
		size_t pos_				= {};
		size_t valid_			= {};
		size_t filled_			= {};
		uint64_t base_			= {};
		uint64_t line_start_	= {};
		size_t continuation_	= {};
		uint64_t wall_			= no_offset;
		uint64_t kept_			= no_offset;
		source_index line_		= 1;
		source_index lf_column_ = {};
		wall_kind wall_kind_	= {};
		bool ended_				= {};
		utf8_byte_stream stream_;
		std::unique_ptr<char[]> window_;
		size_t capacity_ = {};
		source_path_ptr source_path_;

		template <typename String>
		TOML_NODISCARD
		static source_path_ptr make_source_path(String&& source_path)
		{
			if (source_path.empty())
				return {};
			return std::make_shared<const std::string>(static_cast<String&&>(source_path));
		}

		void set_wall(wall_kind kind) noexcept
		{
			wall_	   = base_ + valid_;
			wall_kind_ = kind;
		}

		// returns the start of a character that has only valid ones before it, near the limit or the first invalid one
		TOML_PURE_GETTER
		size_t skip_valid_blocks(size_t limit) const noexcept
		{
			static constexpr size_t block_length = 16;

			auto i		   = valid_;
			uint64_t state = {};
			for (; limit - i >= block_length; i += block_length)
			{
				if (!state && ascii_length(data_ + i, block_length) == block_length)
					continue;

				auto next = state;
				for (size_t k = 0; k < block_length; k++)
					next = utf8_bytes.next(next, data_[i + k]);
				if TOML_UNLIKELY(next == utf8_steps::error)
					break;
				state = next;
			}

			// go back to the start of a character that the last block cut
			if (state)
			{
				do
					i--;
				while ((static_cast<unsigned char>(data_[i]) & 0xC0u) == 0x80u);
			}
			return i;
		}

		void validate(size_t limit) noexcept
		{
			auto i = skip_valid_blocks(limit);
			while (i < limit)
			{
				i += ascii_length(data_ + i, limit - i);
				if (i == limit)
					break;

				impl::utf8_decoder decoder;
				auto end = i;
				do
				{
					if (end == filled_)
					{
						valid_ = i;
						return;
					}
					decoder(data_[end++]);
					if (decoder.error())
					{
						valid_ = i;
						set_wall(wall_kind::invalid);
						return;
					}
				}
				while (!decoder.has_codepoint());
				i = end;
			}
			valid_ = i;
		}

		void make_room()
		{
			const auto begin = static_cast<size_t>(impl::min(base_ + pos_, kept_) - base_);
			const auto live	 = filled_ - begin;
			auto capacity	 = capacity_;
			while (live > capacity / 2u)
				capacity *= 2u;
			if (!begin && capacity == capacity_)
				return;

#ifdef NDEBUG
			const bool move = capacity != capacity_;
#else
			// moving the window on every compaction lets asan catch a pointer kept into the old one
			const bool move = true;
#endif
			if (move)
			{
				std::unique_ptr<char[]> window{ new char[capacity] };
				std::memcpy(window.get(), window_.get() + begin, live);
				window_	  = std::move(window);
				capacity_ = capacity;
			}
			else
				std::memmove(window_.get(), window_.get() + begin, live);

			data_ = window_.get();
			base_ += begin;
			valid_ -= begin;
			filled_ -= begin;
			pos_ -= begin;
		}

		TOML_NEVER_INLINE
		void extend() noexcept(!TOML_COMPILER_HAS_EXCEPTIONS)
		{
			if (!window_)
			{
				const auto limit = filled_ - valid_ > string_chunk ? valid_ + string_chunk : filled_;
				validate(limit);
				if (wall_ == no_offset && valid_ < limit)
					set_wall(wall_kind::cut_sequence);
				return;
			}

			make_room();
			TOML_ASSERT_ASSUME(filled_ < capacity_);
			const auto got = stream_(window_.get() + filled_, capacity_ - filled_, base_ + filled_);
			filled_ += got;
			validate(filled_);
			if (wall_ != no_offset)
				return;
			if (got && !stream_.error())
				return;

			// v3 lets badbit and eofbit together mean the end, except in the first three bytes
			const auto length	= base_ + filled_;
			const bool at_start = !current_.count && length && length < utf8_byte_order_mark_length;
			if (got || !stream_.eof() || (at_start && stream_.error()))
				set_wall(length ? wall_kind::io_error : wall_kind::zero_bytes);
			else if (valid_ < filled_)
				set_wall(wall_kind::cut_sequence);
			else
				ended_ = true;
		}

		TOML_NODISCARD
		bool ensure(uint64_t at) noexcept(!TOML_COMPILER_HAS_EXCEPTIONS)
		{
			while (at >= base_ + valid_)
			{
				if (at >= wall_ || (ended_ && valid_ == filled_))
					return false;
				extend();
			}
			return true;
		}

		TOML_NODISCARD
		size_t decode(size_t i, char32_t& value) const noexcept
		{
			const auto lead = static_cast<unsigned char>(data_[i]);
			if (lead < 0x80u)
			{
				value = lead;
				return 1u;
			}
			const size_t count = lead < 0xE0u ? 2u : (lead < 0xF0u ? 3u : 4u);
			uint_least32_t cp  = lead & (0x7Fu >> count);
			for (size_t k = 1; k < count; k++)
				cp = (cp << 6) | (static_cast<unsigned char>(data_[i + k]) & 0x3Fu);
			value = static_cast<char32_t>(cp);
			return count;
		}

		TOML_NODISCARD
		const utf8_codepoint* land() noexcept(!TOML_COMPILER_HAS_EXCEPTIONS)
		{
			if (pos_ < valid_)
			{
				const auto byte = static_cast<unsigned char>(data_[pos_]);
				if TOML_LIKELY(byte < 0x80u)
				{
					current_.value	  = byte;
					current_.bytes[0] = data_[pos_];
					current_.count	  = 1u;
					return &current_;
				}
			}
			return land_slow();
		}

		TOML_NEVER_INLINE
		const utf8_codepoint* land_slow() noexcept(!TOML_COMPILER_HAS_EXCEPTIONS)
		{
			if (!ensure(base_ + pos_))
				return nullptr;

			current_.count = decode(pos_, current_.value);
			std::memcpy(current_.bytes, data_ + pos_, current_.count);
			return &current_;
		}

		TOML_NEVER_INLINE
		void step_slow(lookahead_pos& la) noexcept(!TOML_COMPILER_HAS_EXCEPTIONS)
		{
			if (!ensure(la.offset))
			{
				la.value = la.offset == wall_ ? wall_mark : eof_mark;
				la.count = {};
				return;
			}
			la.count = decode(static_cast<size_t>(la.offset - base_), la.value);
		}

	  public:
		template <typename String>
		TOML_NODISCARD_CTOR
		source_reader(std::string_view doc, String&& source_path) //
			: data_{ doc.data() },
			  filled_{ doc.length() },
			  ended_{ true },
			  source_path_{ make_source_path(static_cast<String&&>(source_path)) }
		{}

#if TOML_HAS_CHAR8

		template <typename String>
		TOML_NODISCARD_CTOR
		source_reader(std::u8string_view doc, String&& source_path) //
			: source_reader{ std::string_view{ reinterpret_cast<const char*>(doc.data()), doc.length() },
							 static_cast<String&&>(source_path) }
		{}

#endif

		template <typename String>
		TOML_NODISCARD_CTOR
		source_reader(std::istream& doc, String&& source_path) //
			: stream_{ doc },
			  window_{ new char[initial_window] },
			  capacity_{ initial_window },
			  source_path_{ make_source_path(static_cast<String&&>(source_path)) }
		{
			data_ = window_.get();
		}

		TOML_PURE_INLINE_GETTER
		const source_path_ptr& source_path() const noexcept
		{
			return source_path_;
		}

		// the wall is the first byte that can't be read: invalid utf-8, a cut sequence or a failed read
		TOML_PURE_INLINE_GETTER
		bool at_wall() const noexcept
		{
			return base_ + pos_ == wall_;
		}

		TOML_PURE_GETTER
		const char* wall_reason() const noexcept
		{
			TOML_ASSERT(at_wall());

			if (wall_kind_ == wall_kind::invalid)
				return "Encountered invalid UTF-8 sequence";
			if (wall_kind_ == wall_kind::cut_sequence)
				return "Encountered end-of-file during incomplete UTF-8 code point sequence";
			if (wall_kind_ == wall_kind::zero_bytes)
				return "Reading from the underlying stream failed - zero bytes read";
			return "An I/O error occurred while reading from the underlying stream";
		}

#if TOML_COMPILER_HAS_EXCEPTIONS

		void rethrow_stream_failure() const
		{
			if (wall_kind_ == wall_kind::zero_bytes || wall_kind_ == wall_kind::io_error)
				stream_.rethrow_failure();
		}

#endif

		TOML_PURE_INLINE_GETTER
		source_position position() const noexcept
		{
			return { line_, static_cast<source_index>(base_ + pos_ - line_start_ - continuation_ + 1u) };
		}

		TOML_PURE_GETTER
		source_position eof_anchor() const noexcept
		{
			const auto at = base_ + pos_;
			if (!at)
				return { 1, 1 };
			if (at == line_start_)
				return { line_ - 1u, lf_column_ };
			return { line_, static_cast<source_index>(at - line_start_ - continuation_) };
		}

		TOML_PURE_INLINE_GETTER
		lookahead_pos lookahead() const noexcept
		{
			return { base_ + pos_, current_.count, current_.value };
		}

		TOML_NODISCARD
		const utf8_codepoint* first() noexcept(!TOML_COMPILER_HAS_EXCEPTIONS)
		{
			static constexpr auto bom = utf8_byte_order_mark_length;
			if (ensure(bom - 1u) && std::memcmp(utf8_byte_order_mark.data(), data_, bom) == 0)
			{
				// offsets start after the mark, so base_ wraps until the window moves
				pos_ = bom;
				base_ -= bom;
				if (wall_ != no_offset)
					wall_ -= bom;
			}
			return land_slow();
		}

		TOML_NODISCARD
		const utf8_codepoint* next() noexcept(!TOML_COMPILER_HAS_EXCEPTIONS)
		{
			if (current_.value == U'\n')
			{
				lf_column_ = position().column;
				line_++;
				line_start_	  = base_ + pos_ + 1u;
				continuation_ = {};
			}
			else
				continuation_ += current_.count - 1u;
			pos_ += current_.count;
			return land();
		}

		template <run_class Class>
		TOML_NODISCARD
		run_span run() const noexcept
		{
			static constexpr auto mask		= static_cast<unsigned>(Class);
			static constexpr bool non_ascii = (run_bytes.classes[0x80u] & mask) != 0u;
			TOML_ASSERT(pos_ < valid_);

			auto end			= pos_ + current_.count;
			size_t continuation = current_.count - 1u;
			if constexpr (non_ascii)
			{
#if TOML_HAS_SSE2
				while (valid_ - end >= 16u)
				{
					const auto bytes = _mm_loadu_si128(reinterpret_cast<const __m128i*>(data_ + end));
					if (const auto found = run_stops_and_non_ascii<Class>(bytes))
					{
						const auto high_bits = static_cast<unsigned>(_mm_movemask_epi8(bytes));
						const auto stops	 = found & ~high_bits;
						if (high_bits)
						{
							auto continuations = static_cast<unsigned>(
								_mm_movemask_epi8(_mm_cmplt_epi8(bytes, _mm_set1_epi8(static_cast<char>(-64)))));
							if (stops)
								continuations &= (stops & (~stops + 1u)) - 1u;
							continuation += count_bits(continuations);
						}
						if (stops)
							return { data_ + pos_, end + trailing_zeros(stops) - pos_, continuation };
					}
					end += 16u;
				}
#endif
				while (valid_ - end >= 8u)
				{
					const auto word	   = load_word(data_ + end);
					const auto stops   = run_stops<Class>(word);
					auto continuations = word & ~(word << 1) & word_high_bits;
					if (stops)
					{
						continuations &= (stops & (~stops + 1u)) - 1u;
						return { data_ + pos_,
								 end + (trailing_zeros(stops) / 8u) - pos_,
								 continuation + count_high_bits(continuations) };
					}
					continuation += count_high_bits(continuations);
					end += 8u;
				}
			}
#if TOML_HAS_SSE2
			else
			{
				static_assert(Class == run_class::bare_key);
				while (valid_ - end >= 16u)
				{
					const auto stops = bare_key_stops(_mm_loadu_si128(reinterpret_cast<const __m128i*>(data_ + end)));
					if (stops)
						return { data_ + pos_, end + trailing_zeros(stops) - pos_, continuation };
					end += 16u;
				}
			}
#endif
			while (end < valid_)
			{
				const auto byte = static_cast<unsigned char>(data_[end]);
				if (!(run_bytes.classes[byte] & mask))
					break;
				continuation += non_ascii && (byte & 0xC0u) == 0x80u;
				end++;
			}
			return { data_ + pos_, end - pos_, continuation };
		}

		// the current character, which must be ascii and not a line feed, and the spaces and tabs after it
		TOML_NODISCARD
		run_span run_with_blanks() const noexcept
		{
			TOML_ASSERT(current_.value < 0x80u);
			auto end = pos_ + 1u;
			while (end < valid_ && (data_[end] == ' ' || data_[end] == '\t'))
				end++;
			return { data_ + pos_, end - pos_, 0u };
		}

		// keeps the bytes from the current one on until take_kept()
		void keep() noexcept
		{
			kept_ = base_ + pos_;
		}

		// the bytes from the call to keep() up to the current one, valid until the next one is read
		TOML_NODISCARD
		std::string_view take_kept() noexcept
		{
			TOML_ASSERT(kept_ != no_offset);
			const auto begin = static_cast<size_t>(kept_ - base_);
			kept_			 = no_offset;
			return { data_ + begin, pos_ - begin };
		}

		// the bytes from the current one on that are read and known to be valid utf-8
		TOML_PURE_INLINE_GETTER
		std::string_view buffered() const noexcept
		{
			return { data_ + pos_, valid_ - pos_ };
		}

		// how much of the document is in memory, valid or not
		TOML_PURE_INLINE_GETTER
		size_t loaded() const noexcept
		{
			return filled_;
		}

		// the next length bytes, which must be ascii and buffered
		TOML_NODISCARD
		run_span ascii_run(size_t length) const noexcept
		{
			TOML_ASSERT(length <= valid_ - pos_);
			return { data_ + pos_, length, 0u };
		}

		TOML_NODISCARD
		const utf8_codepoint* skip(const run_span& span) noexcept(!TOML_COMPILER_HAS_EXCEPTIONS)
		{
			TOML_ASSERT(span.data == data_ + pos_);
			TOML_ASSERT(span.length >= current_.count);
#ifndef NDEBUG
			size_t continuation = {};
			for (size_t i = pos_, end = pos_ + span.length; i < end;)
			{
				char32_t value	 = {};
				const auto count = decode(i, value);
				TOML_ASSERT(value != U'\n');
				continuation += count - 1u;
				i += count;
				TOML_ASSERT(i <= end);
			}
			TOML_ASSERT(continuation == span.continuation);
#endif
			continuation_ += span.continuation;
			pos_ += span.length;
			return land();
		}

		void step(lookahead_pos& la) noexcept(!TOML_COMPILER_HAS_EXCEPTIONS)
		{
			la.offset += la.count;
			const auto at = static_cast<size_t>(la.offset - base_);
			if (at < valid_)
			{
				const auto byte = static_cast<unsigned char>(data_[at]);
				if (byte < 0x80u)
				{
					la.value = byte;
					la.count = 1u;
					return;
				}
			}
			step_slow(la);
		}
	};
}
TOML_ANON_NAMESPACE_END;

//#---------------------------------------------------------------------------------------------------------------------
//# PARSER INTERNAL IMPLEMENTATION
//#---------------------------------------------------------------------------------------------------------------------

#if TOML_EXCEPTIONS
#define TOML_RETURNS_BY_THROWING [[noreturn]]
#else
#define TOML_RETURNS_BY_THROWING
#endif

TOML_ANON_NAMESPACE_START
{
	template <typename... T>
	TOML_CONST_GETTER
	TOML_INTERNAL_LINKAGE
	constexpr bool is_match(char32_t codepoint, T... vals) noexcept
	{
		static_assert((std::is_same_v<char32_t, T> && ...));
		return ((codepoint == vals) || ...);
	}

	template <uint64_t>
	struct parse_integer_traits;
	template <>
	struct parse_integer_traits<2>
	{
		static constexpr auto scope_qualifier  = "binary integer"sv;
		static constexpr auto digit_name	   = "binary digit"sv;
		static constexpr auto is_digit		   = impl::is_binary_digit;
		static constexpr auto is_signed		   = false;
		static constexpr auto max_digits	   = 63;
		static constexpr auto prefix_codepoint = U'b';
		static constexpr auto prefix		   = "b"sv;
		static constexpr auto full_prefix	   = "0b"sv;
	};
	template <>
	struct parse_integer_traits<8>
	{
		static constexpr auto scope_qualifier  = "octal integer"sv;
		static constexpr auto digit_name	   = "octal digit"sv;
		static constexpr auto is_digit		   = impl::is_octal_digit;
		static constexpr auto is_signed		   = false;
		static constexpr auto max_digits	   = 21; // strlen("777777777777777777777")
		static constexpr auto prefix_codepoint = U'o';
		static constexpr auto prefix		   = "o"sv;
		static constexpr auto full_prefix	   = "0o"sv;
	};
	template <>
	struct parse_integer_traits<10>
	{
		static constexpr auto scope_qualifier = "decimal integer"sv;
		static constexpr auto digit_name	  = "decimal digit"sv;
		static constexpr auto is_digit		  = impl::is_decimal_digit;
		static constexpr auto is_signed		  = true;
		static constexpr auto max_digits	  = 19; // strlen("9223372036854775807")
		static constexpr auto full_prefix	  = ""sv;
	};
	template <>
	struct parse_integer_traits<16>
	{
		static constexpr auto scope_qualifier  = "hexadecimal integer"sv;
		static constexpr auto digit_name	   = "hexadecimal digit"sv;
		static constexpr auto is_digit		   = impl::is_hexadecimal_digit;
		static constexpr auto is_signed		   = false;
		static constexpr auto max_digits	   = 16; // strlen("7FFFFFFFFFFFFFFF")
		static constexpr auto prefix_codepoint = U'x';
		static constexpr auto prefix		   = "x"sv;
		static constexpr auto full_prefix	   = "0x"sv;
	};

	// false if the value doesn't fit in an int64_t
	template <uint64_t Base>
	TOML_NODISCARD
	TOML_INTERNAL_LINKAGE
	bool digits_to_int64(std::string_view digits, bool negative, int64_t& result) noexcept
	{
		using traits = parse_integer_traits<Base>;

		const auto leading_zeroes = digits.find_first_not_of('0');
		digits.remove_prefix(leading_zeroes == std::string_view::npos ? digits.length() : leading_zeroes);
		if TOML_UNLIKELY(digits.length() > static_cast<size_t>(traits::max_digits))
			return false;

		uint64_t magnitude = {};
		for (const char digit : digits)
		{
			if constexpr (Base == 16)
				magnitude = (magnitude * Base) + impl::hex_to_dec(digit);
			else
				magnitude = (magnitude * Base) + static_cast<uint64_t>(digit - '0');
		}

		static constexpr auto i64_max = static_cast<uint64_t>((std::numeric_limits<int64_t>::max)());
		if TOML_UNLIKELY(magnitude > i64_max + (negative ? 1u : 0u))
			return false;

		if (!negative)
			result = static_cast<int64_t>(magnitude);
		else if (magnitude > i64_max)
			result = (std::numeric_limits<int64_t>::min)();
		else
			result = -static_cast<int64_t>(magnitude);
		return true;
	}

	TOML_CONST_GETTER
	TOML_INTERNAL_LINKAGE
	constexpr uint32_t days_in_month(uint32_t year, uint32_t month) noexcept
	{
		if (month == 2u)
			return (year % 4u == 0u) && ((year % 100u != 0u) || (year % 400u == 0u)) ? 29u : 28u;
		return month == 4u || month == 6u || month == 9u || month == 11u ? 30u : 31u;
	}

	// 100 if the two characters at the index aren't both digits
	TOML_PURE_GETTER
	TOML_INTERNAL_LINKAGE
	uint32_t read_two_digits(std::string_view text, size_t index) noexcept
	{
		const auto tens = static_cast<uint32_t>(static_cast<unsigned char>(text[index])) - uint32_t{ '0' };
		const auto ones = static_cast<uint32_t>(static_cast<unsigned char>(text[index + 1u])) - uint32_t{ '0' };
		return tens < 10u && ones < 10u ? (tens * 10u) + ones : 100u;
	}

	// the read_plain functions remove what they read from the start of the text.
	// they return false for anything malformed or unusual, which the parser then reads again to find the error

	TOML_NODISCARD
	TOML_INTERNAL_LINKAGE
	bool read_plain_date(std::string_view & text, date & result) noexcept
	{
		static constexpr size_t length = 10; // YYYY-MM-DD
		if (text.length() < length || text[4] != '-' || text[7] != '-')
			return false;

		const auto century		   = read_two_digits(text, 0u);
		const auto year_of_century = read_two_digits(text, 2u);
		const auto month		   = read_two_digits(text, 5u);
		const auto day			   = read_two_digits(text, 8u);
		const auto year			   = (century * 100u) + year_of_century;
		if (century > 99u || year_of_century > 99u || !month || month > 12u || !day || day > days_in_month(year, month))
			return false;

		text.remove_prefix(length);
		result = date{ year, month, day };
		return true;
	}

	TOML_NODISCARD
	TOML_INTERNAL_LINKAGE
	bool read_plain_time(std::string_view & text, time & result) noexcept
	{
		static constexpr size_t length = 8; // HH:MM:SS
		if (text.length() < length || text[2] != ':' || text[5] != ':')
			return false;

		// a leap second is only valid in some minutes, so it counts as unusual
		const auto hour	  = read_two_digits(text, 0u);
		const auto minute = read_two_digits(text, 3u);
		const auto second = read_two_digits(text, 6u);
		if (hour > 23u || minute > 59u || second > 59u)
			return false;
		text.remove_prefix(length);

		uint32_t nanosecond = {};
		if (!text.empty() && text[0] == '.')
		{
			uint32_t place_value = 100'000'000u;
			size_t i			 = 1;
			for (; i < text.length() && impl::is_decimal_digit(static_cast<unsigned char>(text[i])); i++)
			{
				nanosecond += static_cast<uint32_t>(text[i] - '0') * place_value;
				place_value /= 10u;
			}
			if (i == 1u)
				return false;
			text.remove_prefix(i);
		}

		result = time{ hour, minute, second, nanosecond };
		return true;
	}

	TOML_NODISCARD
	TOML_INTERNAL_LINKAGE
	bool read_plain_offset(std::string_view & text, time_offset & result) noexcept
	{
		if (!text.empty() && (text[0] == 'Z' || text[0] == 'z'))
		{
			text.remove_prefix(1u);
			return true;
		}

		static constexpr size_t length = 6; // +HH:MM
		if (text.length() < length || (text[0] != '+' && text[0] != '-') || text[3] != ':')
			return false;

		const auto hour	  = read_two_digits(text, 1u);
		const auto minute = read_two_digits(text, 4u);
		if (hour > 23u || minute > 59u)
			return false;

		const auto minutes = static_cast<int>((hour * 60u) + minute);
		result.minutes	   = static_cast<decltype(result.minutes)>(text[0] == '-' ? -minutes : minutes);
		text.remove_prefix(length);
		return true;
	}

	TOML_NODISCARD
	TOML_INTERNAL_LINKAGE
	impl::node_ptr read_plain_date_or_time(std::string_view & text)
	{
		time time_part;
		if (read_plain_time(text, time_part))
			return impl::node_ptr{ new value{ time_part } };

		date date_part;
		if (!read_plain_date(text, date_part) || text.length() < 2u)
			return {};

		const bool has_time = text[0] == 'T' || text[0] == 't'
						   || (text[0] == ' ' && impl::is_decimal_digit(static_cast<unsigned char>(text[1])));
		if (!has_time)
			return impl::node_ptr{ new value{ date_part } };

		text.remove_prefix(1u);
		if (!read_plain_time(text, time_part))
			return {};

		time_offset offset{};
		if (read_plain_offset(text, offset))
			return impl::node_ptr{ new value{ date_time{ date_part, time_part, offset } } };
		return impl::node_ptr{ new value{ date_time{ date_part, time_part } } };
	}

	TOML_PURE_GETTER
	TOML_INTERNAL_LINKAGE
	std::string_view to_sv(node_type val) noexcept
	{
		return impl::node_type_friendly_names[impl::unwrap_enum(val)];
	}

	TOML_PURE_GETTER
	TOML_INTERNAL_LINKAGE
	std::string_view to_sv(const std::string& str) noexcept
	{
		return std::string_view{ str };
	}

	TOML_CONST_GETTER
	TOML_INTERNAL_LINKAGE
	std::string_view to_sv(bool val) noexcept
	{
		return val ? "true"sv : "false"sv;
	}

	// code points would otherwise convert to bool
	TOML_INTERNAL_LINKAGE
	std::string_view to_sv(const utf8_codepoint&) = delete;
	TOML_INTERNAL_LINKAGE
	std::string_view to_sv(const utf8_codepoint*) = delete;

	// what the longest uint64_t takes
	TOML_INTERNAL_LINKAGE
	constexpr size_t max_decimal_digits = 20u;

	// writes the digits so that they stop at end, and returns where they start
	TOML_NODISCARD
	TOML_ATTR(nonnull)
	TOML_INTERNAL_LINKAGE
	char* write_decimal_digits(char* end, uint64_t val) noexcept
	{
		do
		{
			*--end = static_cast<char>('0' + (val % 10u));
			val /= 10u;
		}
		while (val);
		return end;
	}

	TOML_ATTR(nonnull)
	TOML_INTERNAL_LINKAGE
	void concatenate(char*& write_pos, const char*& buf_end, std::string_view text) noexcept
	{
		if TOML_UNLIKELY(write_pos >= buf_end)
			return;

		const auto max_chars = static_cast<size_t>(buf_end - write_pos);
		auto len			 = max_chars < text.length() ? max_chars : text.length();

		// don't split a code point when truncating
		while (len && len < text.length() && (static_cast<unsigned char>(text[len]) & 0xC0u) == 0x80u)
			len--;

		std::memcpy(write_pos, text.data(), len);
		write_pos += len;

		// text after a cut would make the message look complete
		if (len < text.length())
			buf_end = write_pos;
	}

	TOML_ATTR(nonnull)
	TOML_INTERNAL_LINKAGE
	void concatenate(char*& write_pos, const char*& buf_end, uint64_t magnitude) noexcept
	{
		char text[max_decimal_digits];
		char* const text_end		 = text + sizeof(text);
		const char* const text_begin = write_decimal_digits(text_end, magnitude);
		concatenate(write_pos, buf_end, std::string_view{ text_begin, static_cast<size_t>(text_end - text_begin) });
	}

	TOML_ATTR(nonnull)
	TOML_INTERNAL_LINKAGE
	void concatenate(char*& write_pos, const char*& buf_end, const utf8_codepoint& cp) noexcept
	{
		if (cp.value <= U'\x1F')
			concatenate(write_pos, buf_end, impl::control_char_escapes[cp.value]);
		else if (cp.value == U'\x7F')
			concatenate(write_pos, buf_end, "\\u007F"sv);
		else if (cp.value <= U'\x7F'
				 || (cp.value > U'\x9F' && !impl::is_whitespace(cp.value) && !impl::is_default_ignorable(cp.value)))
			concatenate(write_pos, buf_end, std::string_view{ cp.bytes, cp.count });
		else
		{
			auto val			= static_cast<uint_least32_t>(cp.value);
			const auto digits	= val > 0xFFFFu ? 8u : 4u;
			constexpr auto mask = uint_least32_t{ 0xFu };
			char buf[10]		= { '\\', digits > 4 ? 'U' : 'u' };
			for (auto i = 2u + digits; i-- > 2u;)
			{
				const auto hexdig = val & mask;
				buf[i]			  = static_cast<char>(hexdig >= 0xAu ? ('A' + (hexdig - 0xAu)) : ('0' + hexdig));
				val >>= 4;
			}
			concatenate(write_pos, buf_end, std::string_view{ buf, digits + 2u });
		}
	}

	// anything else would convert to one of the three
	template <typename T>
	void concatenate(char*&, const char*&, const T&) = delete;

	struct error_arg
	{
		enum class kinds : unsigned char
		{
			string,
			signed_integer,
			unsigned_integer,
			codepoint
		};

		const void* ptr = {};
		uint64_t val	= {};
		kinds kind		= {};
	};

	template <typename T>
	TOML_PURE_GETTER
	TOML_INTERNAL_LINKAGE
	error_arg make_error_arg(const T& arg) noexcept
	{
		constexpr bool is_integer =
			std::is_integral_v<T> && !impl::is_one_of<T, bool, char, wchar_t, char16_t, char32_t>;
		if constexpr (std::is_same_v<T, std::string_view>)
			return { arg.data(), static_cast<uint64_t>(arg.length()), error_arg::kinds::string };
		else if constexpr (std::is_same_v<T, utf8_codepoint>)
			return { &arg, {}, error_arg::kinds::codepoint };
		else if constexpr (std::is_same_v<T, const utf8_codepoint*>)
			return { arg, {}, error_arg::kinds::codepoint };
		else if constexpr (is_integer && std::is_signed_v<T>)
			return { {}, static_cast<uint64_t>(static_cast<int64_t>(arg)), error_arg::kinds::signed_integer };
		else if constexpr (is_integer)
			return { {}, static_cast<uint64_t>(arg), error_arg::kinds::unsigned_integer };
		else
			static_assert(impl::always_false<T>,
						  "error inputs are limited to std::string_views, integers and code points");
	}

	struct error_builder
	{
		static constexpr size_t buf_size = 512;
		char buf[buf_size];
		char* write_pos			  = buf;
		const char* max_write_pos = buf + (buf_size - size_t{ 1 }); // allow for null terminator

		TOML_NODISCARD_CTOR
		explicit error_builder(std::string_view scope) noexcept
		{
			concatenate(write_pos, max_write_pos, "Error while parsing "sv);
			concatenate(write_pos, max_write_pos, scope);
			concatenate(write_pos, max_write_pos, ": "sv);
		}

		void append(const error_arg& arg) noexcept
		{
			switch (arg.kind)
			{
				case error_arg::kinds::string:
					concatenate(write_pos,
								max_write_pos,
								std::string_view{ static_cast<const char*>(arg.ptr), static_cast<size_t>(arg.val) });
					break;
				case error_arg::kinds::signed_integer:
					if (static_cast<int64_t>(arg.val) < 0)
					{
						concatenate(write_pos, max_write_pos, "-"sv);
						concatenate(write_pos, max_write_pos, 0u - arg.val);
						break;
					}
					[[fallthrough]];
				case error_arg::kinds::unsigned_integer: concatenate(write_pos, max_write_pos, arg.val); break;
				case error_arg::kinds::codepoint:
					if (arg.ptr)
						concatenate(write_pos, max_write_pos, *static_cast<const utf8_codepoint*>(arg.ptr));
					break;
				default: TOML_UNREACHABLE;
			}
		}

		TOML_RETURNS_BY_THROWING
#if !TOML_EXCEPTIONS
		TOML_NODISCARD
#endif
		auto finish(source_position pos, const source_path_ptr& source_path)
		{
			*write_pos = '\0';

#if TOML_EXCEPTIONS
			throw parse_error{ buf, pos, source_path };
#else
			return parse_error{ std::string(buf, static_cast<size_t>(write_pos - buf)), pos, source_path };
#endif
		}

		TOML_DELETE_DEFAULTS(error_builder);
	};

	class parse_scope
	{
	  private:
		const std::string_view*& storage_;
		const std::string_view* parent_;

	  public:
		TOML_NODISCARD_CTOR
		explicit parse_scope(const std::string_view*& current_scope, const std::string_view* new_scope) noexcept
			: storage_{ current_scope },
			  parent_{ current_scope }
		{
			storage_ = new_scope;
		}

		~parse_scope() noexcept
		{
			storage_ = parent_;
		}

		TOML_DELETE_DEFAULTS(parse_scope);
	};
// scopes are entered for every value, and a pointer is cheaper to swap than a string_view
#define push_parse_scope_2(scope, line)                                                                                \
	static constexpr std::string_view ps_name_##line = scope;                                                          \
	const parse_scope ps_##line(current_scope, &ps_name_##line)
#define push_parse_scope_1(scope, line) push_parse_scope_2(scope, line)
#define push_parse_scope(scope)			push_parse_scope_1(scope, __LINE__)

	struct parse_key_buffer
	{
		struct span
		{
			size_t offset;
			size_t length;
		};

		struct segment
		{
			span value;
			span source; // as written, so different from the value for a quoted segment
			source_position begin;
			source_position end;
		};

		std::string buffer;
		std::vector<segment> segments;

		void clear() noexcept
		{
			buffer.clear();
			segments.clear();
		}

		TOML_PURE_INLINE_GETTER
		std::string_view operator[](size_t i) const noexcept
		{
			return std::string_view{ buffer.c_str() + segments[i].value.offset, segments[i].value.length };
		}

		// the key as written, without the whitespace around the dots
		TOML_NODISCARD
		std::string text() const
		{
			std::string joined;
			for (const auto& seg : segments)
			{
				if (&seg != segments.data())
					joined += '.';
				joined.append(buffer, seg.source.offset, seg.source.length);
			}
			return joined;
		}

		TOML_PURE_INLINE_GETTER
		std::string_view back() const noexcept
		{
			return (*this)[segments.size() - 1u];
		}

		TOML_PURE_INLINE_GETTER
		bool empty() const noexcept
		{
			return segments.empty();
		}

		TOML_PURE_INLINE_GETTER
		size_t size() const noexcept
		{
			return segments.size();
		}
	};

	class depth_counter_scope
	{
	  private:
		size_t& depth_;
		size_t previous_;

	  public:
		TOML_NODISCARD_CTOR
		explicit depth_counter_scope(size_t& depth, size_t amount = 1u) noexcept //
			: depth_{ depth },
			  previous_{ depth }
		{
			depth_ += amount;
		}

		// restores instead of decrementing, so msvc destroying it twice when built as a module is harmless (#288)
		~depth_counter_scope() noexcept
		{
			depth_ = previous_;
		}

		TOML_DELETE_DEFAULTS(depth_counter_scope);
	};

	struct parsed_string
	{
		std::string_view value;
		bool was_multi_line;
	};

	class node_set
	{
	  private:
		static constexpr size_t max_pending	   = 16;
		static constexpr unsigned initial_bits = 6;

		std::vector<const node*> pending_;
		std::vector<const node*> slots_;
		size_t count_  = {};
		unsigned bits_ = {};

		TOML_PURE_INLINE_GETTER
		size_t home(const node* n) const noexcept
		{
			const auto address = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(n));
			return static_cast<size_t>((address * 0x9E3779B97F4A7C15ull) >> (64u - bits_));
		}

		TOML_PURE_GETTER
		size_t slot_of(const node* n) const noexcept
		{
			const auto mask = slots_.size() - 1u;
			auto i			= home(n);
			while (slots_[i] && slots_[i] != n)
				i = (i + 1u) & mask;
			return i;
		}

		void flush()
		{
			auto bits = slots_.empty() ? initial_bits : bits_;
			while ((count_ + pending_.size()) * 2u > (size_t{ 1 } << bits))
				bits++;
			if (bits != bits_)
			{
				std::vector<const node*> old(size_t{ 1 } << bits);
				old.swap(slots_);
				bits_ = bits;
				for (auto n : old)
					if (n)
						slots_[slot_of(n)] = n;
			}

			for (auto n : pending_)
			{
				auto& slot = slots_[slot_of(n)];
				if (!slot)
					count_++;
				slot = n;
			}
			pending_.clear();
		}

	  public:
		void insert(const node* n)
		{
			TOML_ASSERT(n);
			pending_.push_back(n);
		}

		TOML_NODISCARD
		bool contains(const node* n)
		{
			TOML_ASSERT(n);
			if (pending_.size() > max_pending)
				flush();
			for (auto p : pending_)
				if (p == n)
					return true;
			return !slots_.empty() && slots_[slot_of(n)] == n;
		}

		void erase(const node* n) noexcept
		{
			for (auto& p : pending_)
			{
				if (p == n)
				{
					p = pending_.back();
					pending_.pop_back();
					return;
				}
			}
			if (slots_.empty())
				return;
			auto hole = slot_of(n);
			if (slots_[hole] != n)
				return;

			// entries after the hole move back into it unless that would put them before their home slot
			const auto mask = slots_.size() - 1u;
			for (auto i = (hole + 1u) & mask; slots_[i]; i = (i + 1u) & mask)
			{
				if (((i - home(slots_[i])) & mask) >= ((i - hole) & mask))
				{
					slots_[hole] = slots_[i];
					hole		 = i;
				}
			}
			slots_[hole] = nullptr;
			count_--;
		}

		void clear() noexcept
		{
			pending_.clear();
			slots_.clear();
			count_ = {};
			bits_  = {};
		}
	};

	// text is an exponent's digits, after an optional sign
	TOML_PURE_GETTER
	TOML_INTERNAL_LINKAGE
	int64_t read_exponent(std::string_view text) noexcept
	{
		// further from zero than the digits of any document can make up for
		static constexpr int64_t exponent_clamp = 100'000'000'000'000'000;

		const bool negative = text.front() == '-';
		if (negative || text.front() == '+')
			text.remove_prefix(1u);

		int64_t exponent = {};
		for (const char digit : text)
			if (exponent < exponent_clamp)
				exponent = (exponent * 10) + (digit - '0');
		return negative ? -exponent : exponent;
	}

	TOML_CONST_GETTER
	TOML_INTERNAL_LINKAGE
	constexpr int64_t clamp_exponent(int64_t exponent) noexcept
	{
		// far past any exponent that leaves a finite double
		constexpr int64_t limit = 100'000;
		return exponent < -limit ? -limit : impl::min(exponent, limit);
	}

	TOML_NODISCARD
	TOML_INTERNAL_LINKAGE
	bool decimal_to_double(std::string_view chars, double& result) noexcept
	{
		// a number halfway between two doubles has at most 768 digits, so any more can only break a tie
		static constexpr size_t max_digits = 768u;
		// the digits, one for all those left out, 'e', '-', the exponent and '\0'
		char text[max_digits + 1u + 2u + max_decimal_digits + 1u];

		// strtod takes its decimal point from setlocale(), so the digits go in without one
		size_t text_length = {};
		int64_t exponent   = {};
		bool in_fraction   = {};
		bool inexact	   = {};
		size_t i		   = {};
		for (; i < chars.length() && chars[i] != 'e' && chars[i] != 'E'; i++)
		{
			if (chars[i] == '.')
			{
				in_fraction = true;
				continue;
			}
			if (in_fraction)
				exponent--;
			if (text_length == max_digits)
			{
				inexact = inexact || chars[i] != '0';
				exponent++;
			}
			else if (text_length || chars[i] != '0')
				text[text_length++] = chars[i];
		}
		if (inexact)
		{
			text[text_length++] = '1';
			exponent--;
		}
		if (!text_length)
			text[text_length++] = '0';

		if (i < chars.length())
			exponent += read_exponent(chars.substr(i + 1u));
		exponent = clamp_exponent(exponent);

		text[text_length++] = 'e';
		if (exponent < 0)
		{
			text[text_length++] = '-';
			exponent			= -exponent;
		}
		char exponent_text[max_decimal_digits];
		char* const exponent_end = exponent_text + sizeof(exponent_text);
		for (const char* digit = write_decimal_digits(exponent_end, static_cast<uint64_t>(exponent));
			 digit != exponent_end;
			 digit++)
			text[text_length++] = *digit;
		text[text_length] = '\0';

		char* end = {};
		result	  = std::strtod(text, &end);
		return end == text + text_length && impl::fpclassify(result) != impl::fp_class::pos_inf;
	}

	TOML_NODISCARD
	TOML_INTERNAL_LINKAGE
	bool chars_to_double(std::string_view chars, double& result) noexcept
	{
#if TOML_FLOAT_CHARCONV
		if TOML_LIKELY(std::from_chars(chars.data(), chars.data() + chars.length(), result).ec == std::errc{})
			return true;
#endif
		return decimal_to_double(chars, result);
	}

#if TOML_LANG_UNRELEASED // toml/issues/562 (hexfloats)

	// chars is what follows the "0x". infinity if the value is too large for a double
	TOML_PURE_GETTER
	TOML_INTERNAL_LINKAGE
	double hex_to_double(std::string_view chars) noexcept
	{
		uint64_t mantissa = {};
		int64_t exponent  = {};
		bool in_fraction  = {};
		bool inexact	  = {};
		size_t i		  = {};
		for (; chars[i] != 'p' && chars[i] != 'P'; i++)
		{
			if (chars[i] == '.')
			{
				in_fraction = true;
				continue;
			}
			if (in_fraction)
				exponent -= 4;
			if (mantissa >> 60)
			{
				inexact = inexact || chars[i] != '0';
				exponent += 4;
			}
			else
				mantissa = (mantissa << 4) | impl::hex_to_dec(chars[i]);
		}
		if (inexact)
			mantissa |= 1u;
		exponent += read_exponent(chars.substr(i + 1u));
		auto binary_exponent = static_cast<int>(clamp_exponent(exponent));

		// round once, to 53 bits or the subnormal grid, so the ldexp below is exact;
		// converting to double first rounds subnormals twice
		if (mantissa)
		{
			constexpr int digits		= std::numeric_limits<double>::digits;
			constexpr int lowest_binary = std::numeric_limits<double>::min_exponent - digits;

			int msb = 63;
			while (!(mantissa >> msb))
				msb--;
			const int drop =
				msb + 1 - digits > lowest_binary - binary_exponent ? msb + 1 - digits : lowest_binary - binary_exponent;
			if (drop > 64)
				mantissa = 0u;
			else if (drop > 0)
			{
				const uint64_t rem	= drop == 64 ? mantissa : mantissa & ((uint64_t{ 1 } << drop) - 1u);
				const uint64_t half = uint64_t{ 1 } << (drop - 1);
				mantissa			= drop == 64 ? 0u : mantissa >> drop;
				if (rem > half || (rem == half && (mantissa & 1u)))
					mantissa++;
			}
			if (drop > 0)
				binary_exponent += drop;
		}

		return impl::ldexp(static_cast<double>(mantissa), binary_exponent);
	}

#endif // TOML_LANG_UNRELEASED
}
TOML_ANON_NAMESPACE_END;

// Q: "what the fuck is this? MACROS????"
// A: The parser needs to work in exceptionless mode (returning error objects directly)
//    and exception mode (reporting parse failures by throwing). Two totally different control flows.
//    These macros encapsulate the differences between the two modes so I can write code
//    as though I was only targeting one mode and not want to yeet myself into the sun.
//    They're all #undef'd at the bottom of the parser's implementation so they should be harmless outside
//    of toml++.

#define is_eof()		 (!cp)
#define assert_not_eof() TOML_ASSERT_ASSUME(cp != nullptr)
// clang-format off
#define return_if_eof(...)                                                                                             \
	do                                                                                                                 \
	{                                                                                                                  \
		if TOML_UNLIKELY(is_eof())                                                                                     \
			return __VA_ARGS__;                                                                                        \
	}                                                                                                                  \
	while (false)
// clang-format on

#if TOML_EXCEPTIONS
#define is_error()					false
#define return_after_error(...)		TOML_UNREACHABLE
#define assert_not_error()			static_assert(true)
#define return_if_error(...)		static_assert(true)
#define return_if_error_or_eof(...) return_if_eof(__VA_ARGS__)
#else
#define is_error()				(!!err)
#define return_after_error(...) return __VA_ARGS__
#define assert_not_error()		TOML_ASSERT(!is_error())
// clang-format off
#define return_if_error(...)                                                                                           \
	do                                                                                                                 \
	{                                                                                                                  \
		if TOML_UNLIKELY(is_error())                                                                                   \
			return __VA_ARGS__;                                                                                        \
	}                                                                                                                  \
	while (false)
#define return_if_error_or_eof(...)                                                                                    \
	do                                                                                                                 \
	{                                                                                                                  \
		if TOML_UNLIKELY(is_eof() || is_error())                                                                       \
			return __VA_ARGS__;                                                                                        \
	}                                                                                                                  \
	while (false)
// clang-format on
#endif

#if defined(TOML_BREAK_AT_PARSE_ERRORS) && TOML_BREAK_AT_PARSE_ERRORS
#if defined(__has_builtin)
#if __has_builtin(__builtin_debugtrap)
#define parse_error_break() __builtin_debugtrap()
#elif __has_builtin(__debugbreak)
#define parse_error_break() __debugbreak()
#endif
#endif
#ifndef parse_error_break
#if TOML_MSVC || TOML_ICC
#define parse_error_break() __debugbreak()
#else
#define parse_error_break() TOML_ASSERT(false)
#endif
#endif
#else
#define parse_error_break() static_assert(true)
#endif

#define set_error_and_return_default(...)                                                                              \
	do                                                                                                                 \
	{                                                                                                                  \
		if (!is_error())                                                                                               \
			set_error(__VA_ARGS__);                                                                                    \
		return_after_error({});                                                                                        \
	}                                                                                                                  \
	while (false)

#define set_error_at_and_return_default(pos, ...)                                                                      \
	do                                                                                                                 \
	{                                                                                                                  \
		set_error_at(pos, __VA_ARGS__);                                                                                \
		return_after_error({});                                                                                        \
	}                                                                                                                  \
	while (false)

// clang-format off
#define set_error_and_return_if_eof(...)                                                                               \
	do                                                                                                                 \
	{                                                                                                                  \
		if TOML_UNLIKELY(is_eof())                                                                                     \
		{                                                                                                              \
			if (!is_error())                                                                                           \
				set_eof_error();                                                                                       \
			return_after_error(__VA_ARGS__);                                                                           \
		}                                                                                                              \
	}                                                                                                                  \
	while (false)
// clang-format on

#define advance_and_return_if_error(...)                                                                               \
	do                                                                                                                 \
	{                                                                                                                  \
		assert_not_eof();                                                                                              \
		advance();                                                                                                     \
		return_if_error(__VA_ARGS__);                                                                                  \
	}                                                                                                                  \
	while (false)

#define advance_and_return_if_error_or_unexpected_eof(...)                                                             \
	do                                                                                                                 \
	{                                                                                                                  \
		assert_not_eof();                                                                                              \
		advance();                                                                                                     \
		return_if_error(__VA_ARGS__);                                                                                  \
		set_error_and_return_if_eof(__VA_ARGS__);                                                                      \
	}                                                                                                                  \
	while (false)

TOML_IMPL_NAMESPACE_START
{
	TOML_ABI_NAMESPACE_BOOL(TOML_EXCEPTIONS, impl_ex, impl_noex);

	class parser
	{
	  private:
		static constexpr size_t max_nested_values = TOML_MAX_NESTED_VALUES;

		// NOLINTBEGIN(readability-identifier-naming)
		source_reader reader;
		table root;
		const utf8_codepoint* cp = {};
		node_set implicit_tables;
		node_set dotted_key_tables;
		node_set table_arrays;
		parse_key_buffer key_buffer;
		std::vector<node_ptr> element_buffer;
		std::string string_buffer;
		const std::string_view* current_scope = {};
		size_t nested_values				  = {};
#if !TOML_EXCEPTIONS
		mutable optional<parse_error> err;
#endif
		// NOLINTEND(readability-identifier-naming)

		TOML_NODISCARD
		source_position current_position(source_index fallback_offset = 0) const noexcept
		{
			if (!is_eof())
				return reader.position();
			auto pos = reader.eof_anchor();
			pos.column += fallback_offset;
			return pos;
		}

		// a stream's exception is rethrown instead, as a parse_error when exceptions are enabled
		TOML_RETURNS_BY_THROWING
		TOML_NEVER_INLINE
		void set_wall_error() const
		{
			const auto pos = reader.position();
#if TOML_EXCEPTIONS
			try
			{
				reader.rethrow_stream_failure();
			}
			catch (const std::exception& exc)
			{
				throw parse_error{ exc.what(), pos, reader.source_path() };
			}
			catch (...)
			{
				throw parse_error{ "An unspecified error occurred", pos, reader.source_path() };
			}
			throw parse_error{ reader.wall_reason(), pos, reader.source_path() };
#else
#if TOML_COMPILER_HAS_EXCEPTIONS
			reader.rethrow_stream_failure();
#endif
			err.emplace(reader.wall_reason(), pos, reader.source_path());
#endif
		}

		TOML_RETURNS_BY_THROWING
		TOML_NEVER_INLINE
		void set_error_at_impl(source_position pos, const error_arg* args, size_t count) const
		{
			return_if_error();

			error_builder builder{ current_scope ? *current_scope : std::string_view{} };
			for (size_t i = 0; i < count; i++)
				builder.append(args[i]);

			parse_error_break();

#if TOML_EXCEPTIONS
			builder.finish(pos, reader.source_path());
#else
			err.emplace(builder.finish(pos, reader.source_path()));
#endif
		}

		template <typename... T>
		TOML_RETURNS_BY_THROWING
		TOML_NEVER_INLINE
		void set_error_at(source_position pos, const T&... reason) const
		{
			static_assert(sizeof...(T) > 0);
			const error_arg args[] = { make_error_arg(reason)... };
			set_error_at_impl(pos, args, sizeof...(T));
		}

		template <typename... T>
		TOML_RETURNS_BY_THROWING
		void set_error(const T&... reason) const
		{
			set_error_at(current_position(1), reason...);
		}

		TOML_RETURNS_BY_THROWING
		TOML_NEVER_INLINE
		void set_eof_error() const
		{
			set_error("encountered end-of-file"sv);
		}

		TOML_RETURNS_BY_THROWING
		TOML_NEVER_INLINE
		void set_depth_error(source_position pos) const
		{
			set_error_at(pos,
						 "exceeded maximum nested value depth of "sv,
						 max_nested_values,
						 " (TOML_MAX_NESTED_VALUES)"sv);
		}

		TOML_RETURNS_BY_THROWING
		TOML_NEVER_INLINE
		void set_unknown_type_error(source_position pos)
		{
			push_parse_scope("value"sv);
			set_error_at(pos, "could not determine value type"sv);
		}

		void land(const utf8_codepoint* next)
		{
			cp = next;
			if TOML_UNLIKELY(!cp && reader.at_wall())
				set_wall_error();
		}

		void advance()
		{
			return_if_error();
			assert_not_eof();

			land(reader.next());
		}

		void advance_by(const run_span& span)
		{
			return_if_error();
			assert_not_eof();

			land(reader.skip(span));
		}

		bool consume_whitespace()
		{
			return_if_error_or_eof({});

			bool consumed = {};
			while (!is_eof() && is_horizontal_whitespace(*cp))
			{
				if TOML_UNLIKELY(!is_ascii_horizontal_whitespace(*cp))
					set_error_and_return_default("expected space or tab, saw '"sv, *cp, "'"sv);

				consumed = true;
				advance_by(reader.run_with_blanks());
				return_if_error({});
			}
			return consumed;
		}

		// skips one character, which must be ascii and not a line feed, and the whitespace after it
		void advance_past_whitespace()
		{
			advance_by(reader.run_with_blanks());
			consume_whitespace();
		}

		bool consume_line_break()
		{
			return_if_error_or_eof({});

			if TOML_UNLIKELY(is_match(*cp, U'\v', U'\f'))
				set_error_and_return_default(
					R"(vertical tabs '\v' and form-feeds '\f' are not legal line breaks in TOML)"sv);

			if (*cp == U'\r')
			{
				advance_and_return_if_error({}); // skip \r

				if TOML_UNLIKELY(is_eof())
					set_error_and_return_default("expected '\\n' after '\\r', saw end-of-file"sv);

				if TOML_UNLIKELY(*cp != U'\n')
					set_error_and_return_default("expected '\\n' after '\\r', saw '"sv, *cp, "'"sv);
			}
			else if (*cp != U'\n')
				return false;

			advance_and_return_if_error({}); // skip \n
			return true;
		}

		bool consume_comment()
		{
			return_if_error_or_eof({});

			if (*cp != U'#')
				return false;

			push_parse_scope("comment"sv);

			advance_by(reader.run<run_class::comment>()); // skip the '#' and what follows it
			return_if_error({});

			while (!is_eof())
			{
				if (consume_line_break())
					return true;
				return_if_error({});

				// toml/issues/567 (disallow non-TAB control characters in comments)
				if TOML_UNLIKELY(is_nontab_control_character(*cp))
					set_error_and_return_default(
						"control characters other than TAB (U+0009) are prohibited in comments, saw '"sv,
						*cp,
						"'"sv);

				advance_by(reader.run<run_class::comment>());
				return_if_error({});
			}

			return true;
		}

		// skips whitespace, line breaks and comments
		void skip_to_token()
		{
			return_if_error_or_eof();

			while (!is_eof() && !(*cp > U' ' && *cp < 0x7Fu && *cp != U'#'))
			{
				if (!consume_whitespace() && !consume_line_break() && !consume_comment())
					return;
			}
		}

		bool consume_rest_of_line()
		{
			return_if_error({});

			if TOML_LIKELY(!is_eof() && *cp == U'\n')
			{
				advance();
				return true;
			}

			consume_whitespace();
			return_if_error({});
			if (!is_eof() && !consume_comment() && !consume_line_break())
				set_error_and_return_default("expected a comment or line break, saw '"sv, *cp, "'"sv);
			return true;
		}

		// returns how many of the keyword's characters matched
		TOML_NODISCARD
		size_t consume_keyword(std::string_view keyword)
		{
			return_if_error({});

			const auto text = is_eof() ? std::string_view{} : reader.buffered();
			size_t buffered = {};
			while (buffered < keyword.length() && buffered < text.length() && text[buffered] == keyword[buffered])
				buffered++;
			if (buffered)
			{
				advance_by(reader.ascii_run(buffered));
				return_if_error({});
			}

			for (size_t i = buffered; i < keyword.length(); i++)
			{
				set_error_and_return_if_eof({});
				if (*cp != static_cast<char32_t>(keyword[i]))
					return i;
				advance_and_return_if_error({});
			}
			return keyword.length();
		}

		// false if the word only differs from the keyword in case, or ends early
		TOML_NODISCARD
		bool is_other_word(std::string_view rest_of_keyword)
		{
			auto la = reader.lookahead();
			for (size_t i = 0; i < rest_of_keyword.length(); i++)
			{
				if (i)
					reader.step(la);
				if ((la.value | 0x20u) != static_cast<char32_t>(rest_of_keyword[i]))
					return la.value < eof_mark && !is_value_terminator(la.value);
			}
			return false;
		}

		// the start of the word that a keyword parser has matched this much of
		TOML_NODISCARD
		source_position word_begin(size_t matched) const noexcept
		{
			auto pos = current_position();
			pos.column -= static_cast<source_index>(matched);
			return pos;
		}

		template <typename T>
		TOML_NODISCARD
		bool consume_digit_sequence(T* digits, size_t len)
		{
			return_if_error({});
			TOML_ASSERT_ASSUME(digits);
			TOML_ASSERT_ASSUME(len);

			for (size_t i = 0; i < len; i++)
			{
				set_error_and_return_if_eof({});
				if (!is_decimal_digit(*cp))
					return false;

				digits[i] = static_cast<T>(*cp - U'0');
				advance_and_return_if_error({});
			}
			return true;
		}

		TOML_NODISCARD
		uint32_t consume_two_digits(std::string_view name, uint32_t min, uint32_t max)
		{
			return_if_error({});

			const auto pos = current_position();
			uint32_t digits[2];
			if (!consume_digit_sequence(digits, 2u))
				set_error_and_return_default("expected 2-digit "sv, name, ", saw '"sv, *cp, "'"sv);
			const auto value = digits[1] + (digits[0] * 10u);
			if (value < min || value > max)
				set_error_at_and_return_default(pos,
												"expected "sv,
												name,
												" between "sv,
												min,
												" and "sv,
												max,
												" (inclusive), saw "sv,
												value);
			return value;
		}

		template <typename T>
		TOML_NODISCARD
		size_t consume_variable_length_digit_sequence(T* buffer, size_t max_len)
		{
			return_if_error({});
			TOML_ASSERT_ASSUME(buffer);
			TOML_ASSERT_ASSUME(max_len);

			size_t i = {};
			for (; i < max_len; i++)
			{
				if (is_eof() || !is_decimal_digit(*cp))
					break;

				buffer[i] = static_cast<T>(*cp - U'0');
				advance_and_return_if_error({});
			}
			return i;
		}

		// the text kept by the reader, or a copy in string_buffer if it has digit separators to leave out
		TOML_NODISCARD
		std::string_view take_kept_number(bool has_underscores)
		{
			const auto text = reader.take_kept();
			if (!has_underscores)
				return text;

			string_buffer = text;
			char* end	  = string_buffer.data();
			for (const char c : text)
			{
				*end = c;
				end += c != '_';
			}
			string_buffer.resize(static_cast<size_t>(end - string_buffer.data()));
			return string_buffer;
		}

		// true if the delimiters closed the string; the ones that are text go into string_buffer
		TOML_NODISCARD
		bool consume_multi_line_string_delimiters(char delimiter)
		{
			return_if_error({});
			assert_not_eof();
			TOML_ASSERT_ASSUME(*cp == static_cast<char32_t>(delimiter));

			size_t lookaheads			  = {};
			size_t consecutive_delimiters = 1;
			do
			{
				advance_and_return_if_error({});
				lookaheads++;
				if (!is_eof() && *cp == static_cast<char32_t>(delimiter))
					consecutive_delimiters++;
				else
					break;
			}
			while (lookaheads < 4u);

			switch (consecutive_delimiters)
			{
				// """ " (one quote somewhere in a ML string)
				case 1: string_buffer += delimiter; return false;

				// """ "" (two quotes somewhere in a ML string)
				case 2: string_buffer.append(2u, delimiter); return false;

				// """ """ (the end of the string)
				case 3: return true;

				// """ """" (one at the end of the string)
				case 4: string_buffer += delimiter; return true;

				// """ """"" (two quotes at the end of the string)
				case 5:
					string_buffer.append(2u, delimiter);
					advance_and_return_if_error({}); // skip the last delimiter
					return true;

				default: TOML_UNREACHABLE;
			}
		}

		bool parse_unicode_escape(std::string& str)
		{
			return_if_error({});
			assert_not_eof();
			TOML_ASSERT_ASSUME(is_match(*cp, U'x', U'u', U'U'));
			push_parse_scope("unicode scalar sequence"sv);

			auto escape_pos = current_position();
			escape_pos.column--;
			uint32_t place_value = *cp == U'U' ? 0x10000000u : (*cp == U'u' ? 0x1000u : 0x10u);
			advance_and_return_if_error_or_unexpected_eof({});

			uint32_t sequence_value = {};
			while (place_value)
			{
				set_error_and_return_if_eof({});

				if TOML_UNLIKELY(!is_hexadecimal_digit(*cp))
					set_error_and_return_default("expected hexadecimal digit, saw '"sv, *cp, "'"sv);

				sequence_value += place_value * hex_to_dec(*cp);
				place_value /= 16u;
				advance_and_return_if_error({});
			}

			if TOML_UNLIKELY(is_unicode_surrogate(sequence_value))
				set_error_at_and_return_default(escape_pos, "unicode surrogates (U+D800 - U+DFFF) are prohibited"sv);
			if TOML_UNLIKELY(sequence_value > 0x10FFFFu)
				set_error_at_and_return_default(escape_pos, "values greater than U+10FFFF are invalid"sv);

			if (sequence_value < 0x80u)
			{
				str += static_cast<char>(sequence_value);
			}
			else if (sequence_value < 0x800u)
			{
				str.append({ static_cast<char>((sequence_value >> 6) | 0xC0u),
							 static_cast<char>((sequence_value & 0x3Fu) | 0x80u) });
			}
			else if (sequence_value < 0x10000u)
			{
				str.append({ static_cast<char>((sequence_value >> 12) | 0xE0u),
							 static_cast<char>(((sequence_value >> 6) & 0x3Fu) | 0x80u),
							 static_cast<char>((sequence_value & 0x3Fu) | 0x80u) });
			}
			else
			{
				str.append({ static_cast<char>((sequence_value >> 18) | 0xF0u),
							 static_cast<char>(((sequence_value >> 12) & 0x3Fu) | 0x80u),
							 static_cast<char>(((sequence_value >> 6) & 0x3Fu) | 0x80u),
							 static_cast<char>((sequence_value & 0x3Fu) | 0x80u) });
			}
			return true;
		}

		// cp is the character that follows the backslash
		bool parse_escape_sequence(std::string& str)
		{
			return_if_error({});
			assert_not_eof();

			switch (*cp)
			{
				// 'regular' escape codes
				case U'b': str += '\b'; break;
				case U'f': str += '\f'; break;
				case U'n': str += '\n'; break;
				case U'r': str += '\r'; break;
				case U't': str += '\t'; break;
				case U'"': str += '"'; break;
				case U'\\': str += '\\'; break;
#if TOML_LANG_AT_LEAST(1, 1, 0)
				case U'e': str += '\x1B'; break;

				// unicode scalar sequences
				case U'x': [[fallthrough]];
#endif
				case U'u': [[fallthrough]];
				case U'U':
					return parse_unicode_escape(str);

				// ???
				TOML_UNLIKELY_CASE default:
					set_error_and_return_default("unknown escape sequence '\\"sv, *cp, "'"sv);
			}

			advance_and_return_if_error_or_unexpected_eof({});
			return true;
		}

		// Class is run_class::basic_string or run_class::literal_string
		template <run_class Class>
		TOML_NODISCARD
		TOML_NEVER_INLINE
		std::string_view parse_string_contents(bool multi_line)
		{
			static constexpr bool has_escapes = Class == run_class::basic_string;
			static constexpr char delimiter	  = has_escapes ? '"' : '\'';

			return_if_error({});
			assert_not_eof();
			TOML_ASSERT_ASSUME(*cp == static_cast<char32_t>(delimiter));
			push_parse_scope(has_escapes ? "string"sv : "literal string"sv);

			// skip the delimiter
			advance_and_return_if_error_or_unexpected_eof({});

			// multi-line strings ignore a single line ending right at the beginning
			if (multi_line)
			{
				consume_line_break();
				return_if_error({});
				set_error_and_return_if_eof({});
			}

			auto& str = string_buffer;
			str.clear();
			bool skipping_whitespace = {};
			do
			{
				// handle closing delimiters
				if (*cp == static_cast<char32_t>(delimiter))
				{
					if (multi_line)
					{
						if (consume_multi_line_string_delimiters(delimiter))
							return str;
						return_if_error({});
						skipping_whitespace = false;
						continue;
					}

					advance_and_return_if_error({}); // skip the closing delimiter
					return str;
				}

				// handle escapes
				if constexpr (has_escapes)
				{
					if (*cp == U'\\')
					{
						advance_and_return_if_error_or_unexpected_eof({}); // skip the '\'
						skipping_whitespace = false;

						// handle 'line ending slashes' in multi-line mode
						if (multi_line && is_whitespace(*cp))
						{
							consume_whitespace();
							return_if_error({});
							set_error_and_return_if_eof({});

							if TOML_UNLIKELY(!consume_line_break())
								set_error_and_return_default(
									"line-ending backslashes must be the last non-whitespace character on the line"sv);

							skipping_whitespace = true;
							return_if_error({});
							continue;
						}

						parse_escape_sequence(str);
						return_if_error({});
						continue;
					}
				}

				// handle line endings in multi-line mode
				if (multi_line && is_ascii_vertical_whitespace(*cp))
				{
					consume_line_break();
					return_if_error({});
					if (!skipping_whitespace)
						str += '\n';
					continue;
				}

				// handle control characters
				if TOML_UNLIKELY(is_nontab_control_character(*cp))
					set_error_and_return_default(
						has_escapes ? "unescaped control characters other than TAB (U+0009) are prohibited, saw '"sv
									: "control characters other than TAB (U+0009) are prohibited, saw '"sv,
						*cp,
						"'"sv);

				if (skipping_whitespace && is_ascii_horizontal_whitespace(*cp))
				{
					advance_and_return_if_error({});
					continue;
				}

				skipping_whitespace = false;
				const auto span		= reader.run<Class>();
				str.append(span.data, span.length);
				advance_by(span);
				return_if_error({});
			}
			while (!is_eof());

			set_eof_error();
			return_after_error({});
		}

		TOML_NODISCARD
		TOML_NEVER_INLINE
		parsed_string parse_string()
		{
			return_if_error({});
			assert_not_eof();
			TOML_ASSERT_ASSUME(is_string_delimiter(*cp));
			push_parse_scope("string"sv);

			const auto parse_contents = [&](bool multi_line)
			{
				return *cp == U'\'' ? parse_string_contents<run_class::literal_string>(multi_line)
									: parse_string_contents<run_class::basic_string>(multi_line);
			};

			// a single-line string is parsed from its opening delimiter, so peek instead of consuming
			const auto first = cp->value;
			auto la			 = reader.lookahead();
			reader.step(la);
			const auto second = la.value;
			if (second < eof_mark)
			{
				reader.step(la);
				if (la.value != eof_mark && (second != first || la.value != first))
					return { parse_contents(false), false };
			}

			advance_and_return_if_error_or_unexpected_eof({});
			advance_and_return_if_error({});

			// if we were eof at the third character then first and second need to be
			// the same string character (otherwise it's an unterminated string)
			if (is_eof())
			{
				if (second == first)
					return {};

				set_eof_error();
				return_after_error({});
			}

			// otherwise the first three characters are all the same string delimiter, so it's a multi-line string
			return { parse_contents(true), true };
		}

		// a string on one line without escapes, made straight from the buffered bytes. null for any other string
		TOML_NODISCARD
		TOML_NEVER_INLINE
		node_ptr parse_plain_string()
		{
			return_if_error({});
			assert_not_eof();
			TOML_ASSERT_ASSUME(is_string_delimiter(*cp));

			const auto delimiter = cp->bytes[0];
			const auto text		 = reader.buffered();
			auto span =
				delimiter == '\'' ? reader.run<run_class::literal_string>() : reader.run<run_class::basic_string>();
			if (span.length >= text.length() || text[span.length] != delimiter)
				return {};
			// two delimiters could begin a multi-line string
			if (span.length == 1u && (text.length() < 3u || text[2] == delimiter))
				return {};

			node_ptr val{ new value{ std::string_view{ span.data + 1, span.length - 1u } } };
			span.length++;
			advance_by(span);
			return_if_error({});
			return val;
		}

		// adds the characters to key_buffer
		void parse_bare_key_segment()
		{
			return_if_error();
			assert_not_eof();
			TOML_ASSERT_ASSUME(is_bare_key_character(*cp));

			do
			{
				const auto span = reader.run<run_class::bare_key>();
				key_buffer.buffer.append(span.data, span.length);
				advance_by(span);
				return_if_error();
			}
			while (!is_eof() && is_bare_key_character(*cp));
		}

		TOML_NODISCARD
		TOML_NEVER_INLINE
		bool parse_boolean()
		{
			return_if_error({});
			assert_not_eof();
			TOML_ASSERT_ASSUME(is_match(*cp, U't', U'f', U'T', U'F'));
			push_parse_scope("boolean"sv);

			const auto result  = is_match(*cp, U't', U'T');
			const auto keyword = to_sv(result);
			const auto matched = consume_keyword(keyword);
			return_if_error({});
			if (matched != keyword.length())
			{
				if (is_other_word(keyword.substr(matched)))
				{
					set_unknown_type_error(word_begin(matched));
					return_after_error({});
				}
				set_error_and_return_default("expected '"sv,
											 keyword,
											 "', saw '"sv,
											 keyword.substr(0u, matched),
											 *cp,
											 "'"sv);
			}

			if (!is_eof() && !is_value_terminator(*cp))
				set_error_and_return_default("expected end of value, saw '"sv, *cp, "'"sv);

			return result;
		}

		TOML_PUSH_WARNINGS;
		TOML_DISABLE_CLANG_WARNING("-Wnan-infinity-disabled");

		TOML_NODISCARD
		TOML_NEVER_INLINE
		double parse_inf_or_nan()
		{
			return_if_error({});
			assert_not_eof();
			TOML_ASSERT_ASSUME(is_match(*cp, U'i', U'n', U'I', U'N', U'+', U'-'));
			push_parse_scope("floating-point"sv);

			const bool negative	 = *cp == U'-';
			const auto sign_text = negative ? "-"sv : (*cp == U'+' ? "+"sv : ""sv);
			if (!sign_text.empty())
				advance_and_return_if_error_or_unexpected_eof({});

			const bool inf	   = is_match(*cp, U'i', U'I');
			const auto keyword = inf ? "inf"sv : "nan"sv;
			const auto matched = consume_keyword(keyword);
			return_if_error({});

			// inf and nan are short enough to begin other words, such as info
			if (sign_text.empty()
				&& (matched != keyword.length() ? is_other_word(keyword.substr(matched))
												: !is_eof() && is_ascii_letter(*cp)))
			{
				set_unknown_type_error(word_begin(matched));
				return_after_error({});
			}

			if (matched != keyword.length())
				set_error_and_return_default("expected '"sv,
											 keyword,
											 "', saw '"sv,
											 sign_text,
											 keyword.substr(0u, matched),
											 *cp,
											 "'"sv);

			if (!is_eof() && !is_value_terminator(*cp))
				set_error_and_return_default("expected end of value, saw '"sv, *cp, "'"sv);

			return inf ? (negative ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity())
					   : std::numeric_limits<double>::quiet_NaN();
		}

		TOML_POP_WARNINGS;

		TOML_NODISCARD
		TOML_NEVER_INLINE
		double parse_float()
		{
			return_if_error({});
			assert_not_eof();
			TOML_ASSERT_ASSUME(is_match(*cp, U'+', U'-', U'.') || is_decimal_digit(*cp));
			push_parse_scope("floating-point"sv);
			const auto begin_pos = current_position();

			// sign
			const int sign					 = *cp == U'-' ? -1 : 1;
			const std::string_view sign_text = *cp == U'-' ? "-"sv : (*cp == U'+' ? "+"sv : ""sv);
			if (is_match(*cp, U'+', U'-'))
				advance_and_return_if_error_or_unexpected_eof({});

			// consume value chars
			reader.keep();
			char32_t prev			= {};
			bool seen_decimal		= {};
			bool seen_exponent		= {};
			bool has_underscores	= {};
			char first_integer_part = {};
			source_position first_integer_pos{};
			while (!is_eof() && !is_value_terminator(*cp))
			{
				if (*cp == U'_')
				{
					if (!is_decimal_digit(prev))
						set_error_and_return_default("underscores may only follow digits"sv);

					has_underscores = true;
					prev			= *cp;
					advance_and_return_if_error({});
					continue;
				}
				if TOML_UNLIKELY(prev == U'_' && !is_decimal_digit(*cp))
					set_error_and_return_default("underscores must be followed by digits"sv);
				else if (*cp == U'.')
				{
					// .1
					// -.1
					// +.1 (no integer part)
					if (!first_integer_part)
						set_error_and_return_default("expected decimal digit, saw '.'"sv);

					// 1.0e+.10 (exponent cannot have '.')
					else if (seen_exponent)
						set_error_and_return_default(is_match(prev, U'e', U'E')
														 ? "expected exponent digit or sign, saw '.'"sv
														 : "expected exponent digit, saw '.'"sv);

					// 1.0.e+.10
					// 1..0
					// (multiple '.')
					else if (seen_decimal)
						set_error_and_return_default("expected decimal digit or exponent, saw '.'"sv);

					seen_decimal = true;
				}
				else if (is_match(*cp, U'e', U'E'))
				{
					if (!is_decimal_digit(prev) // +e5, 1.e5
						|| seen_exponent)		// 1.0ee+10 (multiple 'e')
						set_error_and_return_default("expected decimal digit, saw '"sv, *cp, "'"sv);

					seen_decimal  = true; // implied
					seen_exponent = true;
				}
				else if (is_match(*cp, U'+', U'-'))
				{
					// 1.-0 (sign in mantissa)
					if (!seen_exponent)
						set_error_and_return_default(!seen_decimal	? "expected decimal digit or '.', saw '"sv
													 : prev == U'.' ? "expected decimal digit, saw '"sv
																	: "expected decimal digit or exponent, saw '"sv,
													 *cp,
													 "'"sv);

					// 1.0e1-0 (misplaced exponent sign)
					else if (!is_match(prev, U'e', U'E'))
						set_error_and_return_default("expected exponent digit, saw '"sv, *cp, "'"sv);
				}
				else if (is_decimal_digit(*cp))
				{
					if (!seen_decimal)
					{
						if (!first_integer_part)
						{
							first_integer_part = cp->bytes[0];
							first_integer_pos  = current_position();
						}
						else if (first_integer_part == '0')
							set_error_at_and_return_default(first_integer_pos, "leading zeroes are prohibited"sv);
					}
				}
				else
					set_error_and_return_default("expected decimal digit, saw '"sv, *cp, "'"sv);

				prev = *cp;
				advance_and_return_if_error({});
			}

			// sanity-check ending state
			if (prev == U'_')
				set_error_and_return_default("underscores must be followed by digits"sv);
			else if (is_match(prev, U'e', U'E', U'+', U'-', U'.'))
			{
				set_error_and_return_if_eof({});
				set_error_and_return_default("expected decimal digit, saw '"sv, *cp, "'"sv);
			}

			// convert to double
			const auto chars = take_kept_number(has_underscores);
			double result	 = {};
			if TOML_LIKELY(chars_to_double(chars, result))
				return result * sign;

			set_error_at_and_return_default(begin_pos, "'"sv, sign_text, chars, "' is not representable in 64 bits"sv);
		}

		TOML_NODISCARD
		TOML_NEVER_INLINE
		double parse_hex_float()
		{
			return_if_error({});
			assert_not_eof();
			TOML_ASSERT_ASSUME(is_match(*cp, U'0', U'+', U'-'));
			push_parse_scope("hexadecimal floating-point"sv);

#if TOML_LANG_UNRELEASED // toml/issues/562 (hexfloats)

			const auto begin_pos = current_position();
			reader.keep();

			// sign
			const bool has_sign = is_match(*cp, U'+', U'-');
			const int sign		= *cp == U'-' ? -1 : 1;
			if (has_sign)
				advance_and_return_if_error_or_unexpected_eof({});

			// '0'
			if (*cp != U'0')
				set_error_and_return_default("expected '0', saw '"sv, *cp, "'"sv);
			advance_and_return_if_error_or_unexpected_eof({});

			// 'x' or 'X'
			if (!is_match(*cp, U'x', U'X'))
				set_error_and_return_default("expected 'x' or 'X', saw '"sv, *cp, "'"sv);
			advance_and_return_if_error_or_unexpected_eof({});

			// the forms of a C++ hexadecimal floating literal; one side of the point can be empty:
			// (<HEX DIGITS> [.]? | <HEX DIGITS>? [.] <HEX DIGITS>) [pP] [+-]? <DEC DIGITS>

			// consume value fragments
			size_t fragment_lengths[] = {
				0u, // mantissa, whole part
				0u, // mantissa, fractional part
				0u	// exponent
			};
			size_t* current_fragment	 = fragment_lengths;
			char32_t prev				 = {};
			bool has_underscores		 = {};
			const auto expected_exponent = [&]() noexcept
			{
				return is_match(prev, U'p', U'P') ? "expected exponent digit or sign, saw '"sv
												  : "expected exponent digit, saw '"sv;
			};
			const auto expected_mantissa = [&]() noexcept
			{
				return current_fragment == fragment_lengths ? "expected hexadecimal digit or '.', saw '"sv
															: "expected hexadecimal digit or exponent, saw '"sv;
			};
			while (!is_eof() && !is_value_terminator(*cp))
			{
				if (*cp == U'_')
				{
					if (!is_hexadecimal_digit(prev))
						set_error_and_return_default("underscores may only follow digits"sv);

					has_underscores = true;
					prev			= *cp;
					advance_and_return_if_error({});
					continue;
				}
				if (prev == U'_' && !is_hexadecimal_digit(*cp))
					set_error_and_return_default("underscores must be followed by digits"sv);
				else if (*cp == U'.')
				{
					// 0x10.0p-.0 (exponent cannot have '.')
					if (current_fragment == fragment_lengths + 2)
						set_error_and_return_default(expected_exponent(), "."sv, "'"sv);

					// 0x10.0.p-0 (multiple '.')
					else if (current_fragment == fragment_lengths + 1)
						set_error_and_return_default("expected hexadecimal digit or exponent, saw '.'"sv);

					else
						current_fragment++;
				}
				else if (is_match(*cp, U'p', U'P'))
				{
					// 0x10.0pp-0 (multiple 'p')
					if (current_fragment == fragment_lengths + 2)
						set_error_and_return_default(expected_exponent(), *cp, "'"sv);

					// 0x.p-0 (mantissa is just '.')
					else if (fragment_lengths[0] == 0u && fragment_lengths[1] == 0u)
						set_error_and_return_default("expected hexadecimal digit, saw '"sv, *cp, "'"sv);

					else
						current_fragment = fragment_lengths + 2;
				}
				else if (is_match(*cp, U'+', U'-'))
				{
					// 0x-10.0p-0 (sign in mantissa)
					if (current_fragment != fragment_lengths + 2)
						set_error_and_return_default(expected_mantissa(), *cp, "'"sv);

					// 0x10.0p0- (misplaced exponent sign)
					else if (!is_match(prev, U'p', U'P'))
						set_error_and_return_default("expected exponent digit, saw '"sv, *cp, "'"sv);
				}
				else if (current_fragment < fragment_lengths + 2 && !is_hexadecimal_digit(*cp))
					set_error_and_return_default(expected_mantissa(), *cp, "'"sv);
				else if (current_fragment == fragment_lengths + 2 && !is_decimal_digit(*cp))
					set_error_and_return_default(expected_exponent(), *cp, "'"sv);
				else
					(*current_fragment)++;

				prev = *cp;
				advance_and_return_if_error({});
			}

			// sanity-check ending state
			if (current_fragment != fragment_lengths + 2 || *current_fragment == 0u)
			{
				set_error_and_return_if_eof({});
				set_error_and_return_default("missing exponent"sv);
			}
			else if (prev == U'_')
				set_error_and_return_default("underscores must be followed by digits"sv);

			const auto text		= take_kept_number(has_underscores);
			const double result = hex_to_double(text.substr(has_sign ? 3u : 2u));
			if (result > (std::numeric_limits<double>::max)())
				set_error_at_and_return_default(begin_pos, "'"sv, text, "' is not representable in 64 bits"sv);
			return result * sign;

#else // !TOML_LANG_UNRELEASED

			set_error_and_return_default("hexadecimal floating-point values are not supported in "
										 "TOML " TOML_MAKE_STRING(TOML_LANG_MAJOR) "." TOML_MAKE_STRING(TOML_LANG_MINOR) "." TOML_MAKE_STRING(TOML_LANG_PATCH) " and earlier"sv);

#endif // !TOML_LANG_UNRELEASED
		}

		template <uint64_t Base>
		TOML_NODISCARD
		TOML_NEVER_INLINE
		int64_t parse_integer()
		{
			return_if_error({});
			assert_not_eof();
			using traits = parse_integer_traits<Base>;
			push_parse_scope(traits::scope_qualifier);

			const auto begin_pos = current_position();

			const std::string_view sign_text =
				traits::is_signed && is_match(*cp, U'+', U'-') ? (*cp == U'-' ? "-"sv : "+"sv) : ""sv;
			const bool negative = traits::is_signed && *cp == U'-';
			if constexpr (traits::is_signed)
			{
				if (is_match(*cp, U'+', U'-'))
					advance_and_return_if_error_or_unexpected_eof({});
			}

			[[maybe_unused]] const auto digits_pos = current_position();

			if constexpr (Base == 10)
			{
				if (!traits::is_digit(*cp))
					set_error_and_return_default("expected "sv, traits::digit_name, ", saw '"sv, *cp, "'"sv);
			}
			else
			{
				// '0'
				if (*cp != U'0')
					set_error_and_return_default("expected '0', saw '"sv, *cp, "'"sv);
				advance_and_return_if_error_or_unexpected_eof({});

				// 'b', 'o', 'x'
				if (*cp != traits::prefix_codepoint)
					set_error_and_return_default("expected '"sv, traits::prefix, "', saw '"sv, *cp, "'"sv);
				advance_and_return_if_error_or_unexpected_eof({});

				if (!traits::is_digit(*cp))
					set_error_and_return_default("expected "sv, traits::digit_name, ", saw '"sv, *cp, "'"sv);
			}

			// consume digits
			reader.keep();
			char32_t prev		 = {};
			bool has_underscores = {};
			while (!is_eof() && !is_value_terminator(*cp))
			{
				if (*cp == U'_')
				{
					if (!traits::is_digit(prev))
						set_error_and_return_default("underscores may only follow digits"sv);

					has_underscores = true;
					prev			= *cp;
					advance_and_return_if_error({});
					continue;
				}
				if TOML_UNLIKELY(prev == U'_' && !traits::is_digit(*cp))
					set_error_and_return_default("underscores must be followed by digits"sv);
				else if TOML_UNLIKELY(!traits::is_digit(*cp))
					set_error_and_return_default("expected "sv, traits::digit_name, ", saw '"sv, *cp, "'"sv);

				prev = *cp;
				advance_and_return_if_error({});
			}

			// sanity check ending state
			if (prev == U'_')
				set_error_and_return_default("underscores must be followed by digits"sv);
			const auto digits = take_kept_number(has_underscores);

			// decimal integers do not allow leading zeroes (bin, oct and hex do)
			if constexpr (Base == 10)
			{
				if TOML_UNLIKELY(digits.length() > 1u && digits[0] == '0')
					set_error_at_and_return_default(digits_pos, "leading zeroes are prohibited"sv);
			}

			int64_t result = {};
			if TOML_UNLIKELY(!digits_to_int64<Base>(digits, negative, result))
				set_error_at_and_return_default(begin_pos,
												"'"sv,
												sign_text,
												traits::full_prefix,
												digits,
												"' is not representable as a signed 64-bit integer"sv);

			return result;
		}

		TOML_NODISCARD
		TOML_NEVER_INLINE
		date parse_date(bool part_of_datetime = false)
		{
			return_if_error({});
			assert_not_eof();
			TOML_ASSERT_ASSUME(is_decimal_digit(*cp));
			push_parse_scope("date"sv);

			// "YYYY"
			uint32_t digits[4];
			if (!consume_digit_sequence(digits, 4u))
				set_error_and_return_default("expected 4-digit year, saw '"sv, *cp, "'"sv);
			const auto year = digits[3] + (digits[2] * 10u) + (digits[1] * 100u) + (digits[0] * 1000u);
			set_error_and_return_if_eof({});

			// '-'
			if (*cp != U'-')
				set_error_and_return_default("expected '-', saw '"sv, *cp, "'"sv);
			advance_and_return_if_error_or_unexpected_eof({});

			// "MM"
			const auto month = consume_two_digits("month"sv, 1u, 12u);
			return_if_error({});
			set_error_and_return_if_eof({});

			// '-'
			if (*cp != U'-')
				set_error_and_return_default("expected '-', saw '"sv, *cp, "'"sv);
			advance_and_return_if_error_or_unexpected_eof({});

			// "DD"
			const auto day = consume_two_digits("day"sv, 1u, days_in_month(year, month));
			return_if_error({});

			if (!part_of_datetime && !is_eof() && !is_value_terminator(*cp))
				set_error_and_return_default("expected end of value, saw '"sv, *cp, "'"sv);

			return { year, month, day };
		}

		TOML_NODISCARD
		TOML_NEVER_INLINE
		time parse_time(bool part_of_datetime = false)
		{
			return_if_error({});
			assert_not_eof();
			TOML_ASSERT_ASSUME(is_decimal_digit(*cp));
			push_parse_scope("time"sv);

			static constexpr size_t max_digits = 9;
			uint32_t digits[max_digits];

			// "HH"
			const auto hour = consume_two_digits("hour"sv, 0u, 23u);
			return_if_error({});
			set_error_and_return_if_eof({});

			// ':'
			if (*cp != U':')
				set_error_and_return_default("expected ':', saw '"sv, *cp, "'"sv);
			advance_and_return_if_error_or_unexpected_eof({});

			// "MM"
			const auto minute = consume_two_digits("minute"sv, 0u, 59u);
			return_if_error({});
			time result{ hour, minute };

			// ':' (seconds are optional from toml 1.1.0)
#if TOML_LANG_AT_LEAST(1, 1, 0)
			if (is_eof() || is_value_terminator(*cp) || (part_of_datetime && is_match(*cp, U'+', U'-', U'Z', U'z')))
				return result;
#else
			set_error_and_return_if_eof({});
#endif
			if (*cp != U':')
				set_error_and_return_default("expected ':', saw '"sv, *cp, "'"sv);
			advance_and_return_if_error_or_unexpected_eof({});

			// "SS"
			const auto second_pos = current_position();
			const auto second	  = consume_two_digits("second"sv, 0u, 60u);
			return_if_error({});
			if (second == 60u && minute != 59u && !part_of_datetime)
				set_error_at_and_return_default(second_pos,
												"second 60 (a leap second) is only valid at minute 59, saw minute "sv,
												minute);
			result.second = static_cast<decltype(result.second)>(second);

			// '.' (early-exiting is allowed; fractional is optional)
			if (is_eof() || is_value_terminator(*cp) || (part_of_datetime && is_match(*cp, U'+', U'-', U'Z', U'z')))
				return result;
			if (*cp != U'.')
				set_error_and_return_default("expected '.', saw '"sv, *cp, "'"sv);
			advance_and_return_if_error_or_unexpected_eof({});

			// "FFFFFFFFF"
			const size_t digit_count = consume_variable_length_digit_sequence(digits, max_digits);
			if (!digit_count)
			{
				set_error_and_return_if_eof({});
				set_error_and_return_default("expected fractional digits, saw '"sv, *cp, "'"sv);
			}
			while (!is_eof() && is_decimal_digit(*cp))
				advance_and_return_if_error({});
			if (!is_eof() && !part_of_datetime && !is_value_terminator(*cp))
				set_error_and_return_default("expected end of value, saw '"sv, *cp, "'"sv);
			uint32_t value = {};
			for (size_t i = 0; i < digit_count; i++)
				value = (value * 10u) + digits[i];
			for (auto i = digit_count; i < max_digits; i++) // implicit zeros
				value *= 10u;
			result.nanosecond = value;
			return result;
		}

		TOML_NODISCARD
		time_offset parse_time_offset()
		{
			return_if_error({});
			assert_not_eof();
			TOML_ASSERT_ASSUME(is_match(*cp, U'+', U'-'));
			push_parse_scope("date-time offset"sv);

			// sign
			const int sign = *cp == U'-' ? -1 : 1;
			advance_and_return_if_error_or_unexpected_eof({});

			// "HH"
			const auto hour = static_cast<int>(consume_two_digits("hour"sv, 0u, 23u));
			return_if_error({});
			set_error_and_return_if_eof({});

			// ':'
			if (*cp != U':')
				set_error_and_return_default("expected ':', saw '"sv, *cp, "'"sv);
			advance_and_return_if_error_or_unexpected_eof({});

			// "MM"
			const auto minute = static_cast<int>(consume_two_digits("minute"sv, 0u, 59u));
			return_if_error({});

			time_offset offset{};
			offset.minutes = static_cast<decltype(offset.minutes)>(((hour * 60) + minute) * sign);
			return offset;
		}

		TOML_NODISCARD
		TOML_NEVER_INLINE
		date_time parse_date_time()
		{
			return_if_error({});
			assert_not_eof();
			TOML_ASSERT_ASSUME(is_decimal_digit(*cp));
			push_parse_scope("date-time"sv);

			// "YYYY-MM-DD"
			const auto date_part = parse_date(true);
			return_if_error({});
			set_error_and_return_if_eof({});

			// ' ', 'T' or 't'
			if (!is_match(*cp, U' ', U'T', U't'))
				set_error_and_return_default("expected space, 'T' or 't', saw '"sv, *cp, "'"sv);
			advance_and_return_if_error_or_unexpected_eof({});

			// "HH:MM:SS.FFFFFFFFF"
			if TOML_UNLIKELY(!is_decimal_digit(*cp))
				set_error_and_return_default("expected 2-digit hour, saw '"sv, *cp, "'"sv);
			const auto time_pos	 = current_position();
			const auto time_part = parse_time(true);
			return_if_error({});
			const source_position second_pos{ time_pos.line, static_cast<source_index>(time_pos.column + 6u) };

			// no offset
			if (is_eof() || is_value_terminator(*cp))
			{
				if (time_part.second == 60u && time_part.minute != 59u)
					set_error_at_and_return_default(
						second_pos,
						"second 60 (a leap second) is only valid at minute 59, saw minute "sv,
						static_cast<unsigned>(time_part.minute));
				return { date_part, time_part };
			}

			// zero offset ('Z' or 'z')
			time_offset offset{};
			if (is_match(*cp, U'Z', U'z'))
				advance_and_return_if_error({});

			// explicit offset ("+/-HH:MM")
			else if (is_match(*cp, U'+', U'-'))
			{
				offset = parse_time_offset();
				return_if_error({});
			}

			if (!is_eof() && !is_value_terminator(*cp))
				set_error_and_return_default("expected end of value, saw '"sv, *cp, "'"sv);

			if (time_part.second == 60u)
			{
				const int utc_minutes = (time_part.hour * 60) + time_part.minute - offset.minutes;
				const int utc_minute  = ((utc_minutes % 60) + 60) % 60;
				if (utc_minute != 59)
					set_error_at_and_return_default(
						second_pos,
						"second 60 (a leap second) is only valid at minute 59 UTC, saw minute "sv,
						utc_minute,
						" UTC"sv);
				const int utc_hour = (((utc_minutes % 1440) + 1440) % 1440) / 60;
				if (utc_hour != 23)
					set_error_at_and_return_default(
						second_pos,
						"second 60 (a leap second) is only valid at 23:59 UTC, saw hour "sv,
						utc_hour,
						" UTC"sv);
			}

			return { date_part, time_part, offset };
		}

		// the three functions below are force-inlined because deep call chains defeat return prediction.
		// before adding a second call site to one, drop TOML_ALWAYS_INLINE or measure the code size again

		// one call site: parse_value_known_prefixes()
		TOML_NODISCARD
		TOML_ALWAYS_INLINE
		node_ptr parse_array();

		// one call site: parse_value_known_prefixes()
		TOML_NODISCARD
		TOML_ALWAYS_INLINE
		node_ptr parse_inline_table();

		// one call site: parse_value()
		TOML_NODISCARD
		TOML_ALWAYS_INLINE
		node_ptr parse_value_known_prefixes()
		{
			return_if_error({});
			assert_not_eof();
			TOML_ASSERT_ASSUME(!is_control_character(*cp));
			TOML_ASSERT_ASSUME(*cp != U'_');

			switch (cp->value)
			{
				// arrays
				case U'[': return parse_array();

				// inline tables
				case U'{': return parse_inline_table();

				// floats beginning with '.'
				case U'.': return node_ptr{ new value{ parse_float() } };

				// strings
				case U'"': [[fallthrough]];
				case U'\'':
					if (auto val = parse_plain_string())
						return val;
					return_if_error({});
					return node_ptr{ new value{ parse_string().value } };

				default:
				{
					const auto cp_upper = static_cast<char32_t>(static_cast<uint_least32_t>(cp->value) & ~0x20u);

					// bools
					if (is_match(cp_upper, U'F', U'T'))
						return node_ptr{ new value{ parse_boolean() } };

					// inf/nan
					if (is_match(cp_upper, U'I', U'N'))
						return node_ptr{ new value{ parse_inf_or_nan() } };

					return nullptr;
				}
			}
			TOML_UNREACHABLE;
		}

		// NOLINTNEXTLINE(cppcoreguidelines-use-enum-class)
		enum TOML_CLOSED_FLAGS_ENUM value_traits : int
		{
			has_nothing	 = 0,
			has_digits	 = 1,
			has_b		 = 1 << 1, // as second char only (0b)
			has_e		 = 1 << 2, // only float exponents
			has_o		 = 1 << 3, // as second char only (0o)
			has_p		 = 1 << 4, // only hexfloat exponents
			has_t		 = 1 << 5,
			has_x		 = 1 << 6, // as second or third char only (0x, -0x, +0x)
			has_z		 = 1 << 7,
			has_colon	 = 1 << 8,
			has_plus	 = 1 << 9,
			has_minus	 = 1 << 10,
			has_dot		 = 1 << 11,
			begins_sign	 = 1 << 12,
			begins_digit = 1 << 13,
			begins_zero	 = 1 << 14,
		};

		// what looking ahead from the start of a value found
		struct scanned_value
		{
			static constexpr size_t max_chars = 8;

			value_traits traits		  = has_nothing;
			char32_t chars[max_chars] = {}; // the first few, without the digit separators
			size_t char_count		  = {};
			bool is_lone_sign		  = {}; // with nothing after it in the document

			TOML_PURE_INLINE_GETTER
			bool has_any(int t) const noexcept
			{
				return (traits & t) != has_nothing;
			}

			TOML_PURE_INLINE_GETTER
			bool has_none(int t) const noexcept
			{
				return (traits & t) == has_nothing;
			}

			TOML_PURE_INLINE_GETTER
			bool has_all(int t) const noexcept
			{
				return (traits & t) == t;
			}

			TOML_PURE_INLINE_GETTER
			bool has_only_date_traits() const noexcept
			{
				return (traits | begins_zero) == (has_digits | has_minus | begins_digit | begins_zero);
			}

			TOML_ALWAYS_INLINE
			void add_trait(int t) noexcept
			{
				traits = static_cast<value_traits>(traits | t);
			}
		};

		// false if the value begins with neither a digit nor a sign
		TOML_NODISCARD
		bool scan_value(scanned_value& scanned)
		{
			assert_not_eof();

			// examine the first character to get the 'begins with' traits
			// (good fail-fast opportunity; all the remaining types begin with numeric digits or signs)
			if (is_decimal_digit(*cp))
			{
				scanned.add_trait(begins_digit);
				if (*cp == U'0')
					scanned.add_trait(begins_zero);
			}
			else if (is_match(*cp, U'+', U'-'))
				scanned.add_trait(begins_sign);
			else
				return false;

			// the traits each ascii character adds, plus two flags for the scan loop
			static constexpr unsigned ends_value_bit = 1u << 16;
			static constexpr unsigned positional_bit = 1u << 17;
			static constexpr unsigned traits_mask	 = ends_value_bit - 1u;
			struct ascii_classes
			{
				unsigned of[128] = {};

				constexpr ascii_classes() noexcept
				{
					for (unsigned c = U'0'; c <= U'9'; c++)
						of[c] = has_digits;
					for (const char32_t c : { U'b', U'e', U'o', U'p', U'x' })
						of[c] = of[c - 32u] = positional_bit;
					of[U't'] = of[U'T'] = has_t;
					of[U'z'] = of[U'Z'] = has_z;
					of[U'+']			= has_plus;
					of[U'-']			= has_minus;
					of[U'.']			= has_dot;
					of[U':']			= has_colon;
					for (char32_t c = 0; c < 128u; c++)
						if (is_value_terminator(c))
							of[c] = ends_value_bit;
				}
			};
			static constexpr ascii_classes classes{};

			// scan the rest of the value to determine the remaining traits
			auto la				  = reader.lookahead();
			const auto ends_value = [&]() noexcept
			{
				return la.value < 128u ? (classes.of[la.value] & ends_value_bit) != 0u
									   : la.value >= eof_mark || is_value_terminator(la.value);
			};
			const auto scan = [&]() noexcept(!TOML_COMPILER_HAS_EXCEPTIONS)
			{
				if (ends_value())
					return;

				// kept in registers: the scan writes through scanned only once, at the end
				auto traits		= static_cast<unsigned>(scanned.traits);
				auto char_count = scanned.char_count;
				const auto add	= [&](char32_t c) noexcept
				{
					if (char_count < scanned_value::max_chars)
						scanned.chars[char_count] = c;
					char_count += c != U'_'; // digit separators are not kept

					const auto cls = c < 128u ? classes.of[c] : 0u;
					traits |= cls & traits_mask;
					if (!(cls & positional_bit))
						return;
					const auto has = [&](unsigned t) noexcept { return (traits & t) != 0u; };
					switch (static_cast<char32_t>(c | 32u))
					{
						case U'b':
							if (char_count == 2u && has(begins_zero))
								traits |= has_b;
							break;

						case U'e':
							if (char_count > 1u && !has(has_b | has_o | has_p | has_t | has_x | has_z | has_colon)
								&& (!has(has_plus | has_minus) || has(begins_sign)))
								traits |= has_e;
							break;

						case U'o':
							if (char_count == 2u && has(begins_zero))
								traits |= has_o;
							break;

						case U'p':
							if (has(has_x))
								traits |= has_p;
							break;

						case U'x':
							if ((char_count == 2u && has(begins_zero))
								|| (char_count == 3u && has(begins_sign) && scanned.chars[1] == U'0'))
								traits |= has_x;
							break;

						default: TOML_UNREACHABLE;
					}
				};

				// ascii bytes already read are scanned by index, so the loop carries nothing through memory
				const auto text	 = reader.buffered();
				const auto start = reader.lookahead().offset;
				do
				{
					auto i = static_cast<size_t>(la.offset - start);
					if (la.count != 1u || la.value >= 128u || i >= text.length())
					{
						add(la.value);
						reader.step(la);
						continue;
					}

					auto c = la.value;
					for (;;)
					{
						add(c);
						i++;
						if (i >= text.length())
							break;
						c = static_cast<unsigned char>(text[i]);
						if (c >= 128u || (classes.of[c] & ends_value_bit))
							break;
					}
					if (i < text.length() && static_cast<unsigned char>(text[i]) < 128u)
						la = { start + i, 1u, static_cast<unsigned char>(text[i]) };
					else
					{
						la = { start + i - 1u, 1u, U'\0' };
						reader.step(la);
					}
				}
				while (!ends_value());

				scanned.traits	   = static_cast<value_traits>(traits);
				scanned.char_count = char_count;
			};
			scan();

			scanned.is_lone_sign =
				scanned.has_any(begins_sign) && la.value == eof_mark && la.offset == reader.lookahead().offset + 1u;

			// "YYYY-MM-DD"
			static constexpr size_t date_length = 10u;

			// force further scanning if this could have been a date-time with a space instead of a T
			if (scanned.char_count == date_length //
				&& scanned.has_only_date_traits() //
				&& scanned.chars[4] == U'-'		  //
				&& scanned.chars[7] == U'-'		  //
				&& la.value == U' ')
			{
				reader.step(la);
				if (is_decimal_digit(la.value))
				{
					const auto pre_scan_traits = scanned.traits;
					scanned.add_trait(has_t);
					scanned.char_count += 2u; // the space and the digit

					reader.step(la);
					scan();

					// nothing else was added
					if (scanned.char_count == date_length + 2u)
						scanned.traits = pre_scan_traits;
				}
			}

			return true;
		}

		template <uint64_t Base>
		TOML_NODISCARD
		node_ptr parse_prefixed_integer(value_flags flags)
		{
			node_ptr val{ new value{ parse_integer<Base>() } };
			node::ref_cast<int64_t>(*val).flags(flags);
			return val;
		}

		TOML_NODISCARD
		node_ptr parse_scanned_value(const scanned_value& scanned)
		{
			return_if_error({});
			assert_not_eof();

			if (scanned.is_lone_sign)
			{
				advance_and_return_if_error({}); // skip the sign, so the error is at the end-of-file
				set_eof_error();
				return_after_error({});
			}

			if (scanned.has_any(begins_sign) && scanned.has_none(has_p) && scanned.chars[1] == U'0')
			{
				const auto prefix = static_cast<char32_t>(scanned.chars[2] | 32u);
				if (is_match(prefix, U'x', U'o', U'b'))
					set_error_and_return_default("signs are prohibited on "sv,
												 prefix == U'x'	  ? "hexadecimal"sv
												 : prefix == U'o' ? "octal"sv
																  : "binary"sv,
												 " integers"sv);
			}

			// a malformed value can match more than one of these; the order picks the parser with the most useful error

			// 0x10p0, -0x10.1p+0
			if (scanned.has_any(has_p))
				return node_ptr{ new value{ parse_hex_float() } };

			if (scanned.has_any(has_x))
				return parse_prefixed_integer<16>(value_flags::format_as_hexadecimal);
			if (scanned.has_any(has_o))
				return parse_prefixed_integer<8>(value_flags::format_as_octal);
			if (scanned.has_any(has_b))
				return parse_prefixed_integer<2>(value_flags::format_as_binary);

			// 1e1, -1.0e+1
			if (scanned.has_any(has_e) || (scanned.has_any(begins_digit) && scanned.chars[1] == U'.'))
				return node_ptr{ new value{ parse_float() } };

			if (scanned.has_any(begins_digit))
			{
				const bool year_then_dash = scanned.chars[4] == U'-';

				// YYYY-MM-DDTHH:MM, YYYY-MM-DD HH:MM:SS.FFFFFF+HH:MM
				if (scanned.has_all(has_minus | has_colon | has_t)
					|| (year_then_dash && scanned.has_any(has_t | has_colon)))
					return node_ptr{ new value{ parse_date_time() } };

				// YYYY-MM-DD
				if (year_then_dash || scanned.has_only_date_traits())
					return node_ptr{ new value{ parse_date() } };

				// HH:MM, HH:MM:SS.FFFFFF
				if (scanned.has_any(has_colon))
					return node_ptr{ new value{ parse_time() } };
			}
			else if (is_match(scanned.chars[1], U'i', U'n', U'I', U'N'))
				return node_ptr{ new value{ parse_inf_or_nan() } };

			if (scanned.has_any(has_dot))
				return node_ptr{ new value{ parse_float() } };
			return node_ptr{ new value{ parse_integer<10>() } };
		}

		// a decimal integer or float without underscores, read straight from the buffered bytes.
		// null for anything else, or for a value that doesn't convert, so scanning can deal with it
		TOML_NODISCARD
		node_ptr parse_plain_decimal()
		{
			const auto text = reader.buffered();
			if (text.empty())
				return {};
			const auto at = [&](size_t i) noexcept
			{ return static_cast<char32_t>(static_cast<unsigned char>(text[i])); };

			const bool negative	   = at(0) == U'-';
			const size_t int_begin = is_match(at(0), U'+', U'-') ? 1u : 0u;
			size_t i			   = int_begin;
			const auto skip_digits = [&]() noexcept
			{
				const auto begin = i;
				while (i < text.length() && is_decimal_digit(at(i)))
					i++;
				return i - begin;
			};

			const auto int_digits = skip_digits();
			if (!int_digits || (int_digits > 1u && text[int_begin] == '0'))
				return {};

			bool is_float = false;
			if (i < text.length() && text[i] == '.')
			{
				i++;
				if (!skip_digits())
					return {};
				is_float = true;
			}
			if (i < text.length() && (text[i] == 'e' || text[i] == 'E'))
			{
				i++;
				if (i < text.length() && (text[i] == '+' || text[i] == '-'))
					i++;
				if (!skip_digits())
					return {};
				is_float = true;
			}

			// what follows has to be known to end the value
			if (i >= text.length() || !is_value_terminator(at(i)))
				return {};

			const auto magnitude = text.substr(int_begin, i - int_begin);
			node_ptr val;
			if (is_float)
			{
				double result = {};
				if (!chars_to_double(magnitude, result))
					return {};
				val.reset(new value{ result * (negative ? -1 : 1) });
			}
			else
			{
				int64_t result = {};
				if (!digits_to_int64<10>(magnitude, negative, result))
					return {};
				val.reset(new value{ result });
			}

			advance_by(reader.ascii_run(i));
			return_if_error({});
			return val;
		}

		// a date, time or date-time, read straight from the buffered bytes.
		// null for anything else, or for one that needs a closer look, so scanning can deal with it
		TOML_NODISCARD
		node_ptr parse_plain_date_or_time()
		{
			const auto text = reader.buffered();
			auto rest		= text;
			auto val		= read_plain_date_or_time(rest);

			// what follows has to be known to end the value
			if (!val || rest.empty() || !is_value_terminator(static_cast<unsigned char>(rest[0])))
				return {};

			advance_by(reader.ascii_run(text.length() - rest.length()));
			return_if_error({});
			return val;
		}

		// keeps the scanned value out of the frame that recursion repeats
		TOML_NODISCARD
		TOML_NEVER_INLINE
		node_ptr parse_value_by_scanning()
		{
			// HH:... or YYYY-...
			if (const auto text = reader.buffered(); text.length() > 4u && (text[2] == ':' || text[4] == '-'))
			{
				if (auto val = parse_plain_date_or_time())
					return val;
				return_if_error({});
			}

			if (auto val = parse_plain_decimal())
				return val;
			return_if_error({});

			scanned_value scanned;
			if (!scan_value(scanned))
				return {};
			return parse_scanned_value(scanned);
		}

		TOML_NODISCARD
		node_ptr parse_value()
		{
			return_if_error({});
			assert_not_eof();
			TOML_ASSERT_ASSUME(!is_value_terminator(*cp));
			push_parse_scope("value"sv);

			const depth_counter_scope depth_counter{ nested_values };
			if TOML_UNLIKELY(nested_values > max_nested_values)
			{
				set_depth_error(current_position());
				return_after_error({});
			}

			// check if it begins with some control character
			// (note that this won't fail for a space; we're assuming we've called
			// consume_whitespace() and rejected value terminators before calling parse_value())
			if TOML_UNLIKELY(is_control_character(*cp))
				set_error_and_return_default("unexpected control character, saw '"sv, *cp, "'"sv);

			// underscores at the beginning
			if (*cp == U'_')
				set_error_and_return_default("leading underscores are prohibited"sv);

			const auto begin_pos = current_position();

			// detect the value type and parse accordingly,
			// starting with value types that can be detected
			// unambiguously from just one character.
			node_ptr val = parse_value_known_prefixes();
			return_if_error({});

			// value types from here down require more than one character to unambiguously identify
			// so scan ahead and collect a set of value 'traits'.
			if (!val)
			{
				val = parse_value_by_scanning();
				return_if_error({});
			}

			if (!val)
			{
				set_unknown_type_error(begin_pos);
				return_after_error({});
			}

			val->source_.begin = begin_pos;
			val->source_.end   = current_position(1);
			if (const auto& path = reader.source_path())
				val->source_.path = path;
			return val;
		}

		TOML_NEVER_INLINE
		bool parse_key()
		{
			return_if_error({});
			assert_not_eof();
			TOML_ASSERT_ASSUME(is_bare_key_character(*cp) || is_string_delimiter(*cp));
			push_parse_scope("key"sv);

			key_buffer.clear();

			while (!is_error())
			{
				const auto key_begin	= current_position();
				auto& buffer			= key_buffer.buffer;
				const auto value_offset = buffer.length();

				// bare_key_segment
				if (is_bare_key_character(*cp))
				{
					parse_bare_key_segment();
					return_if_error({});

					const parse_key_buffer::span value{ value_offset, buffer.length() - value_offset };
					key_buffer.segments.push_back({ value, value, key_begin, current_position() });
				}

				// "quoted key segment"
				else if (is_string_delimiter(*cp))
				{
					reader.keep();
					const parsed_string str = parse_string();
					return_if_error({});

					if (str.was_multi_line)
						set_error_at_and_return_default(key_begin,
														"multi-line strings are prohibited in "sv,
														key_buffer.empty() ? ""sv : "dotted "sv,
														"keys"sv);

					const auto source = reader.take_kept();
					buffer.append(str.value).append(source);
					key_buffer.segments.push_back({ { value_offset, str.value.length() },
													{ value_offset + str.value.length(), source.length() },
													key_begin,
													current_position() });
				}

				// ???
				else
					set_error_and_return_default("expected bare key starting character or string delimiter, saw '"sv,
												 *cp,
												 "'"sv);

				// whitespace following the key segment
				consume_whitespace();

				if TOML_UNLIKELY(nested_values + key_buffer.size() > max_nested_values)
				{
					set_depth_error(key_begin);
					return_after_error({});
				}

				// eof or no more key to come
				if (is_eof() || *cp != U'.')
					break;

				// was a dotted key - go around again
				advance_past_whitespace();
				return_if_error({});
				set_error_and_return_if_eof({});
			}
			return_if_error({});
			return true;
		}

		// a table's entries, looked up and inserted without the copies that the public functions need
		using table_entry = table::map_iterator;

		// false if the key is new, and then the entry is the one that it goes before
		TOML_NODISCARD
		static bool find_entry(table& tbl, std::string_view key, table_entry& entry)
		{
			entry = tbl.get_lower_bound(key);
			return entry != tbl.map_.end() && entry->first == key;
		}

		// makes the key from a segment of key_buffer. the value is null
		TOML_NODISCARD
		node_ptr& insert_segment(table& tbl, table_entry before, size_t segment_index)
		{
			TOML_ASSERT(key_buffer.size() > segment_index);

			const auto& segment = key_buffer.segments[segment_index];
			const auto entry	= tbl.map_.emplace_hint(
				before,
				std::piecewise_construct,
				std::forward_as_tuple(key_buffer[segment_index],
									  source_region{ segment.begin, segment.end, reader.source_path() }),
				std::forward_as_tuple());
			return entry->second;
		}

		// Container is table or array
		template <typename Container>
		TOML_NODISCARD
		Container& insert_container(table& tbl, table_entry before, size_t segment_index, const source_region& region)
		{
			auto& val		   = insert_segment(tbl, before, segment_index);
			auto* container	   = new Container{};
			val				   = node_ptr{ container };
			container->source_ = region;
			return *container;
		}

		struct table_header
		{
			source_region region;
			bool is_table_array;
		};

		// leaves the header's key in key_buffer
		TOML_NODISCARD
		table_header read_table_header()
		{
			return_if_error({});
			assert_not_eof();
			TOML_ASSERT_ASSUME(*cp == U'[');

			const auto begin_pos = current_position();
			bool is_table_array	 = {};

			// skip first '['
			advance_and_return_if_error_or_unexpected_eof({});

			// skip past any whitespace that followed the '['
			const bool had_leading_whitespace = consume_whitespace();
			return_if_error({});
			set_error_and_return_if_eof({});

			// skip second '[' (if present)
			if (*cp == U'[')
			{
				if (had_leading_whitespace)
					set_error_and_return_default(
						"[[array-of-tables]] brackets must be contiguous (i.e. [ [ this ] ] is prohibited)"sv);

				is_table_array = true;
				advance_and_return_if_error_or_unexpected_eof({});

				// skip past any whitespace that followed the '['
				consume_whitespace();
				return_if_error({});
				set_error_and_return_if_eof({});
			}

			// check for a premature closing ']'
			if (*cp == U']')
				set_error_and_return_default("tables with blank bare keys are prohibited"sv);

			if (!is_bare_key_character(*cp) && !is_string_delimiter(*cp))
				set_error_and_return_default("expected bare key starting character or string delimiter, saw '"sv,
											 *cp,
											 "'"sv);

			// get the actual key
			nested_values = {};
			parse_key();
			return_if_error({});
			set_error_and_return_if_eof({});

			// consume the closing ']'
			if (*cp != U']')
				set_error_and_return_default("expected ']', saw '"sv, *cp, "'"sv);
			if (is_table_array)
			{
				advance_and_return_if_error_or_unexpected_eof({});
				if (*cp != U']')
					set_error_and_return_default("expected ']', saw '"sv, *cp, "'"sv);
			}
			advance_and_return_if_error({});
			const auto end_pos = current_position(1);

			// handle the rest of the line after the header
			consume_rest_of_line();
			return_if_error({});

			return { source_region{ begin_pos, end_pos, reader.source_path() }, is_table_array };
		}

		struct table_header_parent
		{
			table* tbl;
			size_t depth;
		};

		TOML_NODISCARD
		table_header_parent find_or_create_table_header_parent(const source_region& header_region)
		{
			return_if_error({});
			TOML_ASSERT(!key_buffer.empty());

			// check if each parent is a table/table array, or can be created implicitly as a table.
			table* parent = &root;
			size_t depth  = {};
			for (size_t i = 0, e = key_buffer.size() - 1u; i < e; i++)
			{
				const std::string_view segment = key_buffer[i];
				table_entry entry;

				// parent already existed
				if (find_entry(*parent, segment, entry))
				{
					node& p = *entry->second;

					if (auto tbl = p.as_table())
					{
						// adding to closed inline tables is illegal
						if (tbl->is_inline())
							set_error_at_and_return_default(header_region.begin,
															"cannot insert '"sv,
															to_sv(key_buffer.text()),
															"' into existing inline table"sv);

						parent = tbl;
						depth++;
					}
					else if (auto arr = p.as_array(); arr && table_arrays.contains(arr))
					{
						// table arrays are a special case;
						// the spec dictates we select the most recently declared element in the array.
						TOML_ASSERT(!arr->empty());
						TOML_ASSERT(arr->back().is_table());
						parent = &node::ref_cast<table>(arr->back());
						depth += 2u; // the array and its element
					}
					else
						set_error_at_and_return_default(key_buffer.segments[i].begin,
														"cannot redefine existing "sv,
														to_sv(p.type()),
														" '"sv,
														segment,
														"' as table"sv);
				}

				// need to create a new implicit table
				else
				{
					parent = &insert_container<table>(*parent, entry, i, header_region);
					implicit_tables.insert(parent);
					depth++;
				}
			}

			return { parent, depth };
		}

		TOML_NODISCARD
		TOML_NEVER_INLINE
		table* parse_table_header()
		{
			return_if_error({});
			assert_not_eof();
			TOML_ASSERT_ASSUME(*cp == U'[');
			push_parse_scope("table header"sv);

			// dotted keys can only add to tables that their own section defined
			dotted_key_tables.clear();

			const auto header = read_table_header();
			return_if_error({});

			const auto parent_and_depth = find_or_create_table_header_parent(header.region);
			return_if_error({});
			table* const parent = parent_and_depth.tbl;

			nested_values = parent_and_depth.depth + (header.is_table_array ? 2u : 1u);
			if TOML_UNLIKELY(nested_values > max_nested_values)
			{
				set_depth_error(header.region.begin);
				return_after_error({});
			}

			table_entry entry;

			// if there was already a matching node some sanity checking is necessary;
			// this is ok if we're making an array and the existing element is already an array (new element)
			// or if we're making a table and the existing element is an implicitly-created table (promote it),
			// otherwise this is a redefinition error.
			if (find_entry(*parent, key_buffer.back(), entry))
			{
				node& matching_node = *entry->second;
				if (auto arr = matching_node.as_array(); header.is_table_array && arr && table_arrays.contains(arr))
				{
					table& tbl		 = arr->emplace_back<table>();
					tbl.source_		 = header.region;
					arr->source_.end = header.region.end; // headers come in document order
					return &tbl;
				}

				if (auto tbl = matching_node.as_table(); !header.is_table_array && tbl && implicit_tables.contains(tbl))
				{
					implicit_tables.erase(tbl);
					tbl->source_ = header.region;
					return tbl;
				}

				// if we get here it's a redefinition error.
				if (!header.is_table_array && matching_node.type() == node_type::table)
					set_error_at_and_return_default(header.region.begin,
													"cannot redefine existing table '"sv,
													to_sv(key_buffer.text()),
													"'"sv);

				set_error_at_and_return_default(header.region.begin,
												"cannot redefine existing "sv,
												to_sv(matching_node.type()),
												" '"sv,
												to_sv(key_buffer.text()),
												"' as "sv,
												header.is_table_array ? "array-of-tables"sv : "table"sv);
			}

			// there was no matching node, sweet - we can freely instantiate a new table/table array.
			const auto last_segment = key_buffer.size() - 1u;

			// if it's an array we need to make the array and its first table element,
			// set the starting regions, and return the table element
			if (header.is_table_array)
			{
				auto& tbl_arr = insert_container<array>(*parent, entry, last_segment, header.region);
				table_arrays.insert(&tbl_arr);

				table& tbl	= tbl_arr.emplace_back<table>();
				tbl.source_ = header.region;
				return &tbl;
			}

			// otherwise we're just making a table

			return &insert_container<table>(*parent, entry, last_segment, header.region);
		}

		TOML_NODISCARD
		table* find_or_create_dotted_key_parent(table* tbl)
		{
			return_if_error({});
			TOML_ASSERT(!key_buffer.empty());

			for (size_t i = 0, e = key_buffer.size() - 1u; i < e; i++)
			{
				const std::string_view segment = key_buffer[i];
				table_entry entry;

				// parent already existed
				if (find_entry(*tbl, segment, entry))
				{
					table* p = entry->second->as_table();

					if TOML_UNLIKELY(!p || !dotted_key_tables.contains(p))
					{
						// redefinition
						if (!p || !implicit_tables.contains(p))
							set_error_at_and_return_default(key_buffer.segments[i].begin,
															"cannot redefine existing "sv,
															to_sv(entry->second->type()),
															" '"sv,
															segment,
															"' as dotted key-value pair"sv);

						// the dotted key defines the table, so a header can't any more
						implicit_tables.erase(p);
						dotted_key_tables.insert(p);
					}

					tbl = p;
				}

				// need to create a new table for the dotted key
				else
				{
					const auto& written = key_buffer.segments[i];
					tbl = &insert_container<table>(*tbl,
												   entry,
												   i,
												   source_region{ written.begin, written.end, reader.source_path() });
					dotted_key_tables.insert(tbl);
				}
			}

			return tbl;
		}

		// inserts a new bare key that is followed by ' = ' and a value, and moves to the value. null for any other key,
		// and then nothing has been read
		TOML_NODISCARD
		node_ptr* insert_plain_key(table& tbl)
		{
			static constexpr auto separator = " = "sv;

			if (!is_ascii_bare_key_character(*cp) || nested_values >= max_nested_values)
				return {};

			const auto text		  = reader.buffered();
			const auto key_length = reader.run<run_class::bare_key>().length;
			const auto length	  = key_length + separator.length();
			if (text.length() <= length || text.substr(key_length, separator.length()) != separator)
				return {};
			const auto next = static_cast<unsigned char>(text[length]);
			if (next >= 0x80u || is_value_terminator(next))
				return {};

			const auto begin = current_position();
			auto end		 = begin;
			end.column += static_cast<source_index>(key_length);
			const auto [entry, inserted] = tbl.map_.emplace(
				std::piecewise_construct,
				std::forward_as_tuple(text.substr(0, key_length), source_region{ begin, end, reader.source_path() }),
				std::forward_as_tuple());
			if (!inserted)
				return {};

			advance_by(reader.ascii_run(length));
			return &entry->second;
		}

		// inserts the key at the end of a possibly dotted key, and moves to the value
		TOML_NODISCARD
		TOML_NEVER_INLINE
		node_ptr* insert_key(table* tbl)
		{
			return_if_error({});

			// read the key into the key buffer
			parse_key();
			return_if_error({});
			TOML_ASSERT(key_buffer.size() >= 1u);
			set_error_and_return_if_eof({});

			// '='
			if (*cp != U'=')
				set_error_and_return_default("expected '=', saw '"sv, *cp, "'"sv);
			advance_past_whitespace();
			return_if_error({});
			set_error_and_return_if_eof({});

			// check that the next character could actually be a value
			if (is_value_terminator(*cp))
				set_error_and_return_default("expected value, saw '"sv, *cp, "'"sv);

			// if it's a dotted kvp we need to spawn the parent sub-tables if necessary,
			// and set the target table to the second-to-last one in the chain
			tbl = find_or_create_dotted_key_parent(tbl);
			return_if_error({});

			// ensure this isn't a redefinition
			table_entry entry;
			if (find_entry(*tbl, key_buffer.back(), entry))
				set_error_at_and_return_default(key_buffer.segments[0].begin,
												"cannot redefine existing "sv,
												to_sv(entry->second->type()),
												" '"sv,
												to_sv(key_buffer.text()),
												"'"sv);

			return &insert_segment(*tbl, entry, key_buffer.size() - 1u);
		}

		TOML_NEVER_INLINE
		bool parse_key_value_pair_and_insert(table* tbl)
		{
			return_if_error({});
			assert_not_eof();
			TOML_ASSERT_ASSUME(is_string_delimiter(*cp) || is_bare_key_character(*cp));
			push_parse_scope("key-value pair"sv);

			// create the key first since the key buffer will likely get overwritten during value parsing (inline
			// tables)
			size_t parents = {};
			auto* val	   = insert_plain_key(*tbl);
			return_if_error({});
			if (!val)
			{
				val = insert_key(tbl);
				return_if_error({});
				parents = key_buffer.size() - 1u;
			}

			// now we can actually parse the value
			const depth_counter_scope dotted_key_depth{ nested_values, parents };
			*val = parse_value();
			return_if_error({});
			return true;
		}

		void parse_document()
		{
			assert_not_error();
			assert_not_eof();
			push_parse_scope("root table"sv);

			table* current_table = &root;

			do
			{
				return_if_error();

				// leading whitespace, line endings, comments
				skip_to_token();
				return_if_error();
				if (is_eof())
					break;

				// [tables]
				// [[table array]]
				if (*cp == U'[')
					current_table = parse_table_header();

				// bare_keys
				// dotted.keys
				// "quoted keys"
				else if (is_bare_key_character(*cp) || is_string_delimiter(*cp))
				{
					push_parse_scope("key-value pair"sv);

					parse_key_value_pair_and_insert(current_table);

					// handle the rest of the line after the kvp
					// (this is not done in parse_key_value_pair_and_insert() because that is also used for inline
					// tables)
					consume_rest_of_line();
					return_if_error();
				}

				else // ???
					set_error("expected keys, tables, whitespace or comments, saw '"sv, *cp, "'"sv);
			}
			while (!is_eof());

			root.source_.end = current_position(1);
		}

	  public:
		explicit parser(source_reader&& input) //
			: reader{ std::move(input) }
		{
			root.source_ = { source_position{ 1, 1 }, source_position{ 1, 1 }, reader.source_path() };

			// glibc merges the blocks that are free when it allocates 1 KB or more. a large document whose nodes go in
			// blocks scattered by an earlier one is slower to parse and to read
			static constexpr size_t large_document = 128u * 1024u;
			if (reader.loaded() > large_document)
				string_buffer.reserve(2048u);

			land(reader.first());
			if (cp)
				parse_document();
		}

		TOML_NODISCARD
		operator parse_result() && noexcept
		{
#if TOML_EXCEPTIONS

			return parse_result{ std::move(root) };

#else

			if (err)
				return parse_result{ *std::move(err) };
			return parse_result{ std::move(root) };

#endif
		}
	};

	TOML_EXTERNAL_LINKAGE
	node_ptr parser::parse_array()
	{
		return_if_error({});
		assert_not_eof();
		TOML_ASSERT_ASSUME(*cp == U'[');
		push_parse_scope("array"sv);

		// skip opening '['
		advance_past_whitespace();
		return_if_error({});
		set_error_and_return_if_eof({});

		// the elements wait in a buffer shared with the arrays around this one, so that the array allocates once
		const auto first = element_buffer.size();
		bool after_value = {};

		while (!is_error())
		{
			skip_to_token();
			return_if_error({});
			set_error_and_return_if_eof({});

			// commas - only legal after a value
			if (*cp == U',')
			{
				if (!after_value)
					set_error_and_return_default("expected value or closing ']', saw ','"sv);
				after_value = false;
				advance_past_whitespace();
				return_if_error({});
				set_error_and_return_if_eof({});
			}

			// closing ']'
			else if (*cp == U']')
			{
				advance_and_return_if_error({});
				break;
			}

			// must be a value
			else
			{
				if (after_value)
					set_error_and_return_default("expected comma or closing ']', saw '"sv, *cp, "'"sv);
				after_value = true;

				// e.g. '}' or a non-ASCII line break; parse_value() requires a value to start here
				if TOML_UNLIKELY(is_value_terminator(*cp))
					set_error_and_return_default("expected value or closing ']', saw '"sv, *cp, "'"sv);

				node_ptr val = parse_value();
				return_if_error({});
				element_buffer.push_back(std::move(val));
			}
		}

		return_if_error({});

		node_ptr arr_ptr{ new array{} };
		auto& elems = node::ref_cast<array>(*arr_ptr).elems_;
		elems.reserve(element_buffer.size() - first);
		// msvc can't compile a range of move iterators when this is imported as a module
		for (auto i = first; i < element_buffer.size(); i++)
			elems.push_back(std::move(element_buffer[i]));
		element_buffer.resize(first);
		return arr_ptr;
	}

	TOML_EXTERNAL_LINKAGE
	node_ptr parser::parse_inline_table()
	{
		return_if_error({});
		assert_not_eof();
		TOML_ASSERT_ASSUME(*cp == U'{');
		push_parse_scope("inline table"sv);

		// skip opening '{'
		advance_past_whitespace();
		return_if_error({});
		set_error_and_return_if_eof({});

		node_ptr tbl_ptr{ new table{} };
		table& tbl = node::ref_cast<table>(*tbl_ptr);
		tbl.is_inline(true);
		bool after_kvp = {};

		while (!is_error())
		{
#if TOML_LANG_AT_LEAST(1, 1, 0)
			skip_to_token();
#else
			consume_whitespace();
#endif
			return_if_error({});
			set_error_and_return_if_eof({});

			// commas - only legal after a key-value pair
			if (*cp == U',')
			{
				if (!after_kvp)
					set_error_and_return_default("expected key-value pair or closing '}', saw ','"sv);
				after_kvp = false;
				advance_past_whitespace();
				return_if_error({});
				set_error_and_return_if_eof({});
			}

			// closing '}'
			else if (*cp == U'}')
			{
#if !TOML_LANG_AT_LEAST(1, 1, 0)
				// trailing comma
				if (!after_kvp && !tbl.empty())
					set_error_and_return_default("expected key-value pair, saw closing '}' (dangling comma)"sv);
#endif
				advance_and_return_if_error({});
				break;
			}

			// must be a key-value pair
			else
			{
				if (after_kvp)
					set_error_and_return_default("expected comma or closing '}', saw '"sv, *cp, "'"sv);
				if (!is_string_delimiter(*cp) && !is_bare_key_character(*cp))
					set_error_and_return_default("expected key or closing '}', saw '"sv, *cp, "'"sv);
				after_kvp = true;

				parse_key_value_pair_and_insert(&tbl);
				return_if_error({});
			}
		}

		return_if_error({});
		return tbl_ptr;
	}

	TOML_ABI_NAMESPACE_END; // TOML_EXCEPTIONS
}
TOML_IMPL_NAMESPACE_END;

#undef TOML_RETURNS_BY_THROWING
#undef advance_and_return_if_error
#undef advance_and_return_if_error_or_unexpected_eof
#undef assert_not_eof
#undef assert_not_error
#undef is_eof
#undef is_error
#undef parse_error_break
#undef push_parse_scope
#undef push_parse_scope_1
#undef push_parse_scope_2
#undef return_after_error
#undef return_if_eof
#undef return_if_error
#undef return_if_error_or_eof
#undef set_error_and_return_default
#undef set_error_and_return_if_eof
#undef set_error_at_and_return_default

//#---------------------------------------------------------------------------------------------------------------------
//# PARSER PUBLIC IMPLEMENTATION
//#---------------------------------------------------------------------------------------------------------------------

TOML_ANON_NAMESPACE_START
{
	TOML_NODISCARD
	TOML_INTERNAL_LINKAGE
	parse_result do_parse(source_reader && reader)
	{
		[[maybe_unused]] const impl::default_fenv fenv;
		return impl::parser{ std::move(reader) };
	}

	TOML_NODISCARD
	TOML_INTERNAL_LINKAGE
	parse_result do_parse_file(std::string_view file_path)
	{
#if TOML_EXCEPTIONS
#define TOML_PARSE_FILE_ERROR(msg, path)                                                                               \
	throw parse_error(msg, source_position{}, std::make_shared<const std::string>(std::move(path)))
#else
#define TOML_PARSE_FILE_ERROR(msg, path)                                                                               \
	return parse_result(parse_error(msg, source_position{}, std::make_shared<const std::string>(std::move(path))))
#endif

		std::string file_path_str(file_path);

		std::ifstream file;
#if TOML_WINDOWS && !(defined(__MINGW32__) || defined(__MINGW64__) || defined(__CYGWIN__))
		file.open(impl::widen(file_path_str).c_str(), std::ifstream::in | std::ifstream::binary);
#else
		file.open(file_path_str, std::ifstream::in | std::ifstream::binary);
#endif
		if (!file.is_open())
			TOML_PARSE_FILE_ERROR("File could not be opened for reading", file_path_str);

		// get size; a pipe has none and a file in /proc claims to be empty, so both are parsed as streams.
		// opening with ios::ate would close it again when the seek fails
		const auto file_size = file.seekg(0, std::ifstream::end).tellg();

#if !TOML_WINDOWS // windows can't open a directory, and ignores a trailing "/."
		// a directory can look like a pipe or an empty file, and libc++ hides the failure to read it
		if (file_size <= 0 && std::ifstream{ file_path_str + "/." }.is_open())
			TOML_PARSE_FILE_ERROR("File could not be read", file_path_str);
#endif

		file.seekg(0, std::ifstream::beg);
		if (file_size <= 0)
		{
			file.clear();
			return parse(file, std::move(file_path_str));
		}

		// read the whole file into memory first if the file isn't too large
		static constexpr auto large_file_threshold = 1024 * 1024 * 2; // 2 MiB
		if (file_size <= large_file_threshold)
		{
			const auto size = static_cast<size_t>(file_size);
			const std::unique_ptr<char[]> file_data{ new char[size] };
			file.read(file_data.get(), static_cast<std::streamsize>(file_size));
			if (file.gcount() != static_cast<std::streamsize>(file_size))
				TOML_PARSE_FILE_ERROR("File could not be read", file_path_str);
			return parse(std::string_view{ file_data.get(), size }, std::move(file_path_str));
		}

		// otherwise parse it using the streams
		if (file.peek() == std::ifstream::traits_type::eof())
			TOML_PARSE_FILE_ERROR("File could not be read", file_path_str);
		return parse(file, std::move(file_path_str));

#undef TOML_PARSE_FILE_ERROR
	}
}
TOML_ANON_NAMESPACE_END;

TOML_NAMESPACE_START
{
	TOML_ABI_NAMESPACE_BOOL(TOML_EXCEPTIONS, ex, noex);

	TOML_EXTERNAL_LINKAGE
	parse_result TOML_CALLCONV parse(std::string_view doc, std::string_view source_path)
	{
		return TOML_ANON_NAMESPACE::do_parse(TOML_ANON_NAMESPACE::source_reader{ doc, source_path });
	}

	TOML_EXTERNAL_LINKAGE
	parse_result TOML_CALLCONV parse(std::string_view doc, std::string && source_path)
	{
		return TOML_ANON_NAMESPACE::do_parse(TOML_ANON_NAMESPACE::source_reader{ doc, std::move(source_path) });
	}

	TOML_EXTERNAL_LINKAGE
	parse_result TOML_CALLCONV parse(std::istream & doc, std::string_view source_path)
	{
		return TOML_ANON_NAMESPACE::do_parse(TOML_ANON_NAMESPACE::source_reader{ doc, source_path });
	}

	TOML_EXTERNAL_LINKAGE
	parse_result TOML_CALLCONV parse(std::istream & doc, std::string && source_path)
	{
		return TOML_ANON_NAMESPACE::do_parse(TOML_ANON_NAMESPACE::source_reader{ doc, std::move(source_path) });
	}

	TOML_EXTERNAL_LINKAGE
	parse_result TOML_CALLCONV parse_file(std::string_view file_path)
	{
		return TOML_ANON_NAMESPACE::do_parse_file(file_path);
	}

#if TOML_HAS_CHAR8

	TOML_EXTERNAL_LINKAGE
	parse_result TOML_CALLCONV parse(std::u8string_view doc, std::string_view source_path)
	{
		return TOML_ANON_NAMESPACE::do_parse(TOML_ANON_NAMESPACE::source_reader{ doc, source_path });
	}

	TOML_EXTERNAL_LINKAGE
	parse_result TOML_CALLCONV parse(std::u8string_view doc, std::string && source_path)
	{
		return TOML_ANON_NAMESPACE::do_parse(TOML_ANON_NAMESPACE::source_reader{ doc, std::move(source_path) });
	}

	TOML_EXTERNAL_LINKAGE
	parse_result TOML_CALLCONV parse_file(std::u8string_view file_path)
	{
		return TOML_ANON_NAMESPACE::do_parse_file(
			std::string_view{ reinterpret_cast<const char*>(file_path.data()), file_path.length() });
	}

#endif // TOML_HAS_CHAR8

#if TOML_ENABLE_WINDOWS_COMPAT

	TOML_EXTERNAL_LINKAGE
	parse_result TOML_CALLCONV parse(std::string_view doc, std::wstring_view source_path)
	{
		return TOML_ANON_NAMESPACE::do_parse(TOML_ANON_NAMESPACE::source_reader{ doc, impl::narrow(source_path) });
	}

	TOML_EXTERNAL_LINKAGE
	parse_result TOML_CALLCONV parse(std::istream & doc, std::wstring_view source_path)
	{
		return TOML_ANON_NAMESPACE::do_parse(TOML_ANON_NAMESPACE::source_reader{ doc, impl::narrow(source_path) });
	}

	TOML_EXTERNAL_LINKAGE
	parse_result TOML_CALLCONV parse_file(std::wstring_view file_path)
	{
		return TOML_ANON_NAMESPACE::do_parse_file(impl::narrow(file_path));
	}

#endif // TOML_ENABLE_WINDOWS_COMPAT

#if TOML_HAS_CHAR8 && TOML_ENABLE_WINDOWS_COMPAT

	TOML_EXTERNAL_LINKAGE
	parse_result TOML_CALLCONV parse(std::u8string_view doc, std::wstring_view source_path)
	{
		return TOML_ANON_NAMESPACE::do_parse(TOML_ANON_NAMESPACE::source_reader{ doc, impl::narrow(source_path) });
	}

#endif // TOML_HAS_CHAR8 && TOML_ENABLE_WINDOWS_COMPAT

	TOML_ABI_NAMESPACE_END; // TOML_EXCEPTIONS
}
TOML_NAMESPACE_END;

#include "header_end.hpp"
#endif // TOML_ENABLE_PARSER
