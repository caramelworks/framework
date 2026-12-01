#pragma once
// caramel/view.hpp — Blade-like template engine with safe HTML escaping.
//
// Supported syntax:
//   {{ $var }}            HTML-escaped variable output
//   {!! $var !!}          Unescaped (raw) variable output
//   {{-- comment --}}     Template comment (stripped from output)
//   @if(expr)             Conditional block
//   @elseif(expr)         Else-if branch
//   @else                 Else branch
//   @endif                End conditional
//   @foreach($arr as $v)  Loop over array
//   @endforeach           End loop
//   @include('name')      Include another template
//   @extends('name')      Inherit layout (must be first directive)
//   @section('name')      Define named section content
//   @endsection           End section
//   @yield('name')        Output section content (used in layouts)
//   @yield('name','default') Output section or default
//
// Template data model: nested string/bool/number/array/map values.
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace caramel::view {

class ViewError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

// ----- TemplateData ----------------------------------------------------------

struct TemplateData;
using TemplateArray = std::vector<TemplateData>;
using TemplateMap = std::map<std::string, TemplateData, std::less<>>;

struct TemplateData {
    std::variant<std::nullptr_t, bool, int64_t, double, std::string, TemplateArray, TemplateMap>
        value{nullptr};

    TemplateData() = default;
    TemplateData(std::nullptr_t) : value(nullptr) {}
    TemplateData(bool v) : value(v) {}
    TemplateData(int v) : value(static_cast<int64_t>(v)) {}
    TemplateData(int64_t v) : value(v) {}
    TemplateData(double v) : value(v) {}
    TemplateData(std::string v) : value(std::move(v)) {}
    TemplateData(const char *v) : value(std::string(v)) {}
    TemplateData(TemplateArray v) : value(std::move(v)) {}
    TemplateData(TemplateMap v) : value(std::move(v)) {}

    bool is_null() const { return std::holds_alternative<std::nullptr_t>(value); }
    bool is_bool() const { return std::holds_alternative<bool>(value); }
    bool is_int() const { return std::holds_alternative<int64_t>(value); }
    bool is_double() const { return std::holds_alternative<double>(value); }
    bool is_string() const { return std::holds_alternative<std::string>(value); }
    bool is_array() const { return std::holds_alternative<TemplateArray>(value); }
    bool is_map() const { return std::holds_alternative<TemplateMap>(value); }

    // Truthiness: false for null, false, 0, 0.0, "", empty array/map.
    bool truthy() const {
        return std::visit([](const auto &v) -> bool {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, std::nullptr_t>) return false;
            else if constexpr (std::is_same_v<T, bool>) return v;
            else if constexpr (std::is_same_v<T, int64_t>) return v != 0;
            else if constexpr (std::is_same_v<T, double>) return v != 0.0;
            else if constexpr (std::is_same_v<T, std::string>) return !v.empty();
            else return !v.empty(); // array / map
        }, value);
    }

    std::string to_string() const {
        return std::visit([](const auto &v) -> std::string {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, std::nullptr_t>) return "";
            else if constexpr (std::is_same_v<T, bool>) return v ? "true" : "false";
            else if constexpr (std::is_same_v<T, int64_t>) return std::to_string(v);
            else if constexpr (std::is_same_v<T, double>) return std::to_string(v);
            else if constexpr (std::is_same_v<T, std::string>) return v;
            else return "[array]";
        }, value);
    }

    const TemplateArray &as_array() const {
        if (!is_array())
            throw ViewError("TemplateData is not an array");
        return std::get<TemplateArray>(value);
    }
    const TemplateMap &as_map() const {
        if (!is_map())
            throw ViewError("TemplateData is not a map");
        return std::get<TemplateMap>(value);
    }
};

// Convenience builder.
inline TemplateMap data(std::initializer_list<std::pair<std::string, TemplateData>> items) {
    TemplateMap m;
    for (auto &[k, v] : items)
        m[k] = std::move(v);
    return m;
}

// ----- Engine ----------------------------------------------------------------

class Engine {
  public:
    explicit Engine(std::filesystem::path template_dir = "resources/views")
        : template_dir_(std::move(template_dir)) {}

    // Render a named template (e.g. "home" → resources/views/home.blade.html).
    std::string render(std::string_view name, const TemplateMap &vars = {}) const;

    // Render a raw template string (no file I/O).
    std::string render_string(std::string_view tmpl, const TemplateMap &vars = {}) const;

    // Set the file extension (default: ".blade.html").
    void set_extension(std::string ext) { extension_ = std::move(ext); }
    const std::filesystem::path &template_dir() const { return template_dir_; }

  private:
    std::filesystem::path template_dir_;
    std::string extension_ = ".blade.html";

    std::string load_template(std::string_view name) const;
    std::string compile(std::string_view tmpl, const TemplateMap &vars,
                        std::map<std::string, std::string, std::less<>> &sections,
                        int depth = 0) const;
    static std::string html_escape(const std::string &s);
    static std::string trim(std::string_view s);
    static bool eval_expr(std::string_view expr, const TemplateMap &vars);
    static std::optional<TemplateData> lookup(std::string_view name, const TemplateMap &vars);
};

// ----- View static facade ----------------------------------------------------

class View {
  public:
    // Set the shared engine (must be set before render()).
    static void set_engine(Engine *engine) { engine_ = engine; }
    static Engine *engine() { return engine_; }

    static std::string make(std::string_view name, const TemplateMap &vars = {}) {
        if (!engine_)
            throw ViewError("No view engine configured; call View::set_engine() first");
        return engine_->render(name, vars);
    }

    static std::string make_string(std::string_view tmpl, const TemplateMap &vars = {}) {
        if (!engine_)
            throw ViewError("No view engine configured; call View::set_engine() first");
        return engine_->render_string(tmpl, vars);
    }

  private:
    inline static Engine *engine_{nullptr};
};

} // namespace caramel::view
