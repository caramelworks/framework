# Reference baseline
Resolved 2026-12-01 from https://github.com/laravel/framework/releases/latest.
Do not advance this baseline silently on continuation.

- Framework: **v13.44.1**, `8a8c4a84852869e13190d89f9da873cd9a70f14c`.
- Application skeleton: **v13.11.0**, `06d016a364a37430eec9cbc52209adce3d7667ce`.
- Versioned docs: https://laravel.com/docs/13.x (source is authoritative for audited behavior).
- Read-only checkouts: workspace `references/laravel-framework` and `references/laravel-app`.
- Inspected: Foundation/Console/ServeCommand.php, skeleton bootstrap/app.php and routes/web.php.
- Core inventory: Auth, Broadcasting, Bus, Cache, Collections, Concurrency,
  Conditionable, Config, Console, Container, Contracts, Cookie, Database,
  Encryption, Events, Filesystem, Foundation, Hashing, Http, Image, JsonSchema,
  Log, Macroable, Mail, Notifications, Pagination, Pipeline, Process, Queue,
  Redis, Reflection, Routing, Session, Support, Testing, Translation, Validation, View.

Caramel is independent and not an official Laravel product. No PHP source has
been translated/copied in this initial slice; behavior and conventions are referenced.
Laravel source and tests are MIT licensed (Taylor Otwell); retain upstream license
if future code/tests are adapted. PHP-specific runtime mechanisms need explicit
native equivalents, not superficial parity claims.
