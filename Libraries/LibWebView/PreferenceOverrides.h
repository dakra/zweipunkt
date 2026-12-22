/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <LibWebCommon/CSS/PreferredColorScheme.h>
#include <LibWebCommon/CSS/PreferredContrast.h>
#include <LibWebCommon/CSS/PreferredMotion.h>

namespace WebView {

// What the pages of one view are told that the user prefers, in place of the application's preferences.
struct PreferenceOverrides {
    Optional<Web::CSS::PreferredColorScheme> color_scheme {};
    Optional<Web::CSS::PreferredContrast> contrast {};
    Optional<Web::CSS::PreferredMotion> motion {};
};

}
