# Typed service container

`#include <caramel/container.hpp>` and link `Caramel::caramel`. There is no global
container. Bindings use C++ types and factories receive their resolver explicitly:

```cpp
caramel::Container services;
services.singleton<Store, MemoryStore>();
services.bind<Controller>([](caramel::Container& container) {
    return std::make_shared<Controller>(container.make<Store>());
});
auto controller = services.make<Controller>();
```

`bind<T>(factory)` constructs on each resolution. `singleton<T>(factory)` caches
the first successful result. `instance<T>(shared_ptr<T>)` supplies an existing
object. The returned shared pointer expresses ownership; an object can outlive
the container. Rebinding clears the old cached instance without invalidating
existing owners. `bound<T>()` reports explicit registration only.

`make<T>()` default-constructs an unbound default-constructible type. Use a factory
for other constructors: C++ does not provide PHP's constructor reflection.
`bind<Contract, Implementation>()` resolves `Implementation` through the same
container, respecting its own binding/lifetime. Conversion to the contract occurs
before type erasure, preserving multiple-inheritance base pointer offsets.
Factories must be copyable and return a non-null shared pointer convertible to
`shared_ptr<T>`. Null results and missing bindings produce `ContainerError`;
factories' own exceptions propagate. Failed singleton construction can be retried.
Direct and indirect cycles report a readable resolution chain.

Binding changes and resolution are serialized with a recursive mutex. Factories
can call `make` synchronously, but must not wait for another thread that needs the
same container. Service method calls are not locked; singleton implementations
must be thread-safe when shared. Register during bootstrap: mutation inside a
factory is rejected to avoid invalidating active bindings. Destructors must not
resolve from a container being destroyed. Contextual bindings, callbacks and
request-scoped lifetimes are not yet implemented.

Build and run `build/container_example` for the [compilable example](../examples/container.cpp).
Tests: `ctest --test-dir build -R container_unit --output-on-failure`.
