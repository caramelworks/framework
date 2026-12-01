// include/caramel/contracts/contracts.hpp
// Caramel native service contracts — abstract interfaces and C++20 concepts
// that define the public API surface for all core components.
//
// Laravel has Illuminate\Contracts\*; Caramel expresses equivalent contracts
// as abstract base classes (for injectable polymorphism) and concepts (for
// compile-time duck-typing and template constraints).
//
// Usage:
//   - Inject components via their contract base class (e.g. CacheStore*)
//   - Use concept constraints in templates (e.g. CacheDriver<MyCache>)
//   - Swap implementations without changing calling code
#pragma once
#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace caramel::contracts {

// ===========================================================================
// Cache
// ===========================================================================

/// Abstract cache store contract (Laravel: Illuminate\Contracts\Cache\Store)
class CacheStore {
public:
    virtual ~CacheStore() = default;
    virtual std::optional<std::string> get(const std::string &key) const = 0;
    virtual bool put(const std::string &key, const std::string &value,
                     std::chrono::seconds ttl) = 0;
    virtual bool add(const std::string &key, const std::string &value,
                     std::chrono::seconds ttl) = 0;
    virtual bool forget(const std::string &key) = 0;
    virtual bool flush() = 0;
    virtual int64_t increment(const std::string &key, int64_t amount = 1) = 0;
    virtual int64_t decrement(const std::string &key, int64_t amount = 1) = 0;
};

/// C++20 concept for cache repositories (duck-typed, no inheritance required)
template<typename T>
concept CacheDriver = requires(T &c, const std::string &k, const std::string &v,
                               std::chrono::seconds ttl) {
    { c.get(k) }            -> std::convertible_to<std::optional<std::string>>;
    { c.put(k, v, ttl) }   -> std::convertible_to<bool>;
    { c.forget(k) }         -> std::convertible_to<bool>;
    { c.flush() }           -> std::convertible_to<bool>;
};

// ===========================================================================
// Encryption
// ===========================================================================

/// Abstract encrypter contract (Laravel: Illuminate\Contracts\Encryption\Encrypter)
class Encrypter {
public:
    virtual ~Encrypter() = default;
    virtual std::string encrypt(const std::string &value) const = 0;
    virtual std::string decrypt(const std::string &payload) const = 0;
};

// ===========================================================================
// Events
// ===========================================================================

/// Abstract event dispatcher contract (Laravel: Illuminate\Contracts\Events\Dispatcher)
class EventDispatcher {
public:
    virtual ~EventDispatcher() = default;
    /// Register a typed listener (type-erased callable wrapper)
    virtual void listen(const std::string &event_type,
                        std::function<void(const void *)> listener) = 0;
    /// Fire an event by type name with an opaque pointer to the payload
    virtual void fire(const std::string &event_type, const void *payload) = 0;
    /// Remove all listeners for a given event type
    virtual void forget(const std::string &event_type) = 0;
};

// ===========================================================================
// Filesystem
// ===========================================================================

/// Abstract filesystem disk contract (Laravel: Illuminate\Contracts\Filesystem\Filesystem)
class FilesystemDisk {
public:
    virtual ~FilesystemDisk() = default;
    virtual bool exists(const std::string &path) const = 0;
    virtual std::string get(const std::string &path) const = 0;
    virtual bool put(const std::string &path, const std::string &contents) = 0;
    virtual bool delete_(const std::string &path) = 0;
    virtual bool copy(const std::string &from, const std::string &to) = 0;
    virtual bool move(const std::string &from, const std::string &to) = 0;
    virtual std::vector<std::string> files(const std::string &directory = "") const = 0;
};

// ===========================================================================
// Hashing
// ===========================================================================

/// Abstract hasher contract (Laravel: Illuminate\Contracts\Hashing\Hasher)
class Hasher {
public:
    virtual ~Hasher() = default;
    virtual std::string make(const std::string &value) const = 0;
    virtual bool check(const std::string &value,
                       const std::string &hashed_value) const = 0;
    virtual bool needs_rehash(const std::string &hashed_value) const = 0;
};

// ===========================================================================
// Logging
// ===========================================================================

/// Abstract logger contract (Laravel: Psr\Log\LoggerInterface)
class Logger {
public:
    virtual ~Logger() = default;
    virtual void emergency(const std::string &message) = 0;
    virtual void alert(const std::string &message) = 0;
    virtual void critical(const std::string &message) = 0;
    virtual void error(const std::string &message) = 0;
    virtual void warning(const std::string &message) = 0;
    virtual void notice(const std::string &message) = 0;
    virtual void info(const std::string &message) = 0;
    virtual void debug(const std::string &message) = 0;
    virtual void log(const std::string &level, const std::string &message) = 0;
};

// ===========================================================================
// Mail
// ===========================================================================

/// Abstract mailer contract (Laravel: Illuminate\Contracts\Mail\Mailer)
class Mailer {
public:
    virtual ~Mailer() = default;
    /// Send a mailable — erased to void* to avoid template coupling
    virtual void send_raw(const std::string &subject,
                          const std::string &body,
                          const std::string &to) = 0;
};

// ===========================================================================
// Queue
// ===========================================================================

/// Abstract queue contract (Laravel: Illuminate\Contracts\Queue\Queue)
class Queue {
public:
    virtual ~Queue() = default;
    virtual void push_raw(std::function<void()> job,
                          const std::string &queue_name = "default") = 0;
    virtual void later_raw(std::chrono::seconds delay,
                           std::function<void()> job,
                           const std::string &queue_name = "default") = 0;
    virtual std::size_t size(const std::string &queue_name = "default") const = 0;
};

// ===========================================================================
// Session
// ===========================================================================

/// Abstract session store contract (Laravel: Illuminate\Contracts\Session\Session)
class SessionStore {
public:
    virtual ~SessionStore() = default;
    virtual std::string get_id() const = 0;
    virtual bool has(const std::string &key) const = 0;
    virtual std::string get(const std::string &key,
                            const std::string &default_value = "") const = 0;
    virtual void put(const std::string &key, const std::string &value) = 0;
    virtual void forget(const std::string &key) = 0;
    virtual void flush() = 0;
    virtual void regenerate() = 0;
    virtual void save() = 0;
};

// ===========================================================================
// Translation
// ===========================================================================

/// Abstract translator contract (Laravel: Illuminate\Contracts\Translation\Translator)
class Translator {
public:
    using Replacements = std::unordered_map<std::string, std::string>;
    virtual ~Translator() = default;
    virtual std::string get(const std::string &key,
                            const Replacements &replace = {}) const = 0;
    virtual bool has(const std::string &key) const = 0;
    virtual std::string locale() const = 0;
    virtual void set_locale(const std::string &locale) = 0;
};

// ===========================================================================
// Validation
// ===========================================================================

/// Abstract validator contract (Laravel: Illuminate\Contracts\Validation\Validator)
class Validator {
public:
    virtual ~Validator() = default;
    virtual bool passes() const = 0;
    virtual bool fails()  const = 0;
    virtual std::vector<std::string> errors(const std::string &field) const = 0;
};

// ===========================================================================
// C++20 concepts — compile-time duck-typed contracts
// ===========================================================================

/// Concept: any type that acts as a broadcastable event
template<typename T>
concept Broadcastable = requires(const T &e) {
    { e.broadcast_on()   }; // returns iterable of channel objects
    { e.broadcast_as()   } -> std::convertible_to<std::string>;
    { e.broadcast_with() }; // returns key/value payload
};

/// Concept: any type that acts as a queueable job
template<typename T>
concept Queueable = requires(T &job) {
    { job.handle() }; // synchronous dispatch
};

/// Concept: an Authenticatable user model
template<typename T>
concept Authenticatable = requires(const T &u) {
    { u.auth_identifier() }   -> std::convertible_to<std::string>;
    { u.auth_password() }     -> std::convertible_to<std::string>;
};

/// Concept: a notifiable entity that can receive notifications
template<typename T>
concept Notifiable = requires(const T &n, const std::string &ch) {
    { n.notifiable_id() }   -> std::convertible_to<std::string>;
    { n.notifiable_type() } -> std::convertible_to<std::string>;
    { n.route_notification_for(ch) } -> std::convertible_to<std::string>;
};

/// Concept: a serialisable model (can be stored/retrieved by primary key)
template<typename T>
concept Model = requires(T m) {
    typename T::PrimaryKey;
    { m.exists } -> std::convertible_to<bool>;
};

} // namespace caramel::contracts
