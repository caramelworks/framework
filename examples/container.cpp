#include <caramel/container.hpp>
#include <iostream>
#include <string>
struct Greeting {
    virtual ~Greeting() = default;
    virtual std::string message() const = 0;
};
struct EnglishGreeting : Greeting {
    std::string message() const override { return "Hello from Caramel"; }
};
struct Controller {
    std::shared_ptr<Greeting> greeting;
    explicit Controller(std::shared_ptr<Greeting> service) : greeting(std::move(service)) {}
    std::string index() const { return greeting->message(); }
};
int main() {
    caramel::Container services;
    services.singleton<Greeting, EnglishGreeting>();
    services.bind<Controller>([](caramel::Container &container) {
        return std::make_shared<Controller>(container.make<Greeting>());
    });
    std::cout << services.make<Controller>()->index() << '\n';
}
