@page parsing Parse TOML
@tableofcontents

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section parsing-files Files

Call toml::parse_file() and work with the toml::table you get back, or handle any toml::parse_error that gets thrown:

@cpp
#include <iostream>
#include <toml++/toml.hpp>
// or alternatively, if C++20 or later:
// import tomlplusplus;

int main(int argc, char** argv)
{
    toml::table tbl;
    try
    {
        tbl = toml::parse_file(argv[1]);
        std::cout << tbl << "\n";
    }
    catch (const toml::parse_error& err)
    {
        std::cerr << "Parsing failed:\n" << err << "\n";
        return 1;
    }

    return 0;
}
@endcpp

There's no overload for `std::filesystem::path`, because `<filesystem>` is _very_ expensive to compile. Convert it to a
string instead:

@cpp
std::filesystem::path path = "configuration.toml";
toml::table tbl = toml::parse_file(path.u8string());
@endcpp

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section parsing-strings Strings

Call toml::parse() and work with the toml::table you get back, or handle any toml::parse_error that gets thrown:

@godbolt{NsR-xf}

@cpp
#include <iostream>
#include <toml++/toml.hpp>
using namespace std::string_view_literals;

int main()
{
    static constexpr std::string_view some_toml = R"(
        [library]
        name = "toml++"
        authors = ["Mark Gillard <mark.gillard@outlook.com.au>"]
        cpp = 17
    )"sv;

    try
    {
        toml::table tbl = toml::parse(some_toml);
        std::cout << tbl << "\n";
    }
    catch (const toml::parse_error& err)
    {
        std::cerr << "Parsing failed:\n" << err << "\n";
        return 1;
    }

    return 0;
}
@endcpp

@out
[library]
authors = [ 'Mark Gillard <mark.gillard@outlook.com.au>' ]
cpp = 17
name = 'toml++'
@endout

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section parsing-streams Iostreams

toml::parse() works with a `std::istream` too:

@cpp
std::stringstream ss{ std::string{ some_toml } };
toml::table tbl = toml::parse(ss);
@endcpp

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section parsing-errors Custom error formatting

The examples above use an overloaded `operator<<` with ostreams to print basic error messages, and look like this:

@out
Error while parsing key: expected bare key starting character or string delimiter, saw '?'
(error occurred at line 2, column 5)
@endout

The library doesn't natively support error colouring in TTY environments, but instead provides the requisite information
for you to build that and any other custom error handling yourself if necessary via toml::parse_error's source()
and description() members:

@cpp
toml::table tbl;
try
{
    tbl = toml::parse_file("configuration.toml");
}
catch (const toml::parse_error& err)
{
    std::cerr
        << "Error parsing file '" << *err.source().path
        << "':\n" << err.description()
        << "\n (" << err.source().begin << ")\n";
    return 1;
}
@endcpp

Use toml::get_line() if you'd like to show the line with the error in it:

@cpp
static constexpr auto source = R"(
name = "toml++"
cpp = 17 or later
)"sv;

try
{
    toml::table tbl = toml::parse(source);
}
catch (const toml::parse_error& err)
{
    const toml::source_position pos = err.source().begin;
    std::cerr << err.description() << "\n\n"
              << toml::get_line(source, pos.line).value_or(""sv) << "\n"
              << std::string(pos.column - 1, ' ') << "^\n";
}
@endcpp

@out
Error while parsing key-value pair: expected a comment or line break, saw 'o'

cpp = 17 or later
         ^
@endout

> [!NOTE]
> One error means the whole document fails to parse. A document that violates the TOML spec is not TOML, and therefore
> it would be erroneous to accept it as such. You don't expect a C++ compiler to keep accepting code after it finds a
> syntax error; this is no different.

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section parsing-without-exceptions Handle errors without exceptions

Can't (or won't) use exceptions? That's fine too. You can disable exceptions in your compiler flags and/or
explicitly disable the library's use of them by setting the option #TOML_EXCEPTIONS to `0`. In either case,
the parsing functions return a toml::parse_result instead of a toml::table:

@cpp
#include <iostream>

#define TOML_EXCEPTIONS 0 // only necessary if you've left them enabled in your compiler
#include <toml++/toml.hpp>

int main()
{
    toml::parse_result result = toml::parse_file("configuration.toml");

    if (!result)
    {
        std::cerr << "Parsing failed:\n" << result.error() << "\n";
        return 1;
    }

    do_stuff_with_your_config(std::move(result).table()); // 'steal' the table from the result
    return 0;
}
@endcpp

A toml::parse_result is a toml::table or a toml::parse_error; it only models one or the other at any given time.

You can also get node views and iterators directly from a toml::parse_result. They don't actually have to map to
anything, so you can skip error checking altogether in some circumstances:

@cpp
toml::parse_result result = toml::parse_file("config.toml");

auto game_speed = result["speed"].value_or(1.0); // works OK even if parsing failed

for (auto&& [key, value] : result)
{
    // ... this loop will never run if parsing failed
}
@endcpp

> [!WARNING]
> If you link to a compiled build of toml++, #TOML_EXCEPTIONS must be the same as it was when the library was built.
> Otherwise you'll get linker errors.
