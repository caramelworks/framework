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
resolve from a container being destroyed. Resolution callbacks are not yet implemented.

Build and run `build/container_example` for the [compilable example](../examples/container.cpp).
Tests: `ctest --test-dir build -R container_unit --output-on-failure`.

## Explicit scopes

Register `services.scoped<State>()`, then `auto request = services.scope()`.
`request.make<State>()` returns one object within that scope; another scope gets
a distinct object. Singletons are shared across scopes. The scope owns its cache
and releases it on destruction; returned shared pointers can intentionally extend
object lifetimes. A scope keeps its registry alive even if the root is destroyed.
Creating a scope from a scope creates an independent cache, without inheriting
request objects. No thread-local or global request context is involved.

The first scope freezes registration permanently; `freeze()` can do so explicitly.
Register providers and services before accepting requests. An explicit scope may
seed `scope.instance<Request>(request)` only for an already registered scoped type.
This changes only that scope. Root `make` of a scoped service is rejected.
Singleton factories cannot resolve scoped services, directly or through transient
services, even if the scoped service was already cached. Factories must also avoid
manually capturing request objects; the container cannot inspect lambda captures.

HTTP uses one scope per request, including exception paths:

```cpp
app.services().scoped<VisitState>();
app.get("/visits", [](const caramel::Request& request, caramel::Container& scope) {
    auto state = scope.make<VisitState>();
    // scope.make<caramel::Request>() is the same request object.
    return caramel::Response{std::to_string(++state->visits)};
});
```

The one-argument handler API still works. Scope references are valid only during
the handler; retain an explicit owned service, not a reference to the scope, when
handing work to asynchronous code. Scoped instance isolation does not make an
individual service safe for simultaneous mutation. `tests/http_scopes.py` checks
48 concurrent requests, shared singleton identity, request object identity,
destruction, exceptions and captive dependency rejection over actual HTTP.

## Constructor and contextual injection

Use `Container::inject<Controller, Store, Logger>()` as the factory when the
constructor takes `shared_ptr<Store>, shared_ptr<Logger>` in that order. Dependencies
resolve left to right. The helper works with `bind`, `singleton` and `scoped`;
constructor signatures remain ordinary C++ and mismatches are compile errors.

```cpp
services.bind<ReportController>(
    caramel::Container::inject<ReportController, Store>());
services.when<ReportController>().needs<Store>().give<ReadOnlyStore>();
```

The override applies to the immediate consumer, not every ancestor in the
resolution chain. `give(factory)` supports a factory receiving `Container&` and
returning a shared pointer to the contract. `give<Implementation>()` resolves
that implementation through the container, preserving its registered lifetime.
Contextual results bypass the contract's ordinary instance cache and never replace
its global singleton or scoped object. The implementation's own cache still applies.
A contextual factory can delegate to the contract's default binding with
`resolver.make<Store>()`; genuine contextual cycles are still rejected.

Contextual bindings must be registered before freezing. They cannot weaken a
contract's declared scoped lifetime or inject scoped services into a singleton.
Primitive-name injection, tagged variadics, contextual attributes and config
injection remain unimplemented; use explicit typed factories for those cases.

## Controller route actions

```cpp
class ReportController {
    std::shared_ptr<Store> store_;
  public:
    explicit ReportController(std::shared_ptr<Store> store) : store_(std::move(store)) {}
    caramel::Response index(const caramel::Request&) {
        return {store_->report()};
    }
};
app.services().bind<ReportController>(
    caramel::Container::inject<ReportController, Store>());
app.get("/reports", &ReportController::index);
```

Actions return `Response` and take `const Request&`; const member functions work
as well. The controller resolves within the current request scope. Handler and
constructor exceptions use the same HTTP exception boundary. Null member pointers
are rejected during registration. Controllers can depend on the scoped `Request`
through constructor injection; arbitrary action argument injection, resources and
route model binding are later slices.
