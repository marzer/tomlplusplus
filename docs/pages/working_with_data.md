@page working_with_data Work with TOML data
@tableofcontents

A TOML document is a tree of values, arrays and tables, represented as the toml::value, toml::array
and toml::table, respectively. All three inherit from toml::node, and can be easily accessed via
the toml::node_view.

The examples on this page use this document:

@godbolt{TnevafTKd}

@cpp
static constexpr auto source = R"(
    str = "hello world"

    numbers = [ 1, 2, 3, "four", 5.0 ]
    vegetables = [ "tomato", "onion", "mushroom", "lettuce" ]
    minerals = [ "quartz", "iron", "copper", "diamond" ]

    [animals]
    cats = [ "tiger", "lion", "puma" ]
    birds = [ "macaw", "pigeon", "canary" ]
    fish = [ "salmon", "trout", "carp" ]
)"sv;
toml::table tbl = toml::parse(source);
@endcpp

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section data-values Get values

There are different ways of directly querying data:

@cpp
std::optional<std::string_view> str1 = tbl["str"].value<std::string_view>();
std::optional<std::string>      str2 = tbl["str"].value<std::string>();
std::string_view                str3 = tbl["str"].value_or(""sv);
std::string&                    str4 = tbl["str"].ref<std::string>(); // ~~dangerous~~

std::cout << *str1 << "\n";
std::cout << *str2 << "\n";
std::cout << str3 << "\n";
std::cout << str4 << "\n";
@endcpp

@out
hello world
hello world
hello world
hello world
@endout

-   `value()` gets an `optional<T>` containing the underlying value, or an empty optional if it didn't exist or was a
    different type.
-   `value_or()` gets the underlying value, or a default if it didn't exist or was a different type.
-   `ref()` gets an lvalue reference to the underlying value; assumes the value exists and already is of the correct type.

My personal preference is to use `value_or()` since it can infer the type.

Both `value()` and `value_or()` allow for some sane conversions where appropriate (e.g. the value was actually an int,
but you asked for a double). Use `value_exact()` if you don't want that.

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section data-node-views Nested values

Node-views can be chained to quickly query deeper:

@cpp
std::cout << "cats: " << tbl["animals"]["cats"] << "\n";
std::cout << "fish[1]: " << tbl["animals"]["fish"][1] << "\n";

// can also be retrieved via absolute path
std::cout << "cats: " << tbl.at_path("animals.cats") << "\n";
std::cout << "fish[1]: " << tbl.at_path("animals.fish[1]") << "\n";

// ...even if the element doesn't exist
std::cout << "dinosaurs: " << tbl["animals"]["dinosaurs"] << "\n"; //no dinosaurs :(
@endcpp

@out
cats: [ 'tiger', 'lion', 'puma' ]
fish[1]: 'trout'
cats: [ 'tiger', 'lion', 'puma' ]
fish[1]: 'trout'
dinosaurs:
@endout

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section data-required-values Required values

If you'd like a missing value to be an error, you can do that with a small helper function:

@cpp
template <typename T>
T get_required(const toml::table& config, std::string_view path)
{
    const auto node = config.at_path(path);
    if (!node)
        throw std::runtime_error{ "missing value: " + std::string{ path } };

    const std::optional<T> value = node.value<T>();
    if (!value)
    {
        std::ostringstream msg;
        msg << "wrong type for " << path << ": saw " << node.type()
            << " at " << node.node()->source().begin;
        throw std::runtime_error{ msg.str() };
    }
    return *value;
}
@endcpp

@cpp
for (auto path : { "str"sv, "animals.dinosaurs"sv, "numbers"sv })
{
    try
    {
        std::cout << get_required<std::string>(tbl, path) << "\n";
    }
    catch (const std::runtime_error& err)
    {
        std::cout << err.what() << "\n";
    }
}
@endcpp

@out
hello world
missing value: animals.dinosaurs
wrong type for numbers: saw array at line 4, column 15
@endout

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section data-arrays Work with arrays

Arrays are very similar to `std::vector`. Visitation with `for_each()` helps deal with heterogeneous data:

@cpp
// get a toml::node_view of the element 'numbers' using operator[]
auto numbers = tbl["numbers"];
std::cout << "table has 'numbers': " << !!numbers << "\n";
std::cout << "numbers is an: " << numbers.type() << "\n";
std::cout << "numbers: " << numbers << "\n";

// get the underlying array object to do some more advanced stuff
if (toml::array* arr = numbers.as_array())
{
    arr->for_each([](auto&& el)
    {
        if constexpr (toml::is_number<decltype(el)>)
            (*el)++;
        else if constexpr (toml::is_string<decltype(el)>)
            el = "five"sv;
    });

    arr->push_back(7);
    arr->emplace_back<toml::array>(8, 9);
    std::cout << "numbers: " << numbers << "\n";
}
@endcpp

@out
table has 'numbers': 1
numbers is an: array
numbers: [ 1, 2, 3, 'four', 5.0 ]
numbers: [ 2, 3, 4, 'five', 6.0, 7, [ 8, 9 ] ]
@endout

> [!WARNING]
> `as_array()` returns a pointer, so `arr[0]` is just array notation on a raw pointer. Use `(*arr)[0]` to get the first
> element.

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section data-vectors Copy an array into a std::vector

You can use strongly-typed visitor callbacks to select for only a specific element type:

@cpp
std::vector<std::string> cats;
if (toml::array* arr = tbl["animals"]["cats"].as_array())
    arr->for_each([&](const toml::value<std::string>& cat) { cats.push_back(*cat); });
@endcpp

This skips the other elements. To treat them as an error, use `is_homogeneous()` first:

@cpp
toml::node* bad_node{};
if (!tbl["numbers"].is_homogeneous(toml::node_type::integer, bad_node))
{
    std::cerr << "'numbers' must contain only integers (saw a " << bad_node->type() << " element at "
              << bad_node->source().begin << ")\n";
}
@endcpp

@out
'numbers' must contain only integers (saw a string element at line 4, column 26)
@endout

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section data-tables Iterate over tables

The object you get back from a table's `operator[]` is not a table, but a toml::node_view. It's a proxy type that's
meant to be able to represent _any_ TOML object, so it doesn't work in a ranged-for. The solution here is to use
`as_table()` or `ref()`:

@cpp
// using as_table() (returns a pointer, null if the object wasn't a table)
if (toml::table* animals = tbl["animals"].as_table())
{
    for (auto&& [key, value] : *animals)
        std::cout << key << " is an: " << value.type() << "\n";
}

// using ref() (returns a reference; assumes you know it's already a table)
for (auto&& [key, value] : tbl["animals"].ref<toml::table>())
    std::cout << key << ": " << toml::node_view{ value } << "\n";
@endcpp

@out
birds is an: array
cats is an: array
fish is an: array
birds: [ 'macaw', 'pigeon', 'canary' ]
cats: [ 'tiger', 'lion', 'puma' ]
fish: [ 'salmon', 'trout', 'carp' ]
@endout

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section data-arrays-of-tables Arrays of tables

An array of tables is a regular toml::array, populated with each table:

@cpp
toml::table shop = toml::parse(R"(
    [[products]]
    name = "Hammer"
    sku = 738594937

    [[products]]
    name = "Nail"
    sku = 284758393
)"sv);

if (toml::array* products = shop["products"].as_array())
{
    products->for_each([](const toml::table& product)
    {
        std::cout << product["name"].value_or(""sv) << ": " << product["sku"].value_or(0) << "\n";
    });
}
@endcpp

@out
Hammer: 738594937
Nail: 284758393
@endout

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section data-modifying Add and change values

`operator[]` gets you a toml::node_view, which is essentially just a pointer with some extra syntax sugar. You can't
assign a value to one. If you want to add new elements to arrays or new KVPs to tables, you need to first cast the node
to the actual underlying container type and manipulate it that way:

@cpp
toml::table config;
config.insert_or_assign("hello", toml::table{ { "key1", true } });

toml::table* child = config["hello"].as_table();
child->insert_or_assign("key2", false);

std::cout << config << "\n";
@endcpp

@out
[hello]
key1 = true
key2 = false
@endout

Since the casting stuff is a bit tedious it's usually easier to build your configs bottom-up where possible, e.g.:

@cpp
toml::table hello{ { "key1", true } };
hello.insert_or_assign("key2", false);

toml::table config;
config.insert_or_assign("hello", std::move(hello));
@endcpp

As a general rule I've followed all of the idioms and semantics of the `std` containers where possible. toml::array
works like `std::vector`, and toml::table works like `std::map`.

> [!WARNING]
> By putting dots in a key, you're telling toml++ you literally want dots in the key. If you want a `name`
> inside an `author` table, you need to nest a toml::table.

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section data-dates Dates and times

From C++20, you can convert toml::date, toml::time and toml::date_time to their `std::chrono` equivalents using
`to_chrono()`:

@cpp
toml::table event = toml::parse("when = 2021-11-05T18:30:00Z");

if (auto when = event["when"].value<toml::date_time>())
{
    // empty if the date_time was out of range
    if (auto time_point = when->to_chrono<std::chrono::seconds>())
        std::cout << "seconds since 1970: " << time_point->time_since_epoch().count() << "\n";
}
@endcpp

@out
seconds since 1970: 1636137000
@endout

> [!NOTE]
> toml::date_time converts to a `std::chrono::local_time`, and the offset is ignored. If you need it, you can subtract
> `when->offset->to_chrono()` from the result.
