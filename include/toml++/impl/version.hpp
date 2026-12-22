//# This file is a part of toml++ and is subject to the the terms of the MIT license.
//# Copyright (c) Mark Gillard <mark.gillard@outlook.com.au>
//# See https://github.com/marzer/tomlplusplus/blob/master/LICENSE for the full license text.
// SPDX-License-Identifier: MIT
#pragma once

#define TOML_LIB_MAJOR 3
#define TOML_LIB_MINOR 5
#define TOML_LIB_PATCH 2

#ifndef TOML_LANG_MAJOR
#define TOML_LANG_MAJOR 1
#endif
/// \def TOML_LANG_MAJOR
/// \ingroup configuration
/// \brief Major version of the TOML language the parser accepts.
/// \detail Defaults to `1`.

#ifndef TOML_LANG_MINOR
#define TOML_LANG_MINOR 1
#endif
/// \def TOML_LANG_MINOR
/// \ingroup configuration
/// \brief Minor version of the TOML language the parser accepts.
/// \detail Defaults to `1`.
/// \remark With #TOML_HEADER_ONLY disabled, set it where the library is compiled too.

#ifndef TOML_LANG_PATCH
#define TOML_LANG_PATCH 0
#endif
/// \def TOML_LANG_PATCH
/// \ingroup configuration
/// \brief Patch version of the TOML language the parser accepts.
/// \detail Defaults to `0`.
