/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <LibURL/Parser.h>
#include <LibWebView/HistoryStore.h>
#include <LibWebView/WebUI/ApplicationWebUI.h>
#include <LibWebView/ZweipunktHistoryPage.h>
#include <LibWebView/ZweipunktWebView.h>

namespace WebView {

static constexpr size_t default_entries_per_answer = 50;
static constexpr size_t maximum_entries_per_answer = 100;

ZweipunktHistoryPage::ZweipunktHistoryPage(HistoryStore& history_store)
    : m_history_store(history_store)
{
    WebUI::add_application_page("history"_string, "History"_string);
    ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [this](u64 page, String name, JsonValue data) {
            received_message(page, name, data);
        },
        .on_close = {},
    });
}

ZweipunktHistoryPage::~ZweipunktHistoryPage()
{
    ApplicationWebUI::set_callbacks({});
}

// The pages of private views and of those that a program works on list nothing and remove nothing.
static bool has_history(ApplicationWebUI const& web_ui)
{
    auto const* view = as_if<ZweipunktWebView>(web_ui.view());
    return view && view->is_private() == IsPrivate::No && !view->owner().has_value();
}

// The page offers to remove the other pages of the site of an entry that has a site.
static String site_of(HistoryEntry const& entry)
{
    auto url = URL::Parser::basic_parse(entry.url);
    if (!url.has_value() || !url->host().has_value() || url->host()->is_empty_host())
        return {};
    if (auto registrable_domain = url->host()->registrable_domain(); registrable_domain.has_value())
        return registrable_domain.release_value();
    return MUST(String::from_utf8(url->serialized_host()));
}

void ZweipunktHistoryPage::received_message(u64 page, String const& name, JsonValue const& data)
{
    if (!data.is_object())
        return;
    if (name == "loadHistoryEntries"sv) {
        send_entries(page, data.as_object());
        return;
    }
    auto const* web_ui = ApplicationWebUI::find(page);
    if (!web_ui || !has_history(*web_ui))
        return;
    auto text = data.as_object().get_string("url"sv);
    if (!text.has_value())
        return;
    auto url = URL::Parser::basic_parse(*text);
    if (!url.has_value())
        return;
    if (name == "removeHistoryEntry"sv)
        m_history_store.remove_entry_for_url(*url);
    else if (name == "forgetHistorySite"sv)
        m_history_store.remove_entries_for_same_site(*url);
}

void ZweipunktHistoryPage::send_entries(u64 page, JsonObject const& query)
{
    auto* web_ui = ApplicationWebUI::find(page);
    if (!web_ui)
        return;
    auto offset = query.get_integer<size_t>("offset"sv).value_or(0);
    auto limit = min(query.get_integer<size_t>("limit"sv).value_or(default_entries_per_answer), maximum_entries_per_answer);
    auto text = query.get_string("query"sv).value_or({});

    Vector<HistoryEntry> entries;
    if (has_history(*web_ui))
        entries = m_history_store.list_entries(text, offset, limit + 1);
    auto has_more = entries.size() > limit;
    if (has_more)
        entries.resize(limit);

    JsonArray list;
    for (auto const& entry : entries) {
        String favicon;
        if (entry.favicon_png.has_value()) {
            if (auto encoded = encode_base64(entry.favicon_png->bytes()); !encoded.is_error())
                favicon = encoded.release_value();
        }
        JsonObject object;
        object.set("url"sv, entry.url);
        object.set("title"sv, entry.title.value_or({}));
        object.set("faviconBase64Png"sv, move(favicon));
        object.set("visitCount"sv, entry.visit_count);
        object.set("lastVisitedTime"sv, entry.last_visited_time.milliseconds_since_epoch());
        object.set("siteKey"sv, site_of(entry));
        list.must_append(move(object));
    }

    JsonObject answer;
    answer.set("requestId"sv, query.get_integer<i64>("requestId"sv).value_or(0));
    answer.set("query"sv, move(text));
    answer.set("offset"sv, offset);
    answer.set("hasMore"sv, has_more);
    answer.set("entries"sv, move(list));
    web_ui->send_to_page("loadHistoryEntries"_string, move(answer));
}

}
