#pragma once
// caramel/pagination/paginator.hpp
// Laravel-compatible paginators: Paginator (simple prev/next) and
// LengthAwarePaginator (with total/last-page awareness).
// Also provides CursorPaginator for cursor-based navigation.
//
// Usage:
//   auto page = db::table("users").orderBy("id")
//                 .paginate(conn, /*per_page=*/15, /*page=*/2);
//   page.items()       // vector<Row>
//   page.total()       // int64_t  total count
//   page.per_page()    // 15
//   page.current_page() // 2
//   page.last_page()   // ceil(total/per_page)
//   page.has_more_pages()
//   page.to_json()     // nlohmann-compatible JSON object string

#include <caramel/database/row.hpp>

#include <cmath>
#include <cstdint>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace caramel {

// ---------------------------------------------------------------------------
// LengthAwarePaginator — knows total count and last page
// ---------------------------------------------------------------------------
class LengthAwarePaginator {
public:
    LengthAwarePaginator(std::vector<db::Row> items,
                         int64_t total,
                         int64_t per_page,
                         int64_t current_page)
        : items_(std::move(items)),
          total_(total),
          per_page_(per_page > 0 ? per_page : 15),
          current_page_(current_page >= 1 ? current_page : 1) {}

    const std::vector<db::Row> &items() const { return items_; }
    int64_t total()        const { return total_; }
    int64_t per_page()     const { return per_page_; }
    int64_t current_page() const { return current_page_; }

    int64_t last_page() const {
        if (total_ <= 0) return 1;
        return static_cast<int64_t>(std::ceil(
            static_cast<double>(total_) / static_cast<double>(per_page_)));
    }

    bool has_more_pages() const { return current_page_ < last_page(); }
    bool on_first_page()  const { return current_page_ == 1; }

    int64_t from() const {
        if (items_.empty()) return 0;
        return (current_page_ - 1) * per_page_ + 1;
    }
    int64_t to() const {
        return from() + static_cast<int64_t>(items_.size()) - 1;
    }

    // next / previous page numbers (nullopt if no such page)
    std::optional<int64_t> next_page() const {
        if (has_more_pages()) return current_page_ + 1;
        return std::nullopt;
    }
    std::optional<int64_t> previous_page() const {
        if (current_page_ > 1) return current_page_ - 1;
        return std::nullopt;
    }

    // Minimal JSON representation compatible with Laravel's toArray() format
    std::string to_json() const {
        std::ostringstream o;
        o << "{"
          << "\"current_page\":" << current_page_ << ","
          << "\"per_page\":" << per_page_ << ","
          << "\"total\":" << total_ << ","
          << "\"last_page\":" << last_page() << ","
          << "\"from\":" << from() << ","
          << "\"to\":" << to() << ","
          << "\"has_more_pages\":" << (has_more_pages() ? "true" : "false");
        if (auto np = next_page())
            o << ",\"next_page\":" << *np;
        if (auto pp = previous_page())
            o << ",\"prev_page\":" << *pp;
        o << "}";
        return o.str();
    }

private:
    std::vector<db::Row> items_;
    int64_t total_;
    int64_t per_page_;
    int64_t current_page_;
};

// ---------------------------------------------------------------------------
// Paginator — simple prev/next without a total count query
// ---------------------------------------------------------------------------
class Paginator {
public:
    // items should contain per_page+1 rows fetched so we can detect "more pages"
    Paginator(std::vector<db::Row> items,
              int64_t per_page,
              int64_t current_page)
        : per_page_(per_page > 0 ? per_page : 15),
          current_page_(current_page >= 1 ? current_page : 1),
          has_more_(static_cast<int64_t>(items.size()) > per_page_) {
        if (has_more_ && !items.empty())
            items.pop_back();  // discard sentinel
        items_ = std::move(items);
    }

    const std::vector<db::Row> &items() const { return items_; }
    int64_t per_page()     const { return per_page_; }
    int64_t current_page() const { return current_page_; }
    bool has_more_pages()  const { return has_more_; }
    bool on_first_page()   const { return current_page_ == 1; }

    std::optional<int64_t> next_page() const {
        if (has_more_) return current_page_ + 1;
        return std::nullopt;
    }
    std::optional<int64_t> previous_page() const {
        if (current_page_ > 1) return current_page_ - 1;
        return std::nullopt;
    }

    std::string to_json() const {
        std::ostringstream o;
        o << "{"
          << "\"current_page\":" << current_page_ << ","
          << "\"per_page\":" << per_page_ << ","
          << "\"has_more_pages\":" << (has_more_ ? "true" : "false");
        if (auto np = next_page()) o << ",\"next_page\":" << *np;
        if (auto pp = previous_page()) o << ",\"prev_page\":" << *pp;
        o << "}";
        return o.str();
    }

private:
    std::vector<db::Row> items_;
    int64_t per_page_;
    int64_t current_page_;
    bool has_more_;
};

// ---------------------------------------------------------------------------
// CursorPaginator — cursor-based (keyset) pagination; no OFFSET, stable
// ---------------------------------------------------------------------------
struct Cursor {
    std::string column;      // e.g. "id"
    std::string value;       // last seen value as string
    bool forward = true;     // direction: true = next, false = previous

    std::string encode() const {
        // simple base64-ish: col|dir|val (not cryptographically safe)
        std::string raw = column + "|" + (forward ? "1" : "0") + "|" + value;
        // percent-encode '|' so values with pipes survive round-trips
        std::string out;
        for (unsigned char c : raw) {
            if (c == '|') { out += "%7C"; }
            else if (c == '%') { out += "%25"; }
            else { out += static_cast<char>(c); }
        }
        return out;
    }

    static std::optional<Cursor> decode(const std::string &s) {
        // decode percent-encoding
        std::string raw;
        for (std::size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '%' && i + 2 < s.size()) {
                auto hex = s.substr(i + 1, 2);
                if (hex == "7C" || hex == "7c") { raw += '|'; i += 2; }
                else if (hex == "25") { raw += '%'; i += 2; }
                else raw += s[i];
            } else {
                raw += s[i];
            }
        }
        // split by '|' (first and second occurrences only)
        auto p1 = raw.find('|');
        if (p1 == std::string::npos) return std::nullopt;
        auto p2 = raw.find('|', p1 + 1);
        if (p2 == std::string::npos) return std::nullopt;
        Cursor c;
        c.column  = raw.substr(0, p1);
        c.forward = raw.substr(p1 + 1, p2 - p1 - 1) == "1";
        c.value   = raw.substr(p2 + 1);
        if (c.column.empty()) return std::nullopt;
        return c;
    }
};

class CursorPaginator {
public:
    CursorPaginator(std::vector<db::Row> items,
                    int64_t per_page,
                    std::optional<Cursor> cursor,
                    std::string cursor_column)
        : per_page_(per_page > 0 ? per_page : 15),
          cursor_(cursor),
          cursor_column_(std::move(cursor_column)),
          has_more_(static_cast<int64_t>(items.size()) > per_page_) {
        if (has_more_ && !items.empty())
            items.pop_back();
        items_ = std::move(items);
    }

    const std::vector<db::Row> &items() const { return items_; }
    int64_t per_page() const { return per_page_; }
    bool has_more_pages() const { return has_more_; }

    // Build the next-page cursor from the last item
    std::optional<Cursor> next_cursor() const {
        if (!has_more_ || items_.empty()) return std::nullopt;
        const auto &last = items_.back();
        if (!last.has(cursor_column_)) return std::nullopt;
        Cursor c;
        c.column  = cursor_column_;
        c.value   = last.text(cursor_column_);
        c.forward = true;
        return c;
    }

    // Build the previous-page cursor from the first item
    std::optional<Cursor> previous_cursor() const {
        if (!cursor_.has_value() || items_.empty()) return std::nullopt;
        const auto &first = items_.front();
        if (!first.has(cursor_column_)) return std::nullopt;
        Cursor c;
        c.column  = cursor_column_;
        c.value   = first.text(cursor_column_);
        c.forward = false;
        return c;
    }

    std::string to_json() const {
        std::ostringstream o;
        o << "{"
          << "\"per_page\":" << per_page_ << ","
          << "\"has_more_pages\":" << (has_more_ ? "true" : "false");
        if (auto nc = next_cursor())
            o << ",\"next_cursor\":\"" << nc->encode() << "\"";
        if (auto pc = previous_cursor())
            o << ",\"prev_cursor\":\"" << pc->encode() << "\"";
        o << "}";
        return o.str();
    }

private:
    std::vector<db::Row> items_;
    int64_t per_page_;
    std::optional<Cursor> cursor_;
    std::string cursor_column_;
    bool has_more_;
};

} // namespace caramel
