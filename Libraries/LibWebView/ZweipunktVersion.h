/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/String.h>
#include <AK/StringView.h>

namespace WebView {

// The version of the server, whose releases are apart from those of Ladybird and of ladybird.el.
inline constexpr auto ZWEIPUNKT_VERSION = "0.3.0"sv;

// The release of Ladybird that this branch is based on, and the day of its commit.
inline constexpr auto ZWEIPUNKT_LADYBIRD_VERSION = "2026.53.0"sv;
inline constexpr auto ZWEIPUNKT_LADYBIRD_DATE = "2026-12-30"sv;

// What --version prints and a client reads in the welcome.
inline String zweipunkt_version_string()
{
    return MUST(String::formatted("zweipunkt {} (Ladybird {}, {})", ZWEIPUNKT_VERSION, ZWEIPUNKT_LADYBIRD_VERSION, ZWEIPUNKT_LADYBIRD_DATE));
}

}
