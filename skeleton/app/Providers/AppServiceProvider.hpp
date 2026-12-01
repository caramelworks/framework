#pragma once
#include <caramel/container.hpp>
#include <caramel/http.hpp>
class AppServiceProvider : public caramel::ServiceProvider {
  public:
    void register_services(caramel::Container &) override {
        // Register application bindings here.
    }
    void boot(caramel::Application &) override {
        // All providers have registered before boot runs.
    }
};
