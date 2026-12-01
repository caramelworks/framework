# Caramel
Independent native C++23 framework inspired by Laravel. Early development;
**not full Laravel parity and no comparative performance claim yet**.

Requires CMake 3.24+, a C++23 compiler, threads and Python 3 for integration tests.
Dependencies are fetched from pinned official sources by CMake.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$PWD/build/install"
build/install/bin/caramel new ../sandbox/blog
build/install/bin/caramel --app ../sandbox/blog serve
```

Edit `routes/web.cpp` to register literal GET routes returning `caramel::Response`.
The generated application links the installed or build-tree `Caramel::caramel`
package. `caramel --app ../sandbox/blog route:list` builds and lists its routes. New `.cpp` files under app/,
bootstrap/ and routes/ are discovered automatically by CMake.

See [progress](docs/progress.md), [parity](docs/parity.md),
[baseline](docs/upstream.md) and [dependency decisions](docs/decisions/001-native-foundation.md).

`caramel serve` automatically rebuilds on edits, retains the working server on
compiler errors and recovers after the next edit. See [development options and
limitations](docs/development.md). Run `./scripts/progress.sh` for the offline,
weighted progress tracker (estimated inventory).

Typed [container bindings and request scopes](docs/container.md) are available
through `app.services()`. Generated applications include [service providers](docs/providers.md);
use `caramel make:provider ExampleProvider` to add one.
