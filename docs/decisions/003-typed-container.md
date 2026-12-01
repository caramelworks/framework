# Typed container

Pinned upstream: Illuminate/Container/Container.php bind/singleton/make/resolve
and tests/Container/ContainerTest.php closure/shared/concrete binding tests.
Observed behavior: transient factories, shared identity, concrete resolution,
stale instance removal on rebind and default concrete construction. No PHP code
or tests were copied; native behavior tests are original.

The container is a distinctive Caramel API, implemented with std::function,
shared_ptr, type_index and a small registry. Boost.DI and Fruit focus on compile-
time object graphs and introduce different registration/lifetime models; neither
is required to implement the small runtime Laravel-style registry. No custom
allocator, reflection engine or code generation is introduced. GCC's existing
ABI demangler improves errors, with type_info names as a portable fallback.

Use explicit shared ownership at the public boundary; typed factory conversion
precedes erasure so interface offsets remain correct. Constructor reflection is
replaced by explicit factories. Root resolutions and bootstrap changes are
serialized for safe singleton publication; optimize only after measurement.
No global container or request state. Separate scope caches prevent singleton construction from retaining scoped services. Runtime
registration within resolution is intentionally rejected; upstream allows more
dynamic rebinding and callbacks that require a later audited implementation.

Scoped semantics deliberately differ from Laravel's mutable `scopedInstances`
list and `forgetScopedInstances()` reset: native workers handle simultaneous
requests, so each explicit child resolver has its own cache and shares an immutable
registry. Bootstrap freezes before accepting requests. A shared resolution lock
protects publication and the diagnostic stack across scopes; handlers run outside
that lock. No thread-local context means a coroutine cannot implicitly inherit
another request's scope when resumed on a different worker. Coroutine scheduling
and cancellation themselves are not implemented yet.
