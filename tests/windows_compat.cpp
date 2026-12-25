// This file is a part of toml++ and is subject to the the terms of the MIT license.
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
// See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT

#include "tests.hpp"

#if TOML_ENABLE_WINDOWS_COMPAT

TOML_DISABLE_WARNINGS;
#include <windows.h>
TOML_ENABLE_WARNINGS;

TEST_CASE("windows compat")
{
	static constexpr auto toml_text = R"(
		[library]
		name = "toml++"
		authors = ["Mark Gillard <mark.gillard@outlook.com.au>"]
		free = true

		[dependencies]
		cpp = 17
	)"sv;

	auto res = toml::parse(toml_text, L"kek.toml");
#if !TOML_EXCEPTIONS
	REQUIRE(res.succeeded());
#endif
	table& tbl = res;

	// source paths
	REQUIRE(tbl.source().path != nullptr);
	CHECK(*tbl.source().path == "kek.toml"sv);
	CHECK(tbl.source().wide_path().has_value());
	CHECK(tbl.source().wide_path().value() == L"kek.toml"sv);

	// direct lookups from tables
	REQUIRE(tbl.get("library") != nullptr);
	CHECK(tbl.get("library") == tbl.get("library"sv));
	CHECK(tbl.get("library") == tbl.get("library"s));
	CHECK(tbl.get(L"library") != nullptr);
	CHECK(tbl.get(L"library") == tbl.get(L"library"sv));
	CHECK(tbl.get(L"library") == tbl.get(L"library"s));
	CHECK(tbl.get(L"library") == tbl.get("library"));

	// node-view lookups
	CHECK(tbl[L"library"].node() != nullptr);
	CHECK(tbl[L"library"].node() == tbl.get(L"library"));

	// value queries
	REQUIRE(tbl[L"library"][L"name"].as_string() != nullptr);
	CHECK(tbl[L"library"][L"name"].value<std::wstring>() == L"toml++"s);
	CHECK(tbl[L"library"][L"name"].value_or(L""sv) == L"toml++"s);
	CHECK(tbl[L"library"][L"name"].value_or(L""s) == L"toml++"s);
	CHECK(tbl[L"library"][L"name"].value_or(L"") == L"toml++"s);

	// node-view comparisons
	CHECK(tbl[L"library"][L"name"] == "toml++"sv);
	CHECK(tbl[L"library"][L"name"] == "toml++"s);
	CHECK(tbl[L"library"][L"name"] == "toml++");
	CHECK(tbl[L"library"][L"name"] == L"toml++"sv);
	CHECK(tbl[L"library"][L"name"] == L"toml++"s);
	CHECK(tbl[L"library"][L"name"] == L"toml++");

	// narrowing a wide string allocates, so no comparison with one is noexcept
	{
		const auto name = tbl[L"library"][L"name"];
		CHECK(name != L"toml--"sv);
		CHECK(L"toml++"sv == name);
		CHECK(L"toml--"sv != name);
#if !TOML_DISABLE_NOEXCEPT_NOEXCEPT
		static_assert(!noexcept(name == L""sv));
		static_assert(!noexcept(name != L""sv));
		static_assert(!noexcept(L""sv == name));
		static_assert(!noexcept(L""sv != name));
#endif
		static_assert(noexcept(name == ""sv));
		static_assert(noexcept(name != ""sv));
	}

	// array comparisons
	{
		const auto authors_view = tbl[L"library"][L"authors"];
		const auto& authors		= *authors_view.as_array();
		const std::vector<std::wstring> expected{ L"Mark Gillard <mark.gillard@outlook.com.au>" };
		const std::vector<std::wstring_view> expected_views{ L"Mark Gillard <mark.gillard@outlook.com.au>"sv };
		const std::vector<const wchar_t*> expected_ptrs{ L"Mark Gillard <mark.gillard@outlook.com.au>" };
		const auto expected_ilist =
			std::initializer_list<const wchar_t*>{ L"Mark Gillard <mark.gillard@outlook.com.au>" };
		const std::vector<std::wstring> other{ L"someone else" };

		CHECK(authors == expected);
		CHECK(expected == authors);
		CHECK(!(authors != expected));
		CHECK(authors == expected_views);
		CHECK(authors == expected_ptrs);
		CHECK(authors == expected_ilist);
		CHECK(expected_ilist == authors);
		CHECK(authors != other);
		CHECK(other != authors);
		CHECK(authors_view == expected);
		CHECK(expected == authors_view);
		CHECK(authors_view == expected_ilist);
		CHECK(authors_view != other);
		CHECK(tbl[L"library"][L"name"] != expected);

#if !TOML_DISABLE_NOEXCEPT_NOEXCEPT
		static_assert(!noexcept(authors == expected));
		static_assert(!noexcept(expected == authors));
		static_assert(!noexcept(authors != expected));
		static_assert(!noexcept(authors == expected_ilist));
		static_assert(!noexcept(authors_view == expected));
		static_assert(!noexcept(authors_view == expected_ilist));
#endif
	}

	// table manipulation
	tbl.insert(L"foo", L"bar");
	REQUIRE(tbl.contains("foo"));
	REQUIRE(tbl.contains(L"foo"));
	CHECK(tbl["foo"] == "bar");
	tbl.insert_or_assign(L"foo", L"kek");
	CHECK(tbl["foo"] == "kek");
	tbl.erase(L"foo");
	REQUIRE(!tbl.contains("foo"));
	REQUIRE(!tbl.contains(L"foo"));

	// windows types
	CHECK(tbl[L"library"][L"free"].value<BOOL>() == 1);
	CHECK(tbl[L"dependencies"][L"cpp"].value<BOOL>() == 17);
	CHECK(tbl[L"dependencies"][L"cpp"].value<SHORT>() == 17);
	CHECK(tbl[L"dependencies"][L"cpp"].value<INT>() == 17);
	CHECK(tbl[L"dependencies"][L"cpp"].value<LONG>() == 17);
	CHECK(tbl[L"dependencies"][L"cpp"].value<INT_PTR>() == 17);
	CHECK(tbl[L"dependencies"][L"cpp"].value<LONG_PTR>() == 17);
	CHECK(tbl[L"dependencies"][L"cpp"].value<USHORT>() == 17u);
	CHECK(tbl[L"dependencies"][L"cpp"].value<UINT>() == 17u);
	CHECK(tbl[L"dependencies"][L"cpp"].value<ULONG>() == 17u);
	CHECK(tbl[L"dependencies"][L"cpp"].value<UINT_PTR>() == 17u);
	CHECK(tbl[L"dependencies"][L"cpp"].value<ULONG_PTR>() == 17u);
	CHECK(tbl[L"dependencies"][L"cpp"].value<WORD>() == 17u);
	CHECK(tbl[L"dependencies"][L"cpp"].value<DWORD>() == 17u);
	CHECK(tbl[L"dependencies"][L"cpp"].value<DWORD32>() == 17u);
	CHECK(tbl[L"dependencies"][L"cpp"].value<DWORD64>() == 17u);
	CHECK(tbl[L"dependencies"][L"cpp"].value<DWORDLONG>() == 17u);
}

#endif // TOML_ENABLE_WINDOWS_COMPAT

TEST_CASE("windows compat - string value equality")
{
#if TOML_ENABLE_WINDOWS_COMPAT
	const toml::value<std::string> val{ "kek"sv };

	CHECK(val == L"kek");
	CHECK(L"kek" == val);
	CHECK(val == L"kek"sv);
	CHECK(val == L"kek"s);
	CHECK(val != L"lol");
	CHECK(L"lol"s != val);
#if TOML_HAS_CHAR8
	CHECK(val == u8"kek");
	CHECK(u8"kek"sv == val);
	CHECK(val != u8"lol"s);
#endif
#endif
}
