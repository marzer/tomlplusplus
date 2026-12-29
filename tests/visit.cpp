// This file is a part of toml++ and is subject to the the terms of the MIT license.
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
// See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT

#include "tests.hpp"
TOML_DISABLE_SPAM_WARNINGS;

TEST_CASE("node::visit")
{
	value<int64_t> val{ 3 };

	// check lvalue propagates correctly
	static_cast<node&>(val).visit([](auto&& v) noexcept { assert_forwarded_like<node&, decltype(v)>(); });

	// check rvalue propagates correctly
	static_cast<node&&>(val).visit([](auto&& v) noexcept { assert_forwarded_like<node&&, decltype(v)>(); });

	// check const lvalue propagates correctly
	static_cast<const node&>(val).visit([](auto&& v) noexcept { assert_forwarded_like<const node&, decltype(v)>(); });

	// check const rvalue propagates correctly
	static_cast<const node&&>(val).visit([](auto&& v) noexcept { assert_forwarded_like<const node&&, decltype(v)>(); });

	// check noexcept
	unsigned calls{};
	const auto throwing_visitor		= [&](auto&&) noexcept(false) { calls++; };
	const auto non_throwing_visitor = [&](auto&&) noexcept(true) { calls++; };
	static_assert(!noexcept(static_cast<node&>(val).visit(throwing_visitor)));
	static_assert(!noexcept(static_cast<node&&>(val).visit(throwing_visitor)));
	static_assert(!noexcept(static_cast<const node&>(val).visit(throwing_visitor)));
	static_assert(!noexcept(static_cast<const node&&>(val).visit(throwing_visitor)));
	static_assert(noexcept(static_cast<node&>(val).visit(non_throwing_visitor)));
	static_assert(noexcept(static_cast<node&&>(val).visit(non_throwing_visitor)));
	static_assert(noexcept(static_cast<const node&>(val).visit(non_throwing_visitor)));
	static_assert(noexcept(static_cast<const node&&>(val).visit(non_throwing_visitor)));
	static_cast<node&>(val).visit(throwing_visitor);
	static_cast<node&&>(val).visit(throwing_visitor);
	static_cast<const node&>(val).visit(throwing_visitor);
	static_cast<const node&&>(val).visit(throwing_visitor);
	static_cast<node&>(val).visit(non_throwing_visitor);
	static_cast<node&&>(val).visit(non_throwing_visitor);
	static_cast<const node&>(val).visit(non_throwing_visitor);
	static_cast<const node&&>(val).visit(non_throwing_visitor);
	CHECK(calls == 8u);

	// check return
	static constexpr auto returns_boolean = [](auto& v) noexcept { return toml::is_integer<decltype(v)>; };
	auto return_test					  = static_cast<node&>(val).visit(returns_boolean);
	static_assert(std::is_same_v<decltype(return_test), bool>);
	CHECK(return_test == true);
}

TEST_CASE("node_view::visit")
{
	value<int64_t> val{ 3 };

	auto view  = node_view{ val };
	auto cview = node_view{ std::as_const(val) };
	static_assert(!std::is_same_v<decltype(view), decltype(cview)>);

	// check mutable views propagate correctly
	view.visit([](auto&& v) noexcept { assert_forwarded_like<node&, decltype(v)>(); });

	// check const views propagate correctly
	cview.visit([](auto&& v) noexcept { assert_forwarded_like<const node&, decltype(v)>(); });

	// check noexcept
	unsigned calls{};
	const auto throwing_visitor		= [&](auto&&) noexcept(false) { calls++; };
	const auto non_throwing_visitor = [&](auto&&) noexcept(true) { calls++; };
	static_assert(!noexcept(view.visit(throwing_visitor)));
	static_assert(!noexcept(cview.visit(throwing_visitor)));
	static_assert(noexcept(view.visit(non_throwing_visitor)));
	static_assert(noexcept(cview.visit(non_throwing_visitor)));
	view.visit(throwing_visitor);
	cview.visit(throwing_visitor);
	view.visit(non_throwing_visitor);
	cview.visit(non_throwing_visitor);
	CHECK(calls == 4u);

	// check return
	static constexpr auto returns_boolean = [](auto&& v) noexcept { return toml::is_integer<decltype(v)>; };
	auto return_test					  = view.visit(returns_boolean);
	static_assert(std::is_same_v<decltype(return_test), bool>);
	CHECK(return_test == true);

	// check that null views don't invoke the visitor
	// clang-format off
	auto null_view	= decltype(view){};
	auto null_cview = decltype(cview){};
	unsigned count{};
	unsigned mask{};
	view.visit([&](auto&&)       noexcept { count++; mask |= 0b0001u; });
	cview.visit([&](auto&&)      noexcept { count++; mask |= 0b0010u; });
	null_view.visit([&](auto&&)  noexcept { count++; mask |= 0b0100u; });
	null_cview.visit([&](auto&&) noexcept { count++; mask |= 0b1000u; });
	CHECK(count == 2u);
	CHECK(mask == 0b0011u);
	// clang-format on
}

namespace
{
	struct throwing_default
	{
		int value = std::stoi("not a number");

		throwing_default() = default;

		explicit throwing_default(int val) noexcept : value{ val }
		{}
	};
}

TEST_CASE("visit - noexcept with return types that throw when default-constructed")
{
	value<int64_t> val{ 3 };
	node& n			= val;
	const auto view = node_view{ n };

	const auto non_exhaustive = [](const value<std::string>&) noexcept { return throwing_default{ 1 }; };
	static_assert(!noexcept(n.visit(non_exhaustive)));
	static_assert(!noexcept(std::move(n).visit(non_exhaustive)));
	static_assert(!noexcept(std::as_const(n).visit(non_exhaustive)));
	static_assert(!noexcept(std::move(std::as_const(n)).visit(non_exhaustive)));
	static_assert(!noexcept(view.visit(non_exhaustive)));

	const auto exhaustive = [](const auto&) noexcept { return throwing_default{ 1 }; };
	static_assert(noexcept(n.visit(exhaustive)));
	static_assert(!noexcept(view.visit(exhaustive)));

	const auto returns_int	= [](const value<std::string>&) noexcept { return 1; };
	const auto returns_void = [](const value<std::string>&) noexcept {};
	static_assert(noexcept(n.visit(returns_int)));
	static_assert(noexcept(n.visit(returns_void)));
	static_assert(noexcept(view.visit(returns_int)));
	static_assert(noexcept(view.visit(returns_void)));

#if TOML_COMPILER_HAS_EXCEPTIONS
	CHECK_THROWS_AS(n.visit(non_exhaustive), std::invalid_argument);
	CHECK_THROWS_AS(view.visit(non_exhaustive), std::invalid_argument);
	CHECK_THROWS_AS(node_view<node>{}.visit(exhaustive), std::invalid_argument);
#endif
}
