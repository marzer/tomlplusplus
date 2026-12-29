// This file is a part of toml++ and is subject to the the terms of the MIT license.
// Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
// See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT
#pragma once

#include "tests.hpp"

template <typename T>
T sample_value()
{
	if constexpr (std::is_same_v<T, std::string>)
		return "kek";
	else if constexpr (std::is_same_v<T, int64_t>)
		return 42;
	else if constexpr (std::is_same_v<T, double>)
		return 4.5;
	else if constexpr (std::is_same_v<T, bool>)
		return true;
	else if constexpr (std::is_same_v<T, toml::date>)
		return toml::date{ 2024, 2, 29 };
	else if constexpr (std::is_same_v<T, toml::time>)
		return toml::time{ 13, 37, 42 };
	else
		return toml::date_time{ toml::date{ 2024, 2, 29 }, toml::time{ 13, 37, 42 }, toml::time_offset{ 2, 0 } };
}

inline array one_of_each_node_type()
{
	return array{ table{ { "a", 1 } },
				  array{ 1, 2 },
				  sample_value<std::string>(),
				  sample_value<int64_t>(),
				  sample_value<double>(),
				  sample_value<bool>(),
				  sample_value<toml::date>(),
				  sample_value<toml::time>(),
				  sample_value<toml::date_time>() };
}

template <typename Func>
class generating_iterator
{
	const Func* func_;
	int index_;

  public:
	using iterator_category = std::forward_iterator_tag;
	using reference			= decltype(std::declval<const Func&>()(0));
	using value_type		= std::decay_t<reference>;
	using difference_type	= int;
	using pointer			= void;

	generating_iterator(const Func& func, int index) noexcept : func_{ &func }, index_{ index }
	{}

	reference operator*() const
	{
		return (*func_)(index_);
	}

	generating_iterator& operator++() noexcept
	{
		index_++;
		return *this;
	}

	friend bool operator==(const generating_iterator& lhs, const generating_iterator& rhs) noexcept
	{
		return lhs.index_ == rhs.index_;
	}

	friend bool operator!=(const generating_iterator& lhs, const generating_iterator& rhs) noexcept
	{
		return lhs.index_ != rhs.index_;
	}
};

// first and second are the only children, or null if the container is empty
template <typename Container>
void check_is_homogeneous(Container& container, const node* first = {}, const node* second = {})
{
	static constexpr node_type all_types[] = { node_type::none,		node_type::table,	node_type::array,
											   node_type::string,	node_type::integer, node_type::floating_point,
											   node_type::boolean,	node_type::date,	node_type::time,
											   node_type::date_time };

	const Container& ccontainer = container;
	const bool one_type			= first && first->type() == second->type();
	CHECK(ccontainer.is_homogeneous() == one_type);

	for (const auto type : all_types)
	{
		INFO("checked against " << type);
		const bool first_matches	  = first && (type == node_type::none || type == first->type());
		const bool homogeneous		  = one_type && first_matches;
		const node* expected_nonmatch = first_matches ? second : first;
		if (homogeneous)
			expected_nonmatch = &container; // left as it was

		CHECK(ccontainer.is_homogeneous(type) == homogeneous);

		node* nonmatch = &container;
		CHECK(container.is_homogeneous(type, nonmatch) == homogeneous);
		CHECK(nonmatch == expected_nonmatch);

		const node* cnonmatch = &container;
		CHECK(ccontainer.is_homogeneous(type, cnonmatch) == homogeneous);
		CHECK(cnonmatch == expected_nonmatch);
	}
}
