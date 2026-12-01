// tests/pagination.cpp — unit tests for caramel pagination
#include <caramel/pagination/paginator.hpp>
#include <cassert>
#include <iostream>
#include <string>

using namespace caramel;
using caramel::db::Row;
using caramel::db::Value;

static int passed = 0, failed = 0;

static void require(bool cond, const char *msg) {
    if (cond) { ++passed; std::cout << "  PASS: " << msg << "\n"; }
    else       { ++failed; std::cerr << "  FAIL: " << msg << "\n"; }
}

// Helper: make a Row with a single "id" column
static Row make_row(int64_t id) {
    return Row({"id"}, {Value{id}});
}

static void test_length_aware_basic() {
    std::cout << "--- LengthAwarePaginator basic ---\n";
    std::vector<Row> rows;
    for (int i = 1; i <= 5; ++i) rows.push_back(make_row(i));
    LengthAwarePaginator p(std::move(rows), /*total=*/23, /*per_page=*/5, /*page=*/2);

    require(p.total()         == 23, "total is 23");
    require(p.per_page()      == 5,  "per_page is 5");
    require(p.current_page()  == 2,  "current_page is 2");
    require(p.last_page()     == 5,  "last_page is ceil(23/5)=5");
    require(p.has_more_pages(),       "has more pages");
    require(!p.on_first_page(),       "not on first page");
    require(p.from()          == 6,  "from is 6");
    require(p.to()            == 10, "to is 10");
    require(p.next_page().has_value(),     "next_page exists");
    require(*p.next_page()    == 3,  "next_page is 3");
    require(p.previous_page().has_value(), "previous_page exists");
    require(*p.previous_page() == 1, "previous_page is 1");
    require(p.items().size()  == 5,  "items count is 5");
}

static void test_length_aware_last_page() {
    std::cout << "--- LengthAwarePaginator last page ---\n";
    std::vector<Row> rows;
    for (int i = 0; i < 3; ++i) rows.push_back(make_row(i));
    LengthAwarePaginator p(std::move(rows), /*total=*/23, /*per_page=*/5, /*page=*/5);
    require(!p.has_more_pages(), "last page: no more pages");
    require(!p.next_page().has_value(), "last page: no next_page");
    require(p.from() == 21, "from is 21");
    require(p.to()   == 23, "to is 23");
}

static void test_length_aware_empty() {
    std::cout << "--- LengthAwarePaginator empty result ---\n";
    LengthAwarePaginator p({}, 0, 15, 1);
    require(p.last_page()     == 1,  "empty: last_page is 1");
    require(!p.has_more_pages(),      "empty: no more pages");
    require(p.from()          == 0,  "empty: from is 0");
    require(p.to()            == -1, "empty: to is -1");
}

static void test_length_aware_json() {
    std::cout << "--- LengthAwarePaginator to_json ---\n";
    std::vector<Row> rows = {make_row(1)};
    LengthAwarePaginator p(std::move(rows), 10, 5, 1);
    auto j = p.to_json();
    require(j.find("\"current_page\":1") != std::string::npos, "json has current_page");
    require(j.find("\"total\":10")       != std::string::npos, "json has total");
    require(j.find("\"last_page\":2")    != std::string::npos, "json has last_page");
    require(j.find("\"has_more_pages\":true") != std::string::npos, "json has_more_pages=true");
}

static void test_simple_paginator() {
    std::cout << "--- Paginator (simple) ---\n";
    // Fetch per_page+1 to detect more
    std::vector<Row> rows;
    for (int i = 1; i <= 16; ++i) rows.push_back(make_row(i));  // 16 = 15+1 sentinel
    Paginator p(std::move(rows), /*per_page=*/15, /*page=*/1);
    require(p.has_more_pages(),   "simple: has more");
    require(p.items().size()==15, "simple: sentinel removed");
    require(p.on_first_page(),    "simple: on first page");
    require(!p.previous_page().has_value(), "simple: no previous on page 1");
    require(p.next_page().has_value(),      "simple: next_page exists");
    require(*p.next_page() == 2,            "simple: next_page is 2");
}

static void test_simple_paginator_no_more() {
    std::cout << "--- Paginator no more pages ---\n";
    std::vector<Row> rows;
    for (int i = 0; i < 5; ++i) rows.push_back(make_row(i));
    Paginator p(std::move(rows), /*per_page=*/15, /*page=*/3);
    require(!p.has_more_pages(), "simple: no more pages");
    require(p.items().size()==5, "simple: all items kept");
    require(p.previous_page().has_value(), "simple: previous page exists");
}

static void test_cursor_encode_decode() {
    std::cout << "--- Cursor encode/decode ---\n";
    Cursor c;
    c.column  = "id";
    c.value   = "42";
    c.forward = true;
    std::string enc = c.encode();
    auto dec = Cursor::decode(enc);
    require(dec.has_value(),      "decoded successfully");
    require(dec->column == "id",  "column round-trips");
    require(dec->value  == "42",  "value round-trips");
    require(dec->forward == true, "forward round-trips");

    // With pipe in value
    Cursor c2;
    c2.column  = "name";
    c2.value   = "foo|bar";
    c2.forward = false;
    auto dec2 = Cursor::decode(c2.encode());
    require(dec2.has_value(),         "pipe-value decoded");
    require(dec2->value == "foo|bar", "pipe in value round-trips");
    require(!dec2->forward,           "backward direction round-trips");
}

static void test_cursor_paginator() {
    std::cout << "--- CursorPaginator ---\n";
    std::vector<Row> rows;
    for (int64_t i = 1; i <= 16; ++i) rows.push_back(make_row(i));  // sentinel
    CursorPaginator p(std::move(rows), 15, std::nullopt, "id");
    require(p.has_more_pages(), "cursor: has more");
    require(p.items().size()==15, "cursor: sentinel removed");
    auto nc = p.next_cursor();
    require(nc.has_value(), "cursor: next_cursor produced");
    require(nc->column == "id", "cursor: next_cursor column=id");
    require(nc->value  == "15", "cursor: next_cursor value=15");
    require(nc->forward,        "cursor: next_cursor is forward");
    // No previous cursor on first page (no incoming cursor)
    require(!p.previous_cursor().has_value(), "cursor: no prev on first page");
}

static void test_cursor_paginator_no_more() {
    std::cout << "--- CursorPaginator no more ---\n";
    std::vector<Row> rows;
    for (int64_t i = 1; i <= 5; ++i) rows.push_back(make_row(i));
    CursorPaginator p(std::move(rows), 15, std::nullopt, "id");
    require(!p.has_more_pages(), "cursor: no more pages");
    require(!p.next_cursor().has_value(), "cursor: no next_cursor");
}

int main() {
    test_length_aware_basic();
    test_length_aware_last_page();
    test_length_aware_empty();
    test_length_aware_json();
    test_simple_paginator();
    test_simple_paginator_no_more();
    test_cursor_encode_decode();
    test_cursor_paginator();
    test_cursor_paginator_no_more();

    std::cout << "\nResult: " << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
