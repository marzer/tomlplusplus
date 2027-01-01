@page compile_times Speed up compilation
@tableofcontents

Because toml++ is a header-only library of nontrivial size you might find that compilation times noticeably
increase after you add it to your project, especially if you add the library's header somewhere that's visible from
a large number of translation units. You can counter this by disabling header-only mode and explicitly controlling
where the library's implementation is compiled.

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section compile-times-header-only Step 1: Set TOML_HEADER_ONLY to 0 before including toml++

This must be the same everywhere, so either set #TOML_HEADER_ONLY as a global `#define` in your build system, or
do it manually before including toml++ in some global header that's used everywhere in your project:

@cpp
// global_header_that_includes_toml++.hpp

#define TOML_HEADER_ONLY 0
#include <toml.hpp>
@endcpp

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section compile-times-implementation Step 2: Define TOML_IMPLEMENTATION before including toml++ in one specific translation unit

@cpp
// some_code_file.cpp

#define TOML_IMPLEMENTATION
#include "global_header_that_includes_toml++.hpp"
@endcpp

> [!WARNING]
> #TOML_IMPLEMENTATION should be defined _before_ including anything that includes toml++ (even transitively), otherwise
> you'll get undefined symbol linker errors. Make sure the definition only appears once in your project, otherwise
> you'll get multiply-defined symbol linker errors.

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section compile-times-features Bonus Step: Disable any library features you don't need

Some library features can be disabled wholesale so you can avoid paying the compilation cost if you don't need them.
For example, if all you need to do is serialize some code-generated TOML and don't actually need the parser at all, you
can set #TOML_ENABLE_PARSER to `0` to disable the parser altogether. This can yield fairly significant compilation
speedups since the parser accounts for a good chunk of the library's code.

From C++20, setting #TOML_ENABLE_CHRONO to `0` stops toml++ including `<chrono>`, which is expensive to compile.

The full list of configurables can be found on the @ref configuration page.
