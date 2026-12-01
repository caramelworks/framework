# Parity ledger
| Component / behavior | Status | Evidence / gap |
|---|---|---|
| Native HTTP literal GET / plain response | partial | Initial slice; no parameters, middleware, controller DI |
| Application skeleton and CLI | partial | new, help, version; many commands remain |
| Automatic development rebuild/reload | verified | tests/hot_reload.py: source edits, errors/recovery, atomic/burst/in-build changes, assets, rollback, bounded restarts, cleanup; Linux only |
| Container bindings | verified | tests/container.cpp: transient/singleton/interface/instance, rebind, failure recovery, cycles and concurrent singleton identity |
| Container/HTTP request scopes | verified | tests/scopes.cpp and tests/http_scopes.py: independent caches, lifetime checks, concurrent requests and exception cleanup |
| Explicit service providers and app boot hooks | verified | tests/providers.cpp and tests/generated_provider.py; deferred/late loading and provider-specific hooks pending |
| Remaining core components | not started | Full inventory in upstream.md |
| Performance vs Laravel | not measured | No speedup claim |

“Verified” will describe specific tested behavior, never an entire component by implication.

Progress inventory/viewer: verified weighted calculation, read-only rendering,
malformed-data rejection (`tests/progress.py`). See [progress.json](progress.json)
for weighted feature status and [tracking method](progress-tracking.md).
All 38 upstream component directories are represented; detailed behavior audit
remains incomplete and the overall percentage is an estimate.
