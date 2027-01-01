@page serializing Serialize as TOML, JSON and YAML
@tableofcontents

All toml++ data types have overloaded `operator<<` for ostreams, so 'serializing' a set of TOML data to actual
TOML is done just by printing it to an ostream. Converting it to JSON and YAML is done in much the same way,
but via a toml::json_formatter and toml::yaml_formatter.

The examples on this page use this table:

@godbolt{srdfoWMq6}

@cpp
auto tbl = toml::table{
    { "lib", "toml++" },
    { "cpp", toml::array{ 17, 20, "and beyond" } },
    { "toml", toml::array{ "1.0.0", "and beyond" } },
    { "repo", "https://github.com/marzer/tomlplusplus/" },
    { "author", toml::table{
            { "name", "Mark Gillard" },
            { "github", "https://github.com/marzer" },
            { "twitter", "https://twitter.com/marzer8789" }
        }
    },
};
@endcpp

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section serializing-toml TOML

@cpp
std::cout << tbl << "\n";
@endcpp

@out
cpp = [ 17, 20, 'and beyond' ]
lib = 'toml++'
repo = 'https://github.com/marzer/tomlplusplus/'
toml = [ '1.0.0', 'and beyond' ]

[author]
github = 'https://github.com/marzer'
name = 'Mark Gillard'
twitter = 'https://twitter.com/marzer8789'
@endout

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section serializing-json JSON

@cpp
std::cout << toml::json_formatter{ tbl } << "\n";
@endcpp

@out
{
    "author" : {
        "github" : "https://github.com/marzer",
        "name" : "Mark Gillard",
        "twitter" : "https://twitter.com/marzer8789"
    },
    "cpp" : [
        17,
        20,
        "and beyond"
    ],
    "lib" : "toml++",
    "repo" : "https://github.com/marzer/tomlplusplus/",
    "toml" : [
        "1.0.0",
        "and beyond"
    ]
}
@endout

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section serializing-yaml YAML

@cpp
std::cout << toml::yaml_formatter{ tbl } << "\n";
@endcpp

@out
author:
  github: 'https://github.com/marzer'
  name: 'Mark Gillard'
  twitter: 'https://twitter.com/marzer8789'
cpp:
  - 17
  - 20
  - 'and beyond'
lib: 'toml++'
repo: 'https://github.com/marzer/tomlplusplus/'
toml:
  - '1.0.0'
  - 'and beyond'
@endout

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section serializing-files Files and strings

To save a file you can just write it directly to an instance of `std::ofstream`:

@cpp
std::ofstream file{ "configuration.toml" };
file << tbl << "\n";
@endcpp

If you need a string, it's trivial to add a helper function to your own code:

@cpp
std::string to_string(const toml::node& node)
{
    std::ostringstream ss;
    ss << toml::toml_formatter{ node };
    return ss.str();
}
@endcpp

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section serializing-flags Change the formatting

A toml::toml_formatter is implicitly created when you do a 'raw' `operator<<`. Make it explicit to modify the
toml::format_flags. For example, to get rid of the indentation:

@cpp
auto config = toml::table{
    { "server", toml::table{
            { "port", 8080 },
            { "tls", toml::table{ { "enabled", true } } }
        }
    },
};

// instead of this:
std::cout << config << "\n\n";

// do this:
std::cout << toml::toml_formatter{
    config,
    toml::toml_formatter::default_flags & ~toml::format_flags::indent_sub_tables
} << "\n";
@endcpp

@out
[server]
port = 8080

    [server.tls]
    enabled = true

[server]
port = 8080

[server.tls]
enabled = true
@endout

The default behaviour is to pick literal strings over regular ones wherever possible, to avoid needing escapes in the
output. To get double quotes instead:

@cpp
std::cout << toml::toml_formatter{
    tbl,
    toml::toml_formatter::default_flags & ~toml::format_flags::allow_literal_strings
} << "\n";
@endcpp

@out
cpp = [ 17, 20, "and beyond" ]
lib = "toml++"
repo = "https://github.com/marzer/tomlplusplus/"
toml = [ "1.0.0", "and beyond" ]

[author]
github = "https://github.com/marzer"
name = "Mark Gillard"
twitter = "https://twitter.com/marzer8789"
@endout

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section serializing-hex Hexadecimal, octal and binary integers

Integers have toml::value_flags to control how they're printed. You can set them on insertion:

@cpp
toml::array arr;
arr.push_back(10, toml::value_flags::format_as_hexadecimal);
arr.push_back(10, toml::value_flags::format_as_octal);
arr.push_back(10, toml::value_flags::format_as_binary);
std::cout << arr << "\n";
@endcpp

@out
[ 0xA, 0o12, 0b1010 ]
@endout

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section serializing-inline Inline tables

Use toml::table::is_inline() to print a table on one line:

@cpp
tbl["author"].as_table()->is_inline(true);
std::cout << tbl << "\n";
@endcpp

@out
author = { github = 'https://github.com/marzer', name = 'Mark Gillard', twitter = 'https://twitter.com/marzer8789' }
cpp = [ 17, 20, 'and beyond' ]
lib = 'toml++'
repo = 'https://github.com/marzer/tomlplusplus/'
toml = [ '1.0.0', 'and beyond' ]
@endout

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section serializing-floats Floating-point values

A float parses to the nearest `double`. A value too large for a `double` is a parse error, and one too small becomes a
subnormal, or a zero with the literal's sign.

The formatters print a float as the shortest text that parses back to the same `double`, laid out as Python's `repr()`
does: fixed notation from `1e-4` up to `1e16`, and exponent notation outside that range. So `0.1` prints as `0.1`,
`100000.0` as `100000.0` and `1e16` as `1e+16`.

toml::format_flags::relaxed_float_precision rounds floats to at most six significant digits instead, laid out as C's
`%g` does, so `1000000.0` prints as `1e+06`. The text may then parse back to a different value.

toml::yaml_formatter writes exponent forms with a decimal point, as in `1.0e+16`, because YAML 1.1 loaders read
`1e+16` as a string.
