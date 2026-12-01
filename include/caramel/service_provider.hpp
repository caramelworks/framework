#pragma once
namespace caramel {
class Application;
class Container;
class ServiceProvider {
  public:
    virtual ~ServiceProvider() = default;
    virtual void register_services(Container &) {}
    virtual void boot(Application &) {}
};
} // namespace caramel
