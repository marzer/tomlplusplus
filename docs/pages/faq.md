@page faq FAQ
@tableofcontents

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section faq-order Why are my keys re-ordered when I print them?

It's just a side-effect of using `std::map` under the hood. The TOML spec explicitly states that order doesn't matter,
so the library is written with this in mind.

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section faq-comments Can I preserve comments and whitespace?

No. It's a huge departure from the design of the library, and there are other C++ implementations that can do this, e.g.
[toml11](https://github.com/ToruNiina/toml11). There's a lengthy discussion in
[#28](https://github.com/marzer/tomlplusplus/issues/28).

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section faq-structs Can I convert TOML to and from my own types?

Nope, there's no way to do that currently. If you're deserializing a lot of different struct types you may find
[toml11](https://github.com/ToruNiina/toml11) a bit more flexible in this area.

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section faq-merging Can I merge multiple TOML files?

Not with a single function call, because there's no one answer to "which one wins?" that will work for all cases.
Fortunately it's entirely achievable with the existing API. The
[toml_merger](https://github.com/marzer/tomlplusplus/blob/master/examples/toml_merger.cpp) example demonstrates one way
of going about this.

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section faq-null How do I represent null?

You can't; TOML doesn't have a null. Leave the key out instead. Reading a key that isn't there gets you an empty
`std::optional` or your default value (see @ref data-values).

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section faq-uint64 Why can't I insert a uint64_t?

TOML integers are 64-bit _signed_ ints, so C++ `uint64_t`'s are a bit tricky - they can't be supported losslessly. If
you know the value is already within the `int64_t` range, the solution here is for you to explicitly cast the source
value beforehand:

@cpp
tbl.insert_or_assign("size", static_cast<int64_t>(size));
@endcpp

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section faq-windows-paths Why won't my Windows paths parse?

Backslashes start an escape sequence in a double-quoted string. I'd recommend always using single-quoted literal strings
for paths, to avoid exactly this sort of problem:

```toml
bad = "C:\Users\mark"
good = 'C:\Users\mark'
```
