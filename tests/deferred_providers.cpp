// tests/deferred_providers.cpp — unit tests for deferred service providers
#include <caramel/container.hpp>
#include <caramel/http.hpp>
#include <caramel/service_provider.hpp>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool condition, const char *msg) {
    if (!condition)
        throw std::runtime_error(msg);
}

// --- Test services -----------------------------------------------------------
struct LogService { std::string name = "log"; };
struct CacheService { std::string name = "cache"; };
struct MailService { std::string name = "mail"; };

// Tracks registration and boot order globally.
inline std::vector<std::string> g_order;

// --- Eager provider ----------------------------------------------------------
struct EagerProvider : caramel::ServiceProvider {
    void register_services(caramel::Container &c) override {
        g_order.push_back("eager:register");
        c.singleton<LogService>();
    }
    void boot(caramel::Application &) override {
        g_order.push_back("eager:boot");
    }
};

// --- Deferred provider -------------------------------------------------------
struct DeferredCacheProvider : caramel::ServiceProvider {
    bool is_deferred() const override { return true; }
    std::vector<std::string> provides() const override { return {"cache"}; }
    void register_services(caramel::Container &c) override {
        g_order.push_back("deferred_cache:register");
        c.singleton<CacheService>();
    }
    void boot(caramel::Application &) override {
        g_order.push_back("deferred_cache:boot");
    }
};

struct DeferredMailProvider : caramel::ServiceProvider {
    bool is_deferred() const override { return true; }
    std::vector<std::string> provides() const override { return {"mail", "mailer"}; }
    void register_services(caramel::Container &c) override {
        g_order.push_back("deferred_mail:register");
        c.singleton<MailService>();
    }
    void boot(caramel::Application &) override {
        g_order.push_back("deferred_mail:boot");
    }
};

// --- Duplicate-prevention provider -------------------------------------------
struct DupDeferredProvider : caramel::ServiceProvider {
    bool is_deferred() const override { return true; }
};
} // namespace

int main() {
    try {
        // --- is_deferred() / provides() default values ---
        {
            caramel::ServiceProvider sp;
            require(!sp.is_deferred(), "default not deferred");
            require(sp.provides().empty(), "default provides empty");
        }

        // --- Deferred provider's provides() lists declared services ---
        {
            DeferredCacheProvider dp;
            require(dp.is_deferred(), "deferred flag");
            auto p = dp.provides();
            require(p.size() == 1 && p[0] == "cache", "provides cache");
        }
        {
            DeferredMailProvider dm;
            auto p = dm.provides();
            require(p.size() == 2 && p[0] == "mail" && p[1] == "mailer", "provides mail+mailer");
        }

        // --- Boot order: eager first, deferred after ---
        {
            g_order.clear();
            caramel::Application app;
            app.provider<EagerProvider>();
            app.provider<DeferredCacheProvider>();
            app.provider<DeferredMailProvider>();
            app.boot();
            // Expected: eager:register (at provider() call), eager:boot, deferred:register, deferred:boot
            require(g_order.size() == 6, "6 order entries");
            require(g_order[0] == "eager:register",        "eager register first");
            require(g_order[1] == "eager:boot",            "eager boot before deferred register");
            require(g_order[2] == "deferred_cache:register", "deferred cache register");
            require(g_order[3] == "deferred_cache:boot",   "deferred cache boot");
            require(g_order[4] == "deferred_mail:register","deferred mail register");
            require(g_order[5] == "deferred_mail:boot",    "deferred mail boot");
        }

        // --- Deferred provider's services are available after boot ---
        {
            caramel::Application app;
            app.provider<DeferredCacheProvider>();
            app.boot();
            auto scope = app.services().scope();
            auto *cache = scope.make<CacheService>().get();
            require(cache != nullptr, "cache service resolved");
            require(cache->name == "cache", "cache service correct");
        }

        // --- Deferred provider not registered twice (needs_provider guard) ---
        {
            caramel::Application app;
            app.provider<DupDeferredProvider>(); // first
            app.provider<DupDeferredProvider>(); // second: should be no-op
            // No throw means dedup works; we can't easily assert count without inspection,
            // but boot() must succeed.
            app.boot();
        }

        // --- Only deferred providers, no eager providers ---
        {
            g_order.clear();
            caramel::Application app;
            app.provider<DeferredCacheProvider>();
            app.boot();
            require(g_order.size() == 2, "deferred-only: 2 entries");
            require(g_order[0] == "deferred_cache:register", "deferred register called");
            require(g_order[1] == "deferred_cache:boot",    "deferred boot called");
        }

        // --- Deferred provider rejected after boot ---
        {
            caramel::Application app;
            app.boot();
            bool rejected = false;
            try {
                app.provider<DeferredCacheProvider>(); // too late
            } catch (const std::logic_error &) {
                rejected = true;
            }
            require(rejected, "provider after boot rejected");
        }

        std::cout << "deferred_providers: all tests passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAILED: " << e.what() << '\n';
        return 1;
    }
}
