// src/view.cpp — Caramel Blade-like template engine implementation.
#include <caramel/view.hpp>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>

namespace caramel::view {

// ----- Helpers ---------------------------------------------------------------

std::string Engine::html_escape(const std::string &s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (unsigned char c : s) {
        switch (c) {
        case '&':  out += "&amp;";  break;
        case '<':  out += "&lt;";   break;
        case '>':  out += "&gt;";   break;
        case '"':  out += "&quot;"; break;
        case '\'': out += "&#039;"; break;
        default:   out += char(c);  break;
        }
    }
    return out;
}

std::string Engine::trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
        s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
        s.remove_suffix(1);
    return std::string(s);
}

std::string Engine::load_template(std::string_view name) const {
    std::string key(name);
    if (cache_enabled_) {
        auto it = template_cache_.find(key);
        if (it != template_cache_.end())
            return it->second;
    }
    // Convert dots to path separators: "admin.users" → "admin/users"
    std::string rel(name);
    for (char &c : rel) if (c == '.') c = '/';
    auto path = template_dir_ / (rel + extension_);
    std::ifstream f(path);
    if (!f)
        throw ViewError("Template not found: " + path.string());
    std::ostringstream ss;
    ss << f.rdbuf();
    std::string src = ss.str();
    if (cache_enabled_)
        template_cache_[key] = src;
    return src;
}

void Engine::apply_composers(std::string_view name, TemplateMap &vars) const {
    for (const auto &[pattern, composer] : composers_) {
        if (pattern == "*" || pattern == name)
            composer(name, vars);
    }
}

void Engine::precompile(const std::filesystem::path &cache_dir) const {
    namespace fs = std::filesystem;
    if (!fs::exists(template_dir_))
        return;
    fs::create_directories(cache_dir);
    for (const auto &entry : fs::recursive_directory_iterator(template_dir_)) {
        if (!entry.is_regular_file() || entry.path().extension() != extension_)
            continue;
        // Load and cache the template source.
        auto rel = fs::relative(entry.path(), template_dir_);
        auto cache_file = cache_dir / rel;
        fs::create_directories(cache_file.parent_path());
        auto tmp = cache_file;
        tmp += ".tmp";
        std::ifstream in(entry.path());
        std::ofstream out(tmp, std::ios::trunc);
        out << in.rdbuf();
        fs::rename(tmp, cache_file);
    }
}

// ----- Expression evaluator --------------------------------------------------
// Supports:
//   $var              — truthy check
//   !$var             — negated truthy
//   $var == 'str'     — string equality
//   $var != 'str'     — string inequality
//   $var > N          — numeric greater-than
//   $var < N          — numeric less-than
//   $var >= N         — numeric >=
//   $var <= N         — numeric <=
//   empty($var)       — truthy if null/empty/zero/false
//   isset($var)       — truthy if not null
//   count($var)       — returns size of array (used as bool: > 0)

std::optional<TemplateData> Engine::lookup(std::string_view name, const TemplateMap &vars) {
    // Strip leading '$'
    if (!name.empty() && name[0] == '$')
        name.remove_prefix(1);
    // Support dot notation: "user.name"
    auto dot = name.find('.');
    if (dot == std::string_view::npos) {
        auto it = vars.find(name);
        if (it == vars.end())
            return std::nullopt;
        return it->second;
    }
    // Nested lookup
    auto key = name.substr(0, dot);
    auto it = vars.find(key);
    if (it == vars.end())
        return std::nullopt;
    if (!it->second.is_map())
        return std::nullopt;
    const auto &m = it->second.as_map();
    auto rest = name.substr(dot + 1);
    // Recurse: flatten into one-level for now.
    auto inner = m.find(rest);
    if (inner == m.end())
        return std::nullopt;
    return inner->second;
}

bool Engine::eval_expr(std::string_view expr_sv, const TemplateMap &vars) {
    std::string expr = trim(expr_sv);

    // empty($var)
    if (expr.starts_with("empty(") && expr.back() == ')') {
        auto inner = trim(expr.substr(6, expr.size() - 7));
        auto val = lookup(inner, vars);
        return !val.has_value() || !val->truthy();
    }
    // isset($var)
    if (expr.starts_with("isset(") && expr.back() == ')') {
        auto inner = trim(expr.substr(6, expr.size() - 7));
        auto val = lookup(inner, vars);
        return val.has_value() && !val->is_null();
    }
    // count($var) > 0 etc.: treat count() as expression returning length.
    // Not handled: too complex. Skip.

    // !$var
    if (expr.starts_with('!')) {
        return !eval_expr(expr.substr(1), vars);
    }

    // Look for comparison operators: ==, !=, >=, <=, >, <
    static const std::string_view ops[] = {"==", "!=", ">=", "<=", ">", "<"};
    for (std::string_view op : ops) {
        auto pos = expr.find(op);
        if (pos == std::string::npos)
            continue;
        // Make sure it's not inside a string literal (heuristic: skip if inside quotes).
        auto lhs = trim(expr.substr(0, pos));
        auto rhs = trim(expr.substr(pos + op.size()));

        auto lhs_val = lookup(lhs, vars);
        std::string lhs_str = lhs_val ? lhs_val->to_string() : "";

        // rhs: string literal ('...') or number
        std::string rhs_str;
        double rhs_num = 0.0, lhs_num = 0.0;
        bool is_num_cmp = false;
        if ((rhs.front() == '\'' && rhs.back() == '\'') ||
            (rhs.front() == '"' && rhs.back() == '"')) {
            rhs_str = std::string(rhs.substr(1, rhs.size() - 2));
        } else {
            // Numeric comparison
            is_num_cmp = true;
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
            std::from_chars(rhs.data(), rhs.data() + rhs.size(), rhs_num);
#else
            try { rhs_num = std::stod(std::string(rhs)); } catch (...) {}
#endif
            lhs_num = lhs_val ? std::stod(lhs_val->to_string().empty() ? "0" : lhs_val->to_string()) : 0.0;
        }

        if (op == "==") return is_num_cmp ? lhs_num == rhs_num : lhs_str == rhs_str;
        if (op == "!=") return is_num_cmp ? lhs_num != rhs_num : lhs_str != rhs_str;
        if (op == ">")  return lhs_num > rhs_num;
        if (op == "<")  return lhs_num < rhs_num;
        if (op == ">=") return lhs_num >= rhs_num;
        if (op == "<=") return lhs_num <= rhs_num;
    }

    // Simple truthy check: $var
    auto val = lookup(expr, vars);
    return val.has_value() && val->truthy();
}

// ----- Template compiler -----------------------------------------------------

static std::string_view consume_to(std::string_view &src, std::string_view delim) {
    auto pos = src.find(delim);
    if (pos == std::string_view::npos)
        return "";
    auto result = src.substr(0, pos);
    src.remove_prefix(pos + delim.size());
    return result;
}

static std::string unquote(std::string_view s) {
    s = std::string_view(s.data() + s.find_first_not_of(" \t\r\n"),
                         s.size() - s.find_first_not_of(" \t\r\n"));
    // Strip trailing whitespace
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
        s.remove_suffix(1);
    if (s.size() >= 2 &&
        ((s.front() == '\'' && s.back() == '\'') || (s.front() == '"' && s.back() == '"')))
        s = s.substr(1, s.size() - 2);
    return std::string(s);
}

std::string Engine::compile(std::string_view tmpl, const TemplateMap &vars,
                             std::map<std::string, std::string, std::less<>> &sections,
                             int depth) const {
    if (depth > 32)
        throw ViewError("Template recursion depth exceeded");

    std::string out;
    std::string extends_name; // set by @extends
    std::string current_section; // name of open @section
    std::string section_buf; // content being accumulated for current section

    // State for conditionals.
    // We use a stack: each entry is {branch_taken, in_true_branch}
    struct CondFrame { bool taken; bool active; };
    std::vector<CondFrame> cond_stack;

    // State for foreach loops.
    struct LoopFrame {
        std::string var_name;
        TemplateArray items;
        std::string_view body_start; // position after @foreach(...)\n in original
    };
    // For loop processing, we pre-collect the loop body.

    auto is_active = [&]() -> bool {
        if (!current_section.empty())
            return false; // capturing to section buffer
        for (const auto &frame : cond_stack)
            if (!frame.active)
                return false;
        return true;
    };

    auto emit = [&](const std::string &s) {
        if (!current_section.empty())
            section_buf += s;
        else if (is_active())
            out += s;
    };

    std::string_view src = tmpl;
    while (!src.empty()) {
        // Comment: {{-- ... --}}
        if (src.starts_with("{{--")) {
            src.remove_prefix(4);
            auto end = src.find("--}}");
            if (end == std::string_view::npos)
                throw ViewError("Unclosed template comment {{--");
            src.remove_prefix(end + 4);
            continue;
        }
        // Raw echo: {!! ... !!}
        if (src.starts_with("{!!")) {
            src.remove_prefix(3);
            auto expr = consume_to(src, "!!}");
            if (src.empty() && expr.empty())
                throw ViewError("Unclosed {!! expression");
            auto val = lookup(trim(expr), vars);
            emit(val ? val->to_string() : "");
            continue;
        }
        // Escaped echo: {{ ... }}
        if (src.starts_with("{{")) {
            src.remove_prefix(2);
            auto expr = consume_to(src, "}}");
            if (src.empty() && expr.empty())
                throw ViewError("Unclosed {{ expression");
            auto val = lookup(trim(expr), vars);
            emit(html_escape(val ? val->to_string() : ""));
            continue;
        }
        // Directives: @name(args) or @name
        if (src.starts_with('@') && src.size() > 1 && std::isalpha(static_cast<unsigned char>(src[1]))) {
            src.remove_prefix(1); // consume '@'
            // Read directive name
            std::size_t name_end = 0;
            while (name_end < src.size() && (std::isalnum(static_cast<unsigned char>(src[name_end])) || src[name_end] == ':'))
                ++name_end;
            std::string dir_name(src.substr(0, name_end));
            src.remove_prefix(name_end);

            // Read optional (args) — balanced parentheses
            std::string args;
            if (!src.empty() && src[0] == '(') {
                src.remove_prefix(1); // consume '('
                int depth_par = 1;
                while (!src.empty() && depth_par > 0) {
                    if (src[0] == '(') ++depth_par;
                    else if (src[0] == ')') { if (--depth_par == 0) break; }
                    args += src[0];
                    src.remove_prefix(1);
                }
                if (!src.empty()) src.remove_prefix(1); // consume closing ')'
            }
            // Skip optional trailing newline
            if (!src.empty() && src[0] == '\n') src.remove_prefix(1);

            // Dispatch directive
            if (dir_name == "extends") {
                if (!extends_name.empty())
                    throw ViewError("@extends may only appear once per template");
                extends_name = unquote(args);
            } else if (dir_name == "section") {
                if (!current_section.empty())
                    throw ViewError("Nested @section is not supported");
                current_section = unquote(args);
                section_buf.clear();
            } else if (dir_name == "endsection" || dir_name == "stop" || dir_name == "show") {
                if (current_section.empty())
                    throw ViewError("@endsection without @section");
                sections[current_section] = section_buf;
                current_section.clear();
                section_buf.clear();
            } else if (dir_name == "yield") {
                // @yield('name') or @yield('name','default')
                auto comma = args.find(',');
                std::string sec_name = unquote(comma == std::string::npos
                                                ? args
                                                : std::string_view(args).substr(0, comma));
                std::string default_val;
                if (comma != std::string::npos)
                    default_val = unquote(std::string_view(args).substr(comma + 1));
                auto it = sections.find(sec_name);
                emit(it != sections.end() ? it->second : default_val);
            } else if (dir_name == "stack") {
                // @stack('name') — output accumulated push/prepend content
                std::string stack_key = "__stack__" + unquote(args);
                auto it = sections.find(stack_key);
                if (is_active() && it != sections.end()) emit(it->second);
            } else if (dir_name == "push") {
                // @push('name') ... @endpush — append to stack
                if (!current_section.empty())
                    throw ViewError("Nested @push is not supported");
                current_section = "__stack__" + unquote(args);
                section_buf.clear();
            } else if (dir_name == "endpush") {
                if (current_section.empty() || !current_section.starts_with("__stack__"))
                    throw ViewError("@endpush without @push");
                sections[current_section] += section_buf;
                current_section.clear();
                section_buf.clear();
            } else if (dir_name == "prepend") {
                // @prepend('name') ... @endprepend — prepend to stack
                if (!current_section.empty())
                    throw ViewError("Nested @prepend is not supported");
                current_section = "__prepend__" + unquote(args);
                section_buf.clear();
            } else if (dir_name == "endprepend") {
                if (current_section.empty() || !current_section.starts_with("__prepend__"))
                    throw ViewError("@endprepend without @prepend");
                // The actual stack key uses __stack__ prefix
                std::string stack_key = "__stack__" + current_section.substr(11);
                sections[stack_key] = section_buf + sections[stack_key];
                current_section.clear();
                section_buf.clear();
            } else if (dir_name == "include") {
                if (is_active()) {
                    // Parse name and optional data
                    auto comma = args.find(',');
                    std::string inc_name = unquote(comma == std::string::npos
                                                    ? args
                                                    : std::string_view(args).substr(0, comma));
                    auto sub_tmpl = load_template(inc_name);
                    // Merge vars; child sections go into same sections map.
                    std::map<std::string, std::string, std::less<>> child_sections;
                    emit(compile(sub_tmpl, vars, child_sections, depth + 1));
                }
            } else if (dir_name == "component") {
                // @component('name') ... @slot('x')..@endslot ... @endcomponent
                // 1. Find matching @endcomponent, tracking nesting.
                auto body_start = src;
                int nest = 1;
                std::string_view cur = src;
                while (!cur.empty() && nest > 0) {
                    auto cp = cur.find("@component");
                    auto ep = cur.find("@endcomponent");
                    if (ep == std::string_view::npos)
                        throw ViewError("@component without @endcomponent");
                    if (cp != std::string_view::npos && cp < ep) {
                        cur.remove_prefix(cp + 10); ++nest;
                    } else {
                        cur.remove_prefix(ep + 13); --nest;
                    }
                }
                std::string_view body = body_start.substr(
                    0, body_start.size() - cur.size() -
                       std::string_view("@endcomponent").size());
                src = cur;
                if (!src.empty() && src[0] == '\n') src.remove_prefix(1);

                if (is_active()) {
                    // 2. Parse component name (first arg before optional comma).
                    auto comma_pos = args.find(',');
                    std::string comp_name = unquote(comma_pos == std::string::npos
                        ? args : std::string_view(args).substr(0, comma_pos));
                    // 3. Extract named @slot blocks; remainder is $slot.
                    TemplateMap slot_vars;
                    std::string default_slot;
                    std::string_view bv = body;
                    while (!bv.empty()) {
                        auto sp = bv.find("@slot(");
                        if (sp == std::string_view::npos) {
                            default_slot += bv;
                            break;
                        }
                        default_slot += bv.substr(0, sp);
                        bv.remove_prefix(sp + 6); // skip "@slot("
                        // Read slot name
                        std::string sname;
                        while (!bv.empty() && bv[0] != ')') { sname += bv[0]; bv.remove_prefix(1); }
                        if (!bv.empty()) bv.remove_prefix(1); // skip ')'
                        if (!bv.empty() && bv[0] == '\n') bv.remove_prefix(1);
                        sname = unquote(sname);
                        // Collect until @endslot
                        auto eslot_pos = bv.find("@endslot");
                        if (eslot_pos == std::string_view::npos)
                            throw ViewError("@slot without @endslot");
                        std::string slot_content{bv.substr(0, eslot_pos)};
                        bv.remove_prefix(eslot_pos + 8);
                        if (!bv.empty() && bv[0] == '\n') bv.remove_prefix(1);
                        // Pre-render the slot content in current context.
                        std::map<std::string, std::string, std::less<>> sc2;
                        slot_vars[sname] = TemplateData{compile(slot_content, vars, sc2, depth + 1)};
                    }
                    // Pre-render the default slot content.
                    std::map<std::string, std::string, std::less<>> sc3;
                    slot_vars["slot"] = TemplateData{compile(default_slot, vars, sc3, depth + 1)};
                    // 4. Render the component template.
                    TemplateMap comp_vars = vars;
                    for (auto &[k, v] : slot_vars) comp_vars[k] = std::move(v);
                    auto comp_tmpl = load_template(comp_name);
                    std::map<std::string, std::string, std::less<>> comp_secs;
                    emit(compile(comp_tmpl, comp_vars, comp_secs, depth + 1));
                }
                continue;
            } else if (dir_name == "endcomponent" || dir_name == "slot" || dir_name == "endslot") {
                // Consumed by @component handler; unmatched occurrences are errors.
                if (dir_name == "endcomponent")
                    throw ViewError("@endcomponent without @component");
                if (dir_name == "slot")
                    throw ViewError("@slot outside @component");
                // @endslot outside @slot is silently ignored (may appear in body parsing).
                continue;
            } else if (dir_name == "if") {
                bool cond = eval_expr(args, vars);
                cond_stack.push_back({cond, cond});
            } else if (dir_name == "elseif") {
                if (cond_stack.empty())
                    throw ViewError("@elseif without @if");
                auto &top = cond_stack.back();
                if (top.taken) {
                    top.active = false; // already took a branch
                } else {
                    bool cond = eval_expr(args, vars);
                    top.taken = cond;
                    top.active = cond;
                }
            } else if (dir_name == "else") {
                if (cond_stack.empty())
                    throw ViewError("@else without @if");
                auto &top = cond_stack.back();
                top.active = !top.taken;
            } else if (dir_name == "endif") {
                if (cond_stack.empty())
                    throw ViewError("@endif without @if");
                cond_stack.pop_back();
            } else if (dir_name == "foreach") {
                // @foreach($items as $item) or @foreach($items as $key => $item)
                // Parse: "expr as var" — scan for " as "
                auto as_pos = args.find(" as ");
                if (as_pos == std::string::npos)
                    throw ViewError("@foreach syntax: @foreach($items as $item)");
                std::string arr_expr = trim(args.substr(0, as_pos));
                std::string item_expr = trim(args.substr(as_pos + 4));
                // Strip $
                if (!arr_expr.empty() && arr_expr[0] == '$')
                    arr_expr.erase(0, 1);
                if (!item_expr.empty() && item_expr[0] == '$')
                    item_expr.erase(0, 1);

                // Collect the loop body up to @endforeach.
                // Count nesting level.
                auto body_start = src;
                int nest = 1;
                std::string_view cur = src;
                while (!cur.empty() && nest > 0) {
                    // Find next @foreach or @endforeach
                    auto fe_pos = cur.find("@foreach");
                    auto efe_pos = cur.find("@endforeach");
                    if (efe_pos == std::string_view::npos)
                        throw ViewError("@foreach without @endforeach");
                    if (fe_pos != std::string_view::npos && fe_pos < efe_pos) {
                        cur.remove_prefix(fe_pos + 8);
                        ++nest;
                    } else {
                        cur.remove_prefix(efe_pos + 11);
                        --nest;
                    }
                }
                // body is from body_start to position just before the matched @endforeach
                std::string_view body = body_start.substr(0, body_start.size() - cur.size() -
                                                           std::string_view("@endforeach").size());
                // Advance src past @endforeach\n
                src = cur;
                if (!src.empty() && src[0] == '\n')
                    src.remove_prefix(1);

                if (is_active()) {
                    auto arr_val = lookup(arr_expr, vars);
                    if (arr_val && arr_val->is_array()) {
                        const auto &arr = arr_val->as_array();
                        const int64_t count = static_cast<int64_t>(arr.size());
                        int64_t idx = 0;
                        for (const auto &item : arr) {
                            TemplateMap child_vars = vars;
                            child_vars[item_expr] = item;
                            // $loop metadata map
                            TemplateMap loop_map;
                            loop_map["index"]     = idx;
                            loop_map["iteration"] = idx + 1;
                            loop_map["count"]     = count;
                            loop_map["first"]     = (idx == 0);
                            loop_map["last"]      = (idx == count - 1);
                            loop_map["remaining"] = count - idx - 1;
                            loop_map["odd"]       = ((idx % 2) == 0);
                            loop_map["even"]      = ((idx % 2) != 0);
                            child_vars["loop"] = TemplateData(std::move(loop_map));
                            std::map<std::string, std::string, std::less<>> child_sections;
                            emit(compile(body, child_vars, child_sections, depth + 1));
                            ++idx;
                        }
                    }
                    // If not array or not found: skip loop body silently.
                }
                continue; // already consumed @endforeach via nesting logic
            } else if (dir_name == "endforeach") {
                // Should be consumed by foreach; if we reach here, it's unmatched.
                throw ViewError("@endforeach without @foreach");
            } else if (dir_name == "forelse") {
                // @forelse($items as $item) ... @empty ... @endforelse
                // Split the scan: collect body up to @empty OR @endforelse (nest-aware).
                auto as_pos = args.find(" as ");
                if (as_pos == std::string_view::npos)
                    throw ViewError("@forelse syntax: @forelse($items as $item)");
                std::string arr_expr = trim(args.substr(0, as_pos));
                std::string item_expr = trim(args.substr(as_pos + 4));
                if (!arr_expr.empty() && arr_expr[0] == '$') arr_expr.erase(0, 1);
                if (!item_expr.empty() && item_expr[0] == '$') item_expr.erase(0, 1);

                // Walk forward tracking nesting to find the @empty and @endforelse
                // at depth 1 (top-level for this @forelse).
                std::string_view cur = src;
                std::string_view loop_body, empty_body;
                int nest = 1;
                std::string_view scan = cur;
                bool found_empty = false;
                while (!scan.empty() && nest > 0) {
                    auto fre_pos  = scan.find("@forelse");
                    auto efre_pos = scan.find("@endforelse");
                    auto emp_pos  = (nest == 1) ? scan.find("@empty") : std::string_view::npos;

                    // Find earliest relevant marker
                    std::size_t earliest = efre_pos;
                    if (fre_pos != std::string_view::npos && fre_pos < earliest)
                        earliest = fre_pos;
                    if (emp_pos != std::string_view::npos && emp_pos < earliest)
                        earliest = emp_pos;
                    if (earliest == std::string_view::npos)
                        throw ViewError("@forelse without @endforelse");

                    if (earliest == fre_pos) {
                        scan.remove_prefix(fre_pos + 8); ++nest;
                    } else if (emp_pos != std::string_view::npos && earliest == emp_pos && nest == 1) {
                        // Found top-level @empty
                        loop_body = cur.substr(0, cur.size() - scan.size() + emp_pos);
                        found_empty = true;
                        // Now scan past @empty to find @endforelse
                        scan.remove_prefix(emp_pos + 6);
                        if (!scan.empty() && scan[0] == '\n') scan.remove_prefix(1);
                        // Find @endforelse (nest still 1)
                        auto efre2 = scan.find("@endforelse");
                        if (efre2 == std::string_view::npos)
                            throw ViewError("@forelse: @empty without @endforelse");
                        empty_body = scan.substr(0, efre2);
                        scan.remove_prefix(efre2 + 11);
                        nest = 0;
                    } else {
                        // @endforelse at current nest
                        if (nest == 1 && !found_empty) {
                            loop_body = cur.substr(0, cur.size() - scan.size() + efre_pos);
                        }
                        scan.remove_prefix(efre_pos + 11);
                        --nest;
                    }
                }
                src = scan;
                if (!src.empty() && src[0] == '\n') src.remove_prefix(1);

                if (is_active()) {
                    auto arr_val = lookup(arr_expr, vars);
                    bool has_items = arr_val && arr_val->is_array() && !arr_val->as_array().empty();
                    if (has_items) {
                        const auto &arr = arr_val->as_array();
                        const int64_t count = static_cast<int64_t>(arr.size());
                        int64_t idx = 0;
                        for (const auto &item : arr) {
                            TemplateMap child_vars = vars;
                            child_vars[item_expr] = item;
                            TemplateMap loop_map;
                            loop_map["index"]     = idx;
                            loop_map["iteration"] = idx + 1;
                            loop_map["count"]     = count;
                            loop_map["first"]     = (idx == 0);
                            loop_map["last"]      = (idx == count - 1);
                            loop_map["remaining"] = count - idx - 1;
                            loop_map["odd"]       = ((idx % 2) == 0);
                            loop_map["even"]      = ((idx % 2) != 0);
                            child_vars["loop"] = TemplateData(std::move(loop_map));
                            std::map<std::string, std::string, std::less<>> cs;
                            emit(compile(loop_body, child_vars, cs, depth + 1));
                            ++idx;
                        }
                    } else if (found_empty) {
                        std::map<std::string, std::string, std::less<>> cs;
                        emit(compile(empty_body, vars, cs, depth + 1));
                    }
                }
                continue;
            } else if (dir_name == "empty" || dir_name == "endforelse") {
                // Should be consumed by @forelse; if we reach here, it's unmatched.
                throw ViewError("@" + std::string(dir_name) + " without @forelse");
            } else if (dir_name == "unless") {
                // @unless(expr) — inverse @if
                bool val = is_active() && !eval_expr(args, vars);
                cond_stack.push_back({val, val});
            } else if (dir_name == "endunless") {
                if (cond_stack.empty())
                    throw ViewError("@endunless without @unless");
                cond_stack.pop_back();
            } else if (dir_name == "auth") {
                // @auth — render when user is authenticated
                bool ok = is_active() && auth_check_ && auth_check_();
                cond_stack.push_back({ok, ok});
            } else if (dir_name == "endauth") {
                if (cond_stack.empty())
                    throw ViewError("@endauth without @auth");
                cond_stack.pop_back();
            } else if (dir_name == "guest") {
                // @guest — render when user is NOT authenticated
                bool ok = is_active() && (!auth_check_ || !auth_check_());
                cond_stack.push_back({ok, ok});
            } else if (dir_name == "endguest") {
                if (cond_stack.empty())
                    throw ViewError("@endguest without @guest");
                cond_stack.pop_back();
            } else if (dir_name == "can") {
                // @can('ability') — render when user can perform ability
                std::string ability = unquote(args);
                bool ok = is_active() && can_check_ && can_check_(ability);
                cond_stack.push_back({ok, ok});
            } else if (dir_name == "endcan") {
                if (cond_stack.empty())
                    throw ViewError("@endcan without @can");
                cond_stack.pop_back();
            } else if (dir_name == "cannot") {
                // @cannot('ability') — render when user cannot perform ability
                std::string ability = unquote(args);
                bool ok = is_active() && (!can_check_ || !can_check_(ability));
                cond_stack.push_back({ok, ok});
            } else if (dir_name == "endcannot") {
                if (cond_stack.empty())
                    throw ViewError("@endcannot without @cannot");
                cond_stack.pop_back();
            } else if (dir_name == "env") {
                // @env('name') — render when APP_ENV matches
                std::string env_name = unquote(args);
                const char *app_env = std::getenv("APP_ENV");
                std::string current_env = app_env ? std::string(app_env) : "production";
                bool ok = is_active() && (current_env == env_name);
                cond_stack.push_back({ok, ok});
            } else if (dir_name == "endenv") {
                if (cond_stack.empty())
                    throw ViewError("@endenv without @env");
                cond_stack.pop_back();
            } else if (dir_name == "production") {
                // @production — render when APP_ENV == "production"
                const char *app_env = std::getenv("APP_ENV");
                std::string current_env = app_env ? std::string(app_env) : "production";
                bool ok = is_active() && (current_env == "production");
                cond_stack.push_back({ok, ok});
            } else if (dir_name == "endproduction") {
                if (cond_stack.empty())
                    throw ViewError("@endproduction without @production");
                cond_stack.pop_back();
            } else if (dir_name == "once") {
                // @once — collect body up to @endonce, render only the first time
                // Find matching @endonce
                std::size_t once_end = src.find("@endonce");
                if (once_end == std::string_view::npos)
                    throw ViewError("@once without @endonce");
                std::string once_body(src.substr(0, once_end));
                src.remove_prefix(once_end + 8); // skip @endonce
                if (!src.empty() && src[0] == '\n') src.remove_prefix(1);
                if (is_active() && once_rendered_.insert(once_body).second) {
                    // First time — render it
                    std::string once_out = compile(once_body, vars, sections, depth + 1);
                    emit(once_out);
                }
                continue;
            } else if (dir_name == "endonce") {
                // consumed by @once handler; unmatched is a no-op
            } else if (dir_name == "hasSection") {
                // @hasSection('name') — render when section is defined
                std::string sec_name = unquote(args);
                bool has = sections.count(sec_name) > 0;
                bool ok = is_active() && has;
                cond_stack.push_back({ok, ok});
            } else if (dir_name == "sectionMissing") {
                // @sectionMissing('name') — render when section is NOT defined
                std::string sec_name = unquote(args);
                bool missing = sections.count(sec_name) == 0;
                bool ok = is_active() && missing;
                cond_stack.push_back({ok, ok});
            } else if (dir_name == "switch") {
                // @switch($expr) @case(v1) ... @break @case(v2) ... @default ... @endswitch
                // Strip $
                std::string sw_expr = trim(args);
                if (!sw_expr.empty() && sw_expr[0] == '$') sw_expr.erase(0, 1);

                // Collect the entire switch body up to matching @endswitch
                std::string_view sw_body;
                {
                    std::string_view scan = src;
                    int nest = 1;
                    while (!scan.empty() && nest > 0) {
                        auto sw_pos  = scan.find("@switch");
                        auto esw_pos = scan.find("@endswitch");
                        if (esw_pos == std::string_view::npos)
                            throw ViewError("@switch without @endswitch");
                        if (sw_pos != std::string_view::npos && sw_pos < esw_pos) {
                            scan.remove_prefix(sw_pos + 7); ++nest;
                        } else {
                            if (nest == 1)
                                sw_body = src.substr(0, src.size() - scan.size() + esw_pos);
                            scan.remove_prefix(esw_pos + 10); --nest;
                        }
                    }
                    src = scan;
                    if (!src.empty() && src[0] == '\n') src.remove_prefix(1);
                }

                if (is_active()) {
                    // Evaluate the switch expression to a string for comparison
                    std::string sw_val;
                    auto sv = lookup(sw_expr, vars);
                    if (sv) sw_val = sv->to_string();

                    // Parse cases: split on @case(...) and @default
                    // Walk the body scanning for @case / @default / @break / @endswitch
                    std::string_view body = sw_body;
                    bool matched = false;
                    bool in_case = false;
                    std::string case_buf;

                    while (!body.empty()) {
                        auto at = body.find('@');
                        if (at == std::string_view::npos) {
                            if (in_case || matched) case_buf += body;
                            break;
                        }
                        if (in_case || matched) case_buf += body.substr(0, at);
                        body.remove_prefix(at + 1);
                        // Read directive name
                        std::size_t dend = 0;
                        while (dend < body.size() && std::isalpha(static_cast<unsigned char>(body[dend])))
                            ++dend;
                        std::string_view dname = body.substr(0, dend);
                        body.remove_prefix(dend);
                        if (dname == "case") {
                            // Extract argument
                            std::string case_arg;
                            if (!body.empty() && body[0] == '(') {
                                body.remove_prefix(1);
                                auto rp = body.find(')');
                                if (rp != std::string_view::npos) {
                                    case_arg = trim(body.substr(0, rp));
                                    body.remove_prefix(rp + 1);
                                }
                            }
                            // Strip surrounding quotes for string literals
                            if (case_arg.size() >= 2 &&
                                ((case_arg.front() == '\'' && case_arg.back() == '\'') ||
                                 (case_arg.front() == '"' && case_arg.back() == '"')))
                                case_arg = case_arg.substr(1, case_arg.size() - 2);
                            if (!body.empty() && body[0] == '\n') body.remove_prefix(1);
                            if (!matched && case_arg == sw_val) {
                                matched = true;
                                in_case = true;
                                case_buf.clear();
                            } else {
                                // Flush current case_buf if we were in a case that matched
                                if (in_case && matched) {
                                    // Multiple cases before @break — keep accumulating
                                }
                                in_case = false;
                            }
                        } else if (dname == "default") {
                            if (!body.empty() && body[0] == '\n') body.remove_prefix(1);
                            if (!matched) {
                                matched = true;
                                in_case = true;
                                case_buf.clear();
                            }
                        } else if (dname == "break") {
                            if (!body.empty() && body[0] == '\n') body.remove_prefix(1);
                            if (matched && in_case) {
                                // Render the accumulated case body and stop
                                std::map<std::string, std::string, std::less<>> cs;
                                emit(compile(case_buf, vars, cs, depth + 1));
                                matched = false; // prevent double emit after break
                                in_case = false;
                                break;
                            }
                            in_case = false;
                        } else if (dname == "endswitch") {
                            break;
                        }
                        // Other directives within case body: re-emit the @
                        else {
                            if (in_case || matched) {
                                case_buf += '@';
                                case_buf += dname;
                            }
                        }
                    }
                    // Render any remaining matched case body (no @break before @endswitch)
                    if (matched && !case_buf.empty()) {
                        std::map<std::string, std::string, std::less<>> cs;
                        emit(compile(case_buf, vars, cs, depth + 1));
                    }
                }
                continue;
            } else if (dir_name == "case" || dir_name == "default" ||
                       dir_name == "break" || dir_name == "endswitch") {
                throw ViewError("@" + std::string(dir_name) + " without @switch");
            } else if (dir_name == "json") {
                // @json($var) or @json($var, flags) — JSON-encode a variable
                if (is_active()) {
                    std::string var_name = trim(args);
                    // Strip optional second argument (flags) — not supported, ignore
                    auto comma = var_name.find(',');
                    if (comma != std::string::npos) var_name = trim(var_name.substr(0, comma));
                    if (!var_name.empty() && var_name[0] == '$') var_name.erase(0, 1);
                    auto val = lookup(var_name, vars);
                    if (val) {
                        // Serialize to JSON using simple recursive approach
                        std::function<std::string(const TemplateData &)> to_json;
                        to_json = [&to_json](const TemplateData &d) -> std::string {
                            if (d.is_null())   return "null";
                            if (d.is_bool())   return std::get<bool>(d.value) ? "true" : "false";
                            if (d.is_int())    return std::to_string(std::get<int64_t>(d.value));
                            if (d.is_double()) return std::to_string(std::get<double>(d.value));
                            if (d.is_string()) {
                                std::string s = "\"";
                                for (unsigned char c : std::get<std::string>(d.value)) {
                                    if (c == '"') s += "\\\"";
                                    else if (c == '\\') s += "\\\\";
                                    else if (c == '\n') s += "\\n";
                                    else if (c == '\r') s += "\\r";
                                    else if (c == '\t') s += "\\t";
                                    else s += static_cast<char>(c);
                                }
                                return s + "\"";
                            }
                            if (d.is_array()) {
                                std::string s = "[";
                                bool first = true;
                                for (const auto &item : d.as_array()) {
                                    if (!first) s += ",";
                                    s += to_json(item);
                                    first = false;
                                }
                                return s + "]";
                            }
                            if (d.is_map()) {
                                std::string s = "{";
                                bool first = true;
                                for (const auto &[k, v] : d.as_map()) {
                                    if (!first) s += ",";
                                    s += "\"" + k + "\":" + to_json(v);
                                    first = false;
                                }
                                return s + "}";
                            }
                            return "null";
                        };
                        emit(to_json(*val));
                    } else {
                        emit("null");
                    }
                }
            } else if (dir_name == "verbatim") {
                // @verbatim ... @endverbatim — emit raw (no Blade processing)
                auto ev_pos = src.find("@endverbatim");
                if (ev_pos == std::string_view::npos)
                    throw ViewError("@verbatim without @endverbatim");
                if (is_active()) emit(std::string(src.substr(0, ev_pos)));
                src.remove_prefix(ev_pos + 12);
                if (!src.empty() && src[0] == '\n') src.remove_prefix(1);
            } else if (dir_name == "endverbatim") {
                throw ViewError("@endverbatim without @verbatim");
            } else if (dir_name == "error") {
                // @error('field') ... @enderror
                // Shows block when $errors map has the named field.
                // Inside the block, $message holds the first error string.
                std::string field = trim(args);
                // Strip surrounding quotes
                if (field.size() >= 2 &&
                    ((field.front() == '\'' && field.back() == '\'') ||
                     (field.front() == '"'  && field.back() == '"')))
                    field = field.substr(1, field.size() - 2);

                // Collect the @error body up to @enderror
                auto ee_pos = src.find("@enderror");
                if (ee_pos == std::string_view::npos)
                    throw ViewError("@error without @enderror");
                std::string_view err_body = src.substr(0, ee_pos);
                src.remove_prefix(ee_pos + 9);
                if (!src.empty() && src[0] == '\n') src.remove_prefix(1);

                if (is_active()) {
                    // Check $errors variable for the field
                    auto errors_val = lookup("errors", vars);
                    std::string first_msg;
                    if (errors_val && errors_val->is_map()) {
                        const auto &em = errors_val->as_map();
                        auto it = em.find(field);
                        if (it != em.end()) {
                            if (it->second.is_array() && !it->second.as_array().empty())
                                first_msg = it->second.as_array().front().to_string();
                            else if (it->second.is_string())
                                first_msg = it->second.to_string();
                        }
                    }
                    if (!first_msg.empty()) {
                        TemplateMap child_vars = vars;
                        child_vars["message"] = first_msg;
                        std::map<std::string, std::string, std::less<>> cs;
                        emit(compile(err_body, child_vars, cs, depth + 1));
                    }
                }
                continue;
            } else if (dir_name == "enderror") {
                throw ViewError("@enderror without @error");
            } else if (dir_name == "checked") {
                // @checked(expr) → emits ' checked' when truthy
                if (is_active() && eval_expr(args, vars)) emit(" checked");
            } else if (dir_name == "selected") {
                // @selected(expr) → emits ' selected' when truthy
                if (is_active() && eval_expr(args, vars)) emit(" selected");
            } else if (dir_name == "disabled") {
                // @disabled(expr) → emits ' disabled' when truthy
                if (is_active() && eval_expr(args, vars)) emit(" disabled");
            } else if (dir_name == "readonly") {
                // @readonly(expr) → emits ' readonly' when truthy
                if (is_active() && eval_expr(args, vars)) emit(" readonly");
            } else if (dir_name == "required") {
                // @required(expr) → emits ' required' when truthy
                if (is_active() && eval_expr(args, vars)) emit(" required");
            } else if (dir_name == "class") {
                // @class(['a' => cond, 'b']) — simplified: emits class="..." with truthy keys
                // For now emit the args verbatim as a class attribute (simplified).
                if (is_active()) {
                    // args is typically an array literal; just emit as-is stripped of outer brackets
                    std::string ca = trim(args);
                    if (!ca.empty() && ca.front() == '[') ca = ca.substr(1);
                    if (!ca.empty() && ca.back() == ']') ca.pop_back();
                    // Find quoted string keys; emit them (skip conditional entries for now)
                    std::string classes;
                    std::size_t pos2 = 0;
                    while (pos2 < ca.size()) {
                        char q = 0;
                        if (ca[pos2] == '\'' || ca[pos2] == '"') q = ca[pos2++];
                        else { ++pos2; continue; }
                        std::size_t end2 = ca.find(q, pos2);
                        if (end2 == std::string::npos) break;
                        std::string cls = ca.substr(pos2, end2 - pos2);
                        pos2 = end2 + 1;
                        // Check if followed by =>  expr (conditional)
                        std::size_t arrow = ca.find("=>", pos2);
                        std::size_t comma = ca.find(',', pos2);
                        if (arrow != std::string::npos && (comma == std::string::npos || arrow < comma)) {
                            // Conditional: "cls" => expr
                            pos2 = arrow + 2;
                            std::size_t vend = (comma != std::string::npos) ? comma : ca.size();
                            std::string cond_expr = trim(ca.substr(pos2, vend - pos2));
                            pos2 = vend;
                            if (eval_expr(cond_expr, vars)) {
                                if (!classes.empty()) classes += ' ';
                                classes += cls;
                            }
                        } else {
                            // Unconditional class
                            if (!classes.empty()) classes += ' ';
                            classes += cls;
                        }
                    }
                    if (!classes.empty()) emit(" class=\"" + classes + "\"");
                }
            }
            // Unknown directives are silently skipped (forward compatibility).
            continue;
        }

        // Literal character
        if (!current_section.empty())
            section_buf += src[0];
        else if (is_active())
            out += src[0];
        src.remove_prefix(1);
    }

    // Handle @extends: render the layout with collected sections.
    if (!extends_name.empty()) {
        auto layout_tmpl = load_template(extends_name);
        TemplateMap layout_vars = vars;
        return compile(layout_tmpl, layout_vars, sections, depth + 1);
    }

    return out;
}

// ----- Public API ------------------------------------------------------------

std::string Engine::render_string(std::string_view tmpl, const TemplateMap &vars) const {
    // Merge shared data first; caller vars override shared.
    TemplateMap merged = shared_;
    for (const auto &[k, v] : vars)
        merged[k] = v;
    std::map<std::string, std::string, std::less<>> sections;
    return compile(tmpl, merged, sections);
}

std::string Engine::render(std::string_view name, const TemplateMap &vars) const {
    // 1. Start with shared data, then merge caller vars (caller wins).
    TemplateMap merged = shared_;
    for (const auto &[k, v] : vars)
        merged[k] = v;
    // 2. Apply view composers.
    apply_composers(name, merged);
    // 3. Compile and render.
    std::map<std::string, std::string, std::less<>> sections;
    return compile(load_template(name), merged, sections);
}

} // namespace caramel::view
