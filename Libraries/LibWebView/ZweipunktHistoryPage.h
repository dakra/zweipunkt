/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonValue.h>
#include <AK/Noncopyable.h>
#include <AK/String.h>
#include <LibWebView/Forward.h>

namespace WebView {

// Answers the about:history pages of the server from its history, as UI/Qt/HistoryPage.cpp does from that of the
// browser with windows. There is one of these at a time.
class ZweipunktHistoryPage {
    AK_MAKE_NONCOPYABLE(ZweipunktHistoryPage);
    AK_MAKE_NONMOVABLE(ZweipunktHistoryPage);

public:
    explicit ZweipunktHistoryPage(HistoryStore&);
    ~ZweipunktHistoryPage();

private:
    void received_message(u64 page, String const& name, JsonValue const& data);
    void send_entries(u64 page, JsonObject const& query);

    HistoryStore& m_history_store;
};

}
