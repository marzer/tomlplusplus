// SPDX-License-Identifier: MIT
//
// Fuzz harness: toml_at_path_fuzzer targets path string

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "checks.hpp"

using namespace fuzz;

namespace
{
	constexpr std::size_t max_size = 4096;

	// str() loses the '.' between an empty key and an index
	bool has_empty_key_before_index(const toml::path& p)
	{
		for (std::size_t i = 1u; i < p.size(); i++)
		{
			const auto& previous = p[i - 1u];
			if (p[i].type() == toml::path_component_type::array_index
				&& previous.type() == toml::path_component_type::key && previous.key().empty())
				return true;
		}
		return false;
	}

	[[gnu::noinline]] void check_printed_path(std::string_view str, const toml::path& p)
	{
		// a string that doesn't parse gives an empty path, which prints as an empty key
		if (p.empty() || has_empty_key_before_index(p))
			return;

		const auto printed = p.str();
		if (toml::path{ printed } != p)
			fail("printed path parses to a different path"sv, str, printed);
	}

	[[gnu::noinline]] void check_subpaths(std::string_view str, const toml::path& p)
	{
		const auto n = p.size();
		if (!n)
			return;

		for (const auto split : { std::size_t{}, std::size_t{ 1u }, n / 2u, n - 1u, n })
		{
			auto joined = p.subpath(0u, split);
			joined += p.subpath(split, n - split);
			if (joined != p || p.truncated(n - split) != p.subpath(0u, split)
				|| p.leaf(n - split) != p.subpath(split, n - split))
				fail("subpaths do not make up the whole path"sv, str, std::to_string(split));
		}

		auto joined = p.parent();
		joined += p.leaf();
		if (joined != p)
			fail("parent and leaf do not make up the whole path"sv, str, joined.str());
	}

	[[gnu::noinline]] void exercise_path(std::string_view str, const toml::path& p)
	{
		// component introspection (type-checked before the typed accessors,
		// which carry internal assumptions about the component type)
		for (std::size_t i = 0u; i < p.size(); i++)
		{
			const auto& component = p[i];
			if (component.type() == toml::path_component_type::array_index)
			{
				(void)component.index();
				(void)static_cast<std::size_t>(component);
			}
			else if (component.type() == toml::path_component_type::key)
			{
				(void)component.key();
				(void)static_cast<const std::string&>(component);
			}
		}

		// composition and comparison
		toml::path q = p;
		q += str;
		q.append(str);
		q.prepend(str);
		if (q.size() != p.size() * 4u)
			fail("a path repeated four times has the wrong size"sv, str, q.str());
		q.assign(str);
		if (q != p)
			fail("an assigned path differs from a constructed one"sv, str, q.str());
		q.truncate(p.size());
		if (!q.empty())
			fail("a fully truncated path is not empty"sv, str, q.str());
		q.clear();

		// component construction and comparison
		toml::path_component key_component{ "some.key"sv };
		toml::path_component index_component{ std::size_t{ 42u } };
		key_component	= "another.key"sv;
		index_component = std::size_t{ 7u };
		(void)(key_component == index_component);
		(void)(key_component != index_component);
	}

	[[gnu::noinline]] void check_at_path(const toml::table& tbl, std::string_view str, const toml::path& p)
	{
		const auto* const from_path = toml::at_path(tbl, p).node();
		if (tbl.at_path(p).node() != from_path)
			fail("the member and free at_path() differ for a path"sv, str, {});

		// a string that doesn't parse selects nothing, and the empty path made from it selects the root
		const auto* const from_string = toml::at_path(tbl, str).node();
		if (from_string != (p.empty() ? nullptr : from_path))
			fail("at_path() differs between a string and a path"sv, str, {});
		if (tbl.at_path(str).node() != from_string)
			fail("the member and free at_path() differ for a string"sv, str, {});

		if (!p.empty() && tbl.at_path(p.parent()).at_path(p.leaf()).node() != from_path)
			fail("at_path() differs when it goes through the parent"sv, str, {});
	}
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, const std::size_t size)
{
	if (size > max_size)
		return 0;

	// first NUL byte separates the path string from the TOML document
	const std::string_view input{ reinterpret_cast<const char*>(data), size };
	const auto sep					= input.find('\0');
	const std::string_view path_str = input.substr(0u, sep == std::string_view::npos ? input.size() : sep);
	const std::string_view doc_str	= sep == std::string_view::npos ? std::string_view{} : input.substr(sep + 1u);

	const toml::path path{ path_str };
	exercise_path(path_str, path);
	check_printed_path(path_str, path);
	check_subpaths(path_str, path);

	const auto doc = parse(doc_str);
	if (doc.error)
		return 0;

	check_at_path(doc.table, path_str, path);
	return 0;
}
