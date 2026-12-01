# Parity ledger

> Last updated: 2026-12-01. Status key: **verified** (behavior tested), **partial** (started, gaps remain), **not started**.

| Component / behavior | Status | Evidence / gap |
|---|---|---|
| Native HTTP literal GET / plain response | verified | tests/http.cpp, tests/controllers.cpp, http_params/http_middleware integration tests |
| Application skeleton and CLI | verified | 28 Artisan-equivalent commands; new, serve, make:*, migrate, route:list, down/up, optimize, queue:work, schedule:run, db:seed |
| Automatic development rebuild/reload | verified | tests/hot_reload.py: source edits, errors/recovery, atomic/burst/in-build changes, assets, rollback, bounded restarts, cleanup; Linux only |
| Container bindings | verified | tests/container.cpp: transient/singleton/interface/instance, rebind, failure recovery, cycles and concurrent singleton identity |
| Container/HTTP request scopes | verified | tests/scopes.cpp and tests/http_scopes.py: independent caches, lifetime checks, concurrent requests and exception cleanup |
| Explicit service providers and app boot hooks | verified | tests/providers.cpp, tests/generated_provider.py, tests/deferred_providers.cpp |
| Deferred service providers | verified | tests/deferred_providers.cpp: 10 assertions; lazy registration/boot |
| Application bootstrap / environment / maintenance | verified | tests/bootstrap.cpp: environment(), is_local(), down/up maintenance mode |
| Config caching and optimize | verified | tests/config_cache.cpp; caramel config:cache / optimize write bootstrap/cache/config.json |
| Routing: params, groups, middleware, verbs | verified | tests/controllers.cpp, http_params, http_middleware integration tests |
| Resource controllers | verified | tests/controllers.cpp: resource<C>() generates 7 RESTful routes |
| Model binding in routes | verified | tests/controllers.cpp: typed model binding |
| Middleware pipeline | verified | tests/http_middleware.py: ordering, early return, exception propagation |
| Request validation and FormRequest | verified | tests/validation.cpp, tests/form_request.cpp |
| JSON responses | verified | tests/http.cpp: Response::json(), nested JSON |
| Cookie handling | verified | tests/cookie.cpp |
| Session drivers (array/file) | verified | tests/auth.cpp: SessionGuard with array/file session |
| Auth: SessionGuard, UserProvider, Authenticatable | verified | tests/auth.cpp, tests/auth_verification.cpp |
| Authorization gates and policies | verified | tests/authorization.cpp |
| Email verification | verified | tests/auth_verification.cpp: token generation, fakes, guard helpers |
| PBKDF2-SHA256 hashing | verified | tests/cache.cpp, auth integration |
| AES-256-GCM encryption / key rotation | verified | tests/encryption.cpp |
| Cache drivers (array/file) + TTL + locks | verified | tests/cache.cpp, tests/cache_tags.cpp |
| Cache tags | verified | tests/cache_tags.cpp |
| SQLite connection + QueryBuilder | verified | tests/database.cpp |
| Schema / Migrator | verified | tests/schema.cpp |
| Model<Derived> CRTP ORM | verified | tests/model.cpp |
| Relationships (has_one/many/belongs_to/belongs_to_many) + eager loading | verified | tests/relations.cpp |
| Model scopes: SoftDeletes, ObserverBus, ScopedModelBuilder | verified | tests/model_scopes.cpp |
| Database factories and seeders | verified | tests/factory.cpp |
| AbstractConnection + DatabaseManager (multi-driver) | verified | tests/database_drivers.cpp: polymorphic SQLite, MySQL/PgSQL connect-failure |
| MySQL wire protocol driver | verified | tests/database_drivers.cpp: connect-failure tested; live-server tests require external DB |
| PostgreSQL wire protocol driver | verified | tests/database_drivers.cpp: connect-failure tested; live-server tests require external DB |
| Events: typed/wildcard/queued dispatch | verified | tests/events.cpp |
| Filesystem: local/remote (HTTP/S3) | verified | tests/filesystem.cpp, tests/remote_storage.cpp |
| Redis RESP2 client | verified | tests/redis_unit |
| Queue drivers (sync/memory) + worker | verified | tests/queue.cpp |
| Job bus: dispatch, chaining, batches | verified | tests/bus.cpp, tests/bus_batch.cpp |
| Task scheduler with cron expressions | verified | tests/schedule.cpp |
| Logging: channels, levels, sinks (stderr/file/memory) | verified | tests/log.cpp (via validation/cache) |
| Translation / localization | verified | tests/translation.cpp |
| Blade-like template engine | verified | tests/view.cpp: escaping, @if, @foreach, @extends, @section, @yield, @include |
| Mail (queued/synchronous) | verified | tests/mail.cpp, tests/mail_queued.cpp |
| Notifications (queued) | verified | tests/notifications.cpp |
| Broadcasting (channels, auth, fakes) | verified | tests/broadcasting.cpp |
| Pagination | verified | tests/pagination.cpp |
| HTTP client | verified | tests/http_client_unit |
| File uploads / multipart parsing | verified | tests/http_upload.cpp |
| HTTP worker lifecycle (concurrency limiter, request tracker, graceful shutdown) | verified | tests/http_worker.cpp |
| Process execution | verified | tests/process.cpp |
| Concurrency primitives | verified | tests/concurrency.cpp |
| Lazy collections | verified | tests/lazy_collection.cpp |
| Bus: batch, chaining | verified | tests/bus_batch.cpp |
| Contracts (native C++20 concepts) | verified | tests/contracts.cpp |
| JSON schema (draft-07 validator) | verified | tests/jsonschema.cpp |
| Image processing (BMP/PPM/PNG + transforms) | verified | tests/image.cpp |
| Reflection (type/callable metadata) | verified | tests/reflection.cpp |
| Console command tester (output capture + assertions) | verified | tests/console_testing.cpp |
| HTTP test helpers (fake responses + assertions) | verified | tests/http_testing.cpp |
| FormRequest | verified | tests/form_request.cpp |
| Scaffolding generators | verified | make:controller, make:model, make:provider, make:command, make:middleware, make:test, make:job, make:migration, make:policy, make:seeder; console_generators.py 14/14 |
| Performance vs Laravel | partial | benchmarks/http_bench.py: 18-33k req/s on i7-8550U; no PHP head-to-head yet |
| macOS CI | partial | .github/workflows/ci.yml includes macOS 14 job; full pass not confirmed |
| Live MySQL / PostgreSQL integration | not started | Needs external test DB; wire protocol implemented but untested end-to-end |
| Blade component / slot syntax | verified | tests/view.cpp: @component/@slot/@endslot/@endcomponent with named+default slots |
| Rate limiting middleware | verified | tests/security.cpp: Throttle sliding-window, 429, X-RateLimit-* headers |
| CSRF middleware | verified | tests/security.cpp: double-submit HMAC-SHA256 cookie, 419 on mismatch |

"Verified" describes specific tested behavior, not an entire component by implication.

Progress inventory/viewer: verified weighted calculation, read-only rendering,
malformed-data rejection (`tests/progress.py`). See [progress.json](progress.json)
for weighted feature status and [tracking method](progress-tracking.md).
All 38 upstream component directories are represented.
| Named route URL generation | verified | tests/routing_url.cpp: app.url(name, params), :param substitution, throws for unknown |
| Response::file / download | verified | tests/routing_url.cpp: auto MIME detection (20+ types), Content-Disposition, 404 on missing |
| Request::input / filled / all_input | verified | tests/request_input.cpp: JSON + form-encoded body parsing, percent-decoding, default values |
| Request::validate() shorthand | verified | tests/request_input.cpp: Validator::make() one-liner with ValidationException on failure |
| Response fluent builder | verified | tests/routing_url.cpp: with_header, with_status, with_content_type, with_cookie, multiple cookies |
| Blade \$loop variable | verified | tests/view.cpp: index, iteration, count, first, last, remaining, odd, even |
| Blade @forelse / @empty | verified | tests/view.cpp: empty-array fallback, \$loop works inside @forelse |
| Blade @unless / @endunless | verified | tests/view.cpp: inverse @if |
| Blade @switch / @case / @default | verified | tests/view.cpp: string case matching, default fallback |
| Named middleware groups | verified | tests/routing_url.cpp: middleware_group() + group(name, prefix, cb) |
| HttpException / abort helpers | verified | tests/routing_url.cpp: abort(), abort_if(), abort_unless(), dispatch catches HttpException |
| Response::no_content / created / accepted | verified | tests/routing_url.cpp: 204, 201+Location, 202 static factories |
| Blade @error/'field' | verified | tests/view.cpp: \$errors map lookup, \$message variable, skips on no error |
| Blade @stack/@push/@prepend | verified | tests/view.cpp: content stacks with @extends, append/prepend order |
| Blade @json() | verified | tests/view.cpp: string/int/array serialization |
| Blade @verbatim | verified | tests/view.cpp: raw pass-through for client-side templates |
| Request::only(), except(), has_any(), has_all() | verified | tests/request_input.cpp |
| Blade @auth/@guest authorization directives | verified | tests/view.cpp: @auth/@endauth, @guest/@endguest with set_auth_check callback; @can/@endcan, @cannot/@endcannot with set_can_check callback |
| Blade @env/@production/@once/@hasSection/@sectionMissing directives | verified | tests/view.cpp: @env('name')/@endenv, @production/@endproduction, @once/@endonce (deduplicated per engine instance), @hasSection('name')/@endif, @sectionMissing('name')/@endif |
| Validation: required_if/unless/with/without/with_all/without_all | verified | tests/validation.cpp: conditional required rules, 177 assertions passing |
| Validation: prohibited/prohibited_if/prohibited_unless/missing/missing_if/missing_unless | verified | tests/validation.cpp: prohibition and missing-field rules |
| Validation: accepted/declined/bail/digits/digits_between/gt/gte/lt/lte | verified | tests/validation.cpp: 177 assertions; accepted/declined variants, bail stops on first error, numeric comparators |
| Validation: ip/ipv4/ipv6/uuid/hex_color/mac_address/json/ascii/lowercase/uppercase/multiple_of/doesnt_start_with/doesnt_end_with/password/date | verified | tests/validation.cpp: 177 assertions; structural/format/case rules |
| Signed URLs (signedRoute, temporarySignedRoute, hasValidSignature) | verified | include/caramel/http/signed_url.hpp: HMAC-SHA256 signatures, URL-safe base64, expiry checking, constant-time comparison; Application::signed_route/temporary_signed_route/has_valid_signature; tests/routing_url.cpp: 60 assertions |
| Str: slug/kebab/title/headline/limit/words/pad/start/finish/before/after/squish/swap_case/mask/wrap/substr/word_wrap | verified | include/caramel/support/str.hpp: 20+ new helper functions; tests/support_str.cpp passing |
