//# This file is a part of toml++ and is subject to the the terms of the MIT license.
//# Copyright (c) 2019-2020 Mark Gillard <mark.gillard@outlook.com.au>
//# See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT

#include "tt.hpp"
#include <stdexcept>
#include <type_traits>

using nlohmann::json;
using namespace std::string_view_literals;

namespace
{
	[[nodiscard]] bool is_tt_value(const json& j)
	{
		return j.is_object()		 //
			&& j.size() == 2u		 //
			&& j.contains("type")	 //
			&& j["type"].is_string() //
			&& j.contains("value")	 //
			&& j["value"].is_string();
	}

	template <typename T>
	[[nodiscard]] T parse_value(const json& j)
	{
		const auto& text = j["value"].get_ref<const std::string&>();
		const auto tbl	 = toml::parse("value = " + text);
		const auto node	 = tbl["value"sv];
		if (const auto val = node.value_exact<T>())
			return *val;

		// toml-test writes some whole floats without a decimal point
		if constexpr (std::is_same_v<T, double>)
		{
			if (const auto val = node.value_exact<int64_t>())
				return static_cast<double>(*val);
		}

		throw std::runtime_error{ "'" + text + "' is not a valid " + j["type"].get_ref<const std::string&>() };
	}

	[[nodiscard]] toml::array make_array(const json& j);
	[[nodiscard]] toml::table make_table(const json& j);

	// calls func with the TOML equivalent of j
	template <typename Func>
	void convert(const json& j, Func&& func)
	{
		if (j.is_array())
			return func(make_array(j));
		if (!j.is_object())
			throw std::runtime_error{ "expected an object or an array, saw " + j.dump() };
		if (!is_tt_value(j))
			return func(make_table(j));

		const auto& type = j["type"].get_ref<const std::string&>();
		if (type == "string")
			func(j["value"].get_ref<const std::string&>());
		else if (type == "integer")
			func(parse_value<int64_t>(j));
		else if (type == "float")
			func(parse_value<double>(j));
		else if (type == "bool")
			func(parse_value<bool>(j));
		else if (type == "date-local")
			func(parse_value<toml::date>(j));
		else if (type == "time-local")
			func(parse_value<toml::time>(j));
		else if (type == "datetime-local" || type == "datetime")
			func(parse_value<toml::date_time>(j));
		else
			throw std::runtime_error{ "unknown type '" + type + "'" };
	}

	toml::array make_array(const json& j)
	{
		toml::array arr;
		for (const auto& elem : j)
			convert(elem, [&](auto&& val) { arr.push_back(static_cast<decltype(val)&&>(val)); });
		return arr;
	}

	toml::table make_table(const json& j)
	{
		toml::table tbl;
		for (const auto& item : j.items())
			convert(item.value(),
					[&](auto&& val) { tbl.insert_or_assign(item.key(), static_cast<decltype(val)&&>(val)); });
		return tbl;
	}
}

int main()
{
	try
	{
		const std::string str(std::istreambuf_iterator<char>{ std::cin }, std::istreambuf_iterator<char>{});

		const auto j = json::parse(str);
		if (!j.is_object() || is_tt_value(j))
			throw std::runtime_error{ "the root is not a table" };

		std::cout << make_table(j) << "\n";
	}
	catch (const std::exception& exc)
	{
		std::cerr << exc.what() << "\n";
		return 1;
	}
	catch (...)
	{
		std::cerr << "An unspecified error occurred.\n";
		return 1;
	}

	return 0;
}
