# Service providers

Generated apps register providers in `bootstrap/providers.cpp`. The default
`app/Providers/AppServiceProvider.hpp` has two hooks:

```cpp
class AppServiceProvider : public caramel::ServiceProvider {
  public:
    void register_services(caramel::Container& services) override {
        services.singleton<Store, MemoryStore>();
    }
    void boot(caramel::Application& app) override {
        // Every provider has registered; services and routes are available here.
    }
};
```

Call `app.provider<AppServiceProvider>()` during bootstrap. Registration runs
immediately; repeated registration of the same type is a no-op, including its
constructor. Providers boot once in registration order. `Application::run` boots
before serving or listing routes, so provider-defined routes appear in
`caramel route:list`. `boot()` is also available for explicit initialization.

`app.booting(callback)` runs before provider boot; `app.booted(callback)` runs
after providers. Callbacks take `Application&`. Register callbacks before boot.
A booted callback registered after successful boot runs immediately. Bindings
freeze after the configured booted callbacks; route/provider registration then
closes. Configure/bootstrap on one thread before serving. Recursive boot or
registration during boot is rejected. Any registration/boot failure permanently
fails that application object; construct a new app to retry. `caramel serve`
restarts a worker and restores the previous generation on startup failure.

Generate a provider:

```sh
caramel make:provider BillingServiceProvider
```

The CLI creates `app/Providers/BillingServiceProvider.hpp` exclusively and prints
instructions to include/register it in `bootstrap/providers.cpp`. Existing files
are never overwritten. Names are simple ASCII C++ identifiers starting with A-Z;
namespace/path arguments are not supported yet. Generation works while `serve`
is watching; adding the bootstrap entry triggers an automatic rebuild. No CMake
edit is necessary. A provider output directory may not escape the application
through a symlink.

Native differences: `register_services` replaces PHP's `register` keyword; there
is no package discovery, deferred provider registry, force-registration, provider
property injection or automatic boot-method constructor reflection. Late provider
registration and dynamic callback addition during boot are intentionally rejected
because long-lived native workers freeze bootstrap state. These remain documented
gaps, not claims of complete Foundation parity.
