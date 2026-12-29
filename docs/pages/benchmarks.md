@page benchmarks Benchmarks
@tableofcontents

These results compare toml++ with its older versions, and with other TOML libraries for C, C++, Go, JavaScript, Python
and Rust. They are measured on GitHub Actions every month and for each release of toml++, using the latest release of the
other libraries.

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section benchmarks-results Results

@htmlonly

<link rel="stylesheet" href="benchmarks.css">
<div id="benchmarks" data-src="https://raw.githubusercontent.com/marzer/tomlplusplus/ci-metadata/benchmarks.json">
<noscript>Enable JavaScript to see the results.</noscript>
</div>
<script defer src="benchmarks.js"></script>

@endhtmlonly

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section benchmarks-method Method

Each library parses the documents into its generic table type, such as `toml::table` in toml++ or `dict` in Python, and
then formats that table as TOML.

Everything runs on the same machine. Each measurement is made three times, and the fastest one is used. The averages are
geometric means of the speeds relative to toml++.

Speeds are in megabytes per second, using the size of the original document for both parsing and formatting.

These are the documents:

-   `bundled`: the example document from the toml++ repository
-   `cargo-lock`: the lock file of Cargo, Rust's package manager
-   `mixed`: every type of value, in tables and arrays of tables
-   `unicode`: like `mixed`, with many non-ASCII words
-   `strings`: mostly strings
-   `numbers`: mostly integers, floats and dates
-   `nested`: deeply nested arrays, inline tables and dotted keys
-   `tables`: many small tables

All except `bundled` and `cargo-lock` are generated.

A measurement is the typical time of many runs in one process. The first few runs are slower, especially in JavaScript,
and have little effect on the result. Go and JavaScript also do some garbage collection on other threads, and that CPU
time isn't counted.

The JavaScript, Python and Rust libraries parse text that has already been decoded from UTF-8. The decoding isn't timed.

The C and C++ libraries are built with Clang in CMake's Release configuration, and the Rust library is built with
link-time optimisation. The other languages use their default settings.

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section benchmarks-libraries Notes on the libraries

-   rtoml is a Python binding for a Rust library.
-   smol-toml is run with its `integersAsBigInt` option set to `asNeeded`, because it rejects large integers by default.
-   toml11 and tomlkit preserve comments. The other libraries discard them.
-   tomlc17 has no formatter. It can check that a document is valid UTF-8, but doesn't by default.
-   tomlkit also preserves the layout of a document, which makes parsing much slower. Formatting isn't timed, because
    tomlkit only has to print the layout it stored.
-   tomllib is part of Python's standard library. It's written in Python, and has no formatter.

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section benchmarks-running Running the comparison

The code is in [benchmarks/compare](https://github.com/marzer/tomlplusplus/tree/master/benchmarks/compare), and
[CONTRIBUTING.md](https://github.com/marzer/tomlplusplus/blob/master/CONTRIBUTING.md#comparing-with-other-implementations)
explains how to run it. If a library could be tested more fairly, please
[open an issue](https://github.com/marzer/tomlplusplus/issues).
