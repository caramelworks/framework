#include <caramel/foundation/maintenance.hpp>
#include <caramel/http.hpp>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
namespace fs = std::filesystem;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

// ---- Environment -----------------------------------------------------------
void test_environment() {
    // Default when APP_ENV is unset
    unsetenv("APP_ENV");
    caramel::Application app;
    require(app.environment() == "production", "default env should be production");
    require(app.is_production(), "is_production() default");
    require(!app.is_local(), "is_local() should be false by default");
    require(!app.is_testing(), "is_testing() should be false by default");

    setenv("APP_ENV", "local", 1);
    require(app.environment() == "local", "env reads APP_ENV=local");
    require(app.is_local(), "is_local() with APP_ENV=local");
    require(!app.is_production(), "is_production() false when local");
    require(app.is_environment("local"), "is_environment(local)");
    require(!app.is_environment("staging"), "is_environment(staging) false");

    setenv("APP_ENV", "testing", 1);
    require(app.is_testing(), "is_testing() with APP_ENV=testing");
    require(!app.is_production(), "not production in testing");

    setenv("APP_ENV", "staging", 1);
    require(app.is_environment("staging"), "is_environment(staging)");
    require(!app.is_local() && !app.is_production() && !app.is_testing(),
            "staging is not local/production/testing");

    // Restore
    unsetenv("APP_ENV");
    std::cout << "  environment: 9 assertions passed\n";
}

// ---- Maintenance mode data -------------------------------------------------
void test_maintenance_data() {
    fs::path dir = fs::temp_directory_path() / "caramel_test_maint";
    fs::create_directories(dir);
    fs::path down = dir / "down";
    fs::remove(down);

    // Not in maintenance initially
    require(!caramel::foundation::is_down_for_maintenance(down), "not down initially");
    require(!caramel::foundation::get_maintenance_data(down).has_value(), "no data initially");

    // Create with defaults
    caramel::foundation::create_maintenance_file(down);
    require(caramel::foundation::is_down_for_maintenance(down), "down after create");
    auto data = caramel::foundation::get_maintenance_data(down);
    require(data.has_value(), "data exists");
    require(data->message == "Be right back.", "default message");
    require(data->retry == 0, "default retry=0");
    require(data->refresh == 0, "default refresh=0");
    require(data->time > 0, "time is set");

    // Create with custom data
    caramel::foundation::MaintenanceData custom;
    custom.message = "Maintenance until 3pm";
    custom.retry = 60;
    custom.refresh = 30;
    custom.time = 1234567890;
    caramel::foundation::create_maintenance_file(down, custom);
    auto data2 = caramel::foundation::get_maintenance_data(down);
    require(data2.has_value(), "custom data exists");
    require(data2->message == "Maintenance until 3pm", "custom message");
    require(data2->retry == 60, "custom retry");
    require(data2->refresh == 30, "custom refresh");
    require(data2->time == 1234567890, "custom time");

    // Remove
    caramel::foundation::remove_maintenance_file(down);
    require(!caramel::foundation::is_down_for_maintenance(down), "not down after remove");
    require(!caramel::foundation::get_maintenance_data(down).has_value(), "no data after remove");

    fs::remove_all(dir);
    std::cout << "  maintenance data: 14 assertions passed\n";
}

// ---- Maintenance message with special chars --------------------------------
void test_maintenance_escape() {
    fs::path dir = fs::temp_directory_path() / "caramel_test_maint_esc";
    fs::create_directories(dir);
    fs::path down = dir / "down";

    caramel::foundation::MaintenanceData d;
    d.message = "It's a \"test\" message\nwith newlines";
    caramel::foundation::create_maintenance_file(down, d);
    auto data = caramel::foundation::get_maintenance_data(down);
    require(data.has_value(), "escaped data exists");
    require(data->message == d.message, "round-trip escaped message");

    fs::remove_all(dir);
    std::cout << "  maintenance escape: 2 assertions passed\n";
}

// ---- MaintenanceModeMiddleware ---------------------------------------------
void test_maintenance_middleware() {
    fs::path dir = fs::temp_directory_path() / "caramel_test_maint_mw";
    fs::create_directories(dir);
    fs::path down = dir / "down";

    caramel::Application app;
    caramel::foundation::MaintenanceModeMiddleware mw(down);
    app.use(mw);
    app.get("/hello", [](const caramel::Request &) {
        return caramel::Response::text("OK");
    });

    // Not in maintenance — route works
    // We test via the middleware directly (without spinning up the server)
    int next_calls = 0;
    auto fake_next = [&]() -> caramel::Response {
        ++next_calls;
        return caramel::Response::text("OK");
    };
    caramel::Request req;
    req.method = "GET";
    req.path = "/hello";

    // No down file → next is called
    auto resp1 = mw(req, fake_next);
    require(next_calls == 1, "next called when not in maintenance");
    require(resp1.status == 200, "200 when not in maintenance");

    // Create down file
    caramel::foundation::MaintenanceData d;
    d.message = "Upgrading database";
    d.retry = 120;
    caramel::foundation::create_maintenance_file(down, d);

    next_calls = 0;
    auto resp2 = mw(req, fake_next);
    require(next_calls == 0, "next NOT called during maintenance");
    require(resp2.status == 503, "503 during maintenance");
    require(resp2.content_type == "application/json", "JSON content type");
    require(resp2.body.find("Upgrading database") != std::string::npos, "message in body");
    require(resp2.headers.count("Retry-After") > 0, "Retry-After header present");
    require(resp2.headers.at("Retry-After") == "120", "Retry-After value");

    // No refresh header when refresh=0
    require(resp2.headers.count("Refresh") == 0, "no Refresh header when refresh=0");

    // With refresh
    caramel::foundation::MaintenanceData d2;
    d2.message = "Back soon";
    d2.retry = 0;
    d2.refresh = 15;
    caramel::foundation::create_maintenance_file(down, d2);
    auto resp3 = mw(req, fake_next);
    require(resp3.headers.count("Refresh") > 0, "Refresh header present");
    require(resp3.headers.at("Refresh") == "15", "Refresh value");
    require(resp3.headers.count("Retry-After") == 0, "no Retry-After when retry=0");

    // After up: back to normal
    caramel::foundation::remove_maintenance_file(down);
    next_calls = 0;
    auto resp4 = mw(req, fake_next);
    require(next_calls == 1, "next called after maintenance lifted");
    require(resp4.status == 200, "200 after maintenance lifted");

    fs::remove_all(dir);
    std::cout << "  maintenance middleware: 15 assertions passed\n";
}
} // namespace

int main() {
    try {
        test_environment();
        test_maintenance_data();
        test_maintenance_escape();
        test_maintenance_middleware();
        std::cout << "bootstrap: all 40 assertions passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
