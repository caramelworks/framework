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
//   @foreach($arr as $v)  Loop over array; $loop.{index,iteration,count,first,last,remaining,odd,even}
//   @endforeach           End loop
//   @forelse($arr as $v)  Loop with @empty fallback for empty arrays
//   @empty                Fallback body shown when @forelse array is empty
//   @endforelse           End forelse
//   @unless(expr)         Renders block when expr is falsy (inverse @if)
//   @endunless            End unless
//   @auth                 Render block when user is authenticated (requires set_auth_check)
//   @endauth              End @auth block
//   @guest                Render block when user is NOT authenticated
//   @endguest             End @guest block
//   @can('ability')       Render block when user can perform ability (requires set_can_check)
//   @endcan               End @can block
//   @cannot('ability')    Render block when user cannot perform ability
//   @endcannot            End @cannot block
//   @env('name')          Render block when APP_ENV matches the given environment name
//   @endenv               End @env block
//   @production           Render block when APP_ENV == "production"
//   @endproduction        End @production block
//   @once                 Render block only once per engine instance (deduplicated)
//   @endonce              End @once block
//   @hasSection('name')   Render block when a named section has been defined
//   @sectionMissing('name') Render block when a named section has NOT been defined
//   @json($var)           JSON-encode a variable (safe for embedding in JS)
//   @verbatim             Pass content through without Blade processing
//   @endverbatim          End verbatim block
//   @error('field')       Render block when \$errors map has the named field; \$message = first error
//   @enderror             End error block
//   @stack('name')        Output content accumulated via @push/@prepend
//   @push('name')         Append to a named content stack
//   @endpush              End push block
//   @prepend('name')      Prepend to a named content stack
//   @endprepend           End prepend block
//   @checked(expr)        Emit ' checked' attribute when expr is truthy
//   @selected(expr)       Emit ' selected' attribute when expr is truthy
//   @disabled(expr)       Emit ' disabled' attribute when expr is truthy
//   @readonly(expr)       Emit ' readonly' attribute when expr is truthy
//   @required(expr)       Emit ' required' attribute when expr is truthy
//   @class(['cls'=>cond]) Emit class="..." with conditional entries
//   @switch($var)         Switch on variable value
//   @case('value')        Case arm (string comparison)
//   @default              Default case arm
//   @break                End case arm
//   @endswitch            End switch
//   @include('name')      Include another template
//   @extends('name')      Inherit layout (must be first directive)
//   @section('name')      Define named section content
//   @endsection           End section
//   @yield('name')        Output section content (used in layouts)
//   @yield('name','default') Output section or default
//   @component('name')       Render a reusable component template
//   @slot('name')            Define a named slot within a component body
//   @endslot                 End a named slot
//   @endcomponent            End a component block
//                            Default slot content (outside @slot) is {{ $slot }}
//
// Template data model: nested string/bool/number/array/map values.
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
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

// ----- ViewComposer: adds data to a view before rendering -------------------

using ViewComposer = std::function<void(std::string_view name, TemplateMap &vars)>;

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

    // ---- View composers ----------------------------------------------------
    // Register a callback that runs before rendering a named view.
    // Use "*" to match all views.
    Engine &composer(std::string view_name, ViewComposer composer) {
        composers_.push_back({std::move(view_name), std::move(composer)});
        return *this;
    }

    // ---- Shared data -------------------------------------------------------
    // Share data with all views (merged before composers run).
    Engine &share(std::string key, TemplateData value) {
        shared_[std::move(key)] = std::move(value);
        return *this;
    }
    const TemplateMap &shared() const { return shared_; }

    // ---- Template cache ----------------------------------------------------
    // Cache compiled template source strings in memory.  When enabled, each
    // named template is read from disk once and cached for subsequent renders.
    void enable_cache(bool on = true) { cache_enabled_ = on; }
    void flush_cache() const { template_cache_.clear(); }

    // Write all templates in template_dir() to a file cache directory.
    void precompile(const std::filesystem::path &cache_dir) const;

    // ---- Auth / authorization callbacks ------------------------------------
    // Set a callback used by @auth/@guest to check authentication state.
    void set_auth_check(std::function<bool()> fn) { auth_check_ = std::move(fn); }

    // Set a callback used by @can/@cannot to check authorization.
    // The ability name is passed as the argument.
    void set_can_check(std::function<bool(std::string_view)> fn) {
        can_check_ = std::move(fn);
    }

    // ---- @once state -------------------------------------------------------
    // Reset the set of already-rendered @once blocks (call between requests).
    void reset_once() const { once_rendered_.clear(); }

  private:
    std::filesystem::path template_dir_;
    std::string extension_ = ".blade.html";
    std::vector<std::pair<std::string, ViewComposer>> composers_;
    TemplateMap shared_;
    bool cache_enabled_{false};
    mutable std::map<std::string, std::string, std::less<>> template_cache_;
    std::function<bool()> auth_check_;
    std::function<bool(std::string_view)> can_check_;
    mutable std::set<std::string> once_rendered_;

    std::string load_template(std::string_view name) const;
    void apply_composers(std::string_view name, TemplateMap &vars) const;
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
        require_engine();
        return engine_->render(name, vars);
    }
    static std::string make_string(std::string_view tmpl, const TemplateMap &vars = {}) {
        require_engine();
        return engine_->render_string(tmpl, vars);
    }

    // Share data with all views via the configured engine.
    static void share(std::string key, TemplateData value) {
        require_engine();
        engine_->share(std::move(key), std::move(value));
    }
    // Register a view composer via the configured engine.
    static void composer(std::string view_name, ViewComposer c) {
        require_engine();
        engine_->composer(std::move(view_name), std::move(c));
    }

  private:
    inline static Engine *engine_{nullptr};
    static void require_engine() {
        if (!engine_)
            throw ViewError("No view engine configured; call View::set_engine() first");
    }
};

} // namespace caramel::view
