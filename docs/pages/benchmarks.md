@page benchmarks Benchmarks
@tableofcontents

These results compare toml++ with older versions of itself, and with other libraries for C, C++, Go, JavaScript, Python
and Rust. The comparison runs on GitHub Actions every month and for each release of toml++, and uses the latest release
of the other libraries.

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section benchmarks-results Results

@htmlonly

<link rel="stylesheet" href="benchmarks.css">
<div id="benchmarks" data-src="https://raw.githubusercontent.com/marzer/tomlplusplus/ci-metadata/benchmarks.json">
<noscript>The results need JavaScript.</noscript>
</div>
<script defer src="benchmarks.js"></script>

@endhtmlonly

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section benchmarks-method Method

Each library parses the same documents into the type it has for arbitrary TOML, then formats them as text again. All of
them run on the same machine, in three rounds, and the best round counts. The averages are geometric means of the speeds
relative to toml++.

Speeds are in megabytes of the source document per second, for formatting as well as parsing.

`bundled` is a file from the toml++ repository, and `cargo-lock` is the lock file of Rust's package manager. The other
documents are generated. `mixed` has a bit of everything, `unicode` is the same with some non-ASCII words, and the rest
have mostly strings, numbers, nested values or small tables.

Times are wall-clock times of repeated runs in one process. The first run in a new process is slower, most of all in
JavaScript. Go and JavaScript collect garbage on extra threads.

The JavaScript, Python and Rust libraries take text that is already decoded, and the decoding isn't timed.

The C and C++ libraries are built with Clang in CMake's release configuration. The Rust library is built with link-time
optimisation. Everything else has default settings.

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section benchmarks-libraries Notes on the libraries

-   rtoml is a Python binding to a Rust library.
-   smol-toml runs with its `integersAsBigInt` option set to `asNeeded`. By default it rejects large integers.
-   toml11 and tomlkit keep the comments in a document. The others discard them.
-   tomlc17 doesn't check that a document is valid UTF-8 unless it's told to. It has no formatter.
-   tomlkit also keeps the layout, so that a file can be edited and written back. Parsing is much slower as a result.
    Formatting isn't timed, because tomlkit prints the layout it stored.
-   tomllib is the parser in Python's standard library. It's written in Python, and has no formatter.

<!-- --------------------------------------------------------------------------------------------------------------- -->

@section benchmarks-running Running the comparison

[CONTRIBUTING.md](https://github.com/marzer/tomlplusplus/blob/master/CONTRIBUTING.md#comparing-with-other-implementations)
has the instructions. The code is in
[benchmarks/compare](https://github.com/marzer/tomlplusplus/tree/master/benchmarks/compare). If it treats a library
unfairly, please [open an issue](https://github.com/marzer/tomlplusplus/issues).
