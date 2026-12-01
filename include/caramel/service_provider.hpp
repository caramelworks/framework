#pragma once
#include <string>
#include <vector>
namespace caramel {
class Application;
class Container;
// Base class for all Caramel service providers.
//
// A deferred provider delays its register_services() call to the end of
// Application::boot(), after all non-deferred providers have been fully
// registered.  This allows optional/conditional services to be loaded only when
// the application explicitly includes them, without paying registration cost for
// unused subsystems.
//
// To create a deferred provider, override is_deferred() to return true and
// provides() to return the list of service identifiers the provider registers.
// The provides() list is purely informational in Caramel; the ordering guarantee
// is what matters for C++ deferred loading.
class ServiceProvider {
  public:
    virtual ~ServiceProvider() = default;
    // Called once per provider to bind services into the container.
    // For deferred providers this is deferred to the end of boot().
    virtual void register_services(Container &) {}
    // Called after all providers have been registered, in registration order.
    virtual void boot(Application &) {}
    // Return true to defer register_services() to the end of Application::boot().
    // Deferred providers are registered after all eager providers.
    virtual bool is_deferred() const { return false; }
    // Informational: list the service identifiers this provider registers.
    // Used to describe what will be available after the provider is loaded.
    virtual std::vector<std::string> provides() const { return {}; }
};
} // namespace caramel
