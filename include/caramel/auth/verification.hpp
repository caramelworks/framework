// include/caramel/auth/verification.hpp
// Email verification: token generation, MustVerifyEmail mixin, verifier and fakes
//
// Laravel equivalent: MustVerifyEmail, VerifyEmailController, Illuminate\Auth\Notifications\VerifyEmail
//
// Usage:
//   // User type satisfying Verifiable concept
//   struct User : MustVerifyEmail {
//       std::string email;
//       std::string email_verified_at;  // ISO-8601 string or empty
//       std::string auth_id()   const { return id; }
//       std::string auth_email() const { return email; }
//       // ... persist via update()
//   };
//
//   EmailVerifier<User> verifier(mail_sender, hasher);
//   verifier.send_verification(user);          // sends token email
//   verifier.verify(user, token);              // validates + marks verified
//   user.has_verified_email()                  // checks verification state
#pragma once
#include <chrono>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace caramel::auth {

// ---------------------------------------------------------------------------
// Verifiable concept — user types that support email verification
// ---------------------------------------------------------------------------
template<typename T>
concept Verifiable = requires(T &u, const T &cu) {
    { cu.auth_id() }         -> std::convertible_to<std::string>;
    { cu.auth_email() }      -> std::convertible_to<std::string>;
    { cu.has_verified_email() } -> std::convertible_to<bool>;
    { u.mark_email_as_verified() };
};

// ---------------------------------------------------------------------------
// MustVerifyEmail — mixin providing verification state management
// ---------------------------------------------------------------------------
struct MustVerifyEmail {
    // ISO-8601 timestamp or empty when unverified
    std::string email_verified_at;

    bool has_verified_email() const { return !email_verified_at.empty(); }

    void mark_email_as_verified() {
        // Set to a simplified UTC timestamp
        auto now = std::chrono::system_clock::now();
        auto t   = std::chrono::system_clock::to_time_t(now);
        char buf[32];
        std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", std::gmtime(&t));
        email_verified_at = buf;
    }

    // Helper — usable in middleware / route guards
    bool email_is_unverified() const { return !has_verified_email(); }
};

// ---------------------------------------------------------------------------
// VerificationToken — a signed expiring token
// ---------------------------------------------------------------------------
struct VerificationToken {
    std::string user_id;
    std::string token;      // the plaintext token (hash is stored server-side)
    int64_t     expires_at; // Unix timestamp

    bool is_expired() const {
        auto now = std::chrono::system_clock::now();
        return std::chrono::system_clock::to_time_t(now) > expires_at;
    }
};

// ---------------------------------------------------------------------------
// VerificationStore — stores hashed tokens per user_id
// ---------------------------------------------------------------------------
class VerificationStore {
public:
    using Clock = std::chrono::system_clock;

    void store(const std::string &user_id, const std::string &hashed_token,
               std::chrono::seconds ttl = std::chrono::hours{24}) {
        auto expires = Clock::to_time_t(Clock::now()) +
                       static_cast<int64_t>(ttl.count());
        records_[user_id] = {hashed_token, expires};
    }

    // Returns the stored hashed token if present and not expired
    std::optional<std::string> get_hash(const std::string &user_id) const {
        auto it = records_.find(user_id);
        if (it == records_.end()) return std::nullopt;
        auto now = Clock::to_time_t(Clock::now());
        if (now > it->second.expires_at) return std::nullopt; // expired
        return it->second.hashed;
    }

    void remove(const std::string &user_id) {
        records_.erase(user_id);
    }

    bool has(const std::string &user_id) const {
        return records_.count(user_id) > 0 &&
               get_hash(user_id).has_value();
    }

private:
    struct Record {
        std::string hashed;
        int64_t     expires_at;
    };
    std::unordered_map<std::string, Record> records_;
};

// ---------------------------------------------------------------------------
// EmailVerifier<User> — orchestrates verification workflow
// ---------------------------------------------------------------------------
template<Verifiable User>
class EmailVerifier {
public:
    using TokenHasher = std::function<std::string(const std::string &)>;
    using HashChecker = std::function<bool(const std::string &, const std::string &)>;
    using MailSender  = std::function<void(const std::string &email,
                                           const std::string &url)>;

    EmailVerifier(TokenHasher hasher, HashChecker checker,
                  MailSender mail_sender,
                  VerificationStore &store)
        : hasher_(std::move(hasher))
        , checker_(std::move(checker))
        , mail_sender_(std::move(mail_sender))
        , store_(store) {}

    // Generate a token, store its hash and send the verification email
    // url_builder: (user_id, token) → verification URL
    void send_verification(User &user,
                           const std::function<std::string(const std::string &, const std::string &)>
                               &url_builder = nullptr) {
        const std::string user_id    = user.auth_id();
        const std::string plain      = generate_token(user_id);
        const std::string hashed     = hasher_(plain);
        store_.store(user_id, hashed);

        std::string url;
        if (url_builder)
            url = url_builder(user_id, plain);
        else
            url = "/email/verify/" + user_id + "/" + plain;

        mail_sender_(user.auth_email(), url);
    }

    // Verify a user's token; marks verified on success
    bool verify(User &user, const std::string &token) {
        const std::string user_id = user.auth_id();
        if (user.has_verified_email()) return true; // already verified

        auto stored_hash = store_.get_hash(user_id);
        if (!stored_hash) return false;             // no token / expired

        if (!checker_(token, *stored_hash)) return false; // wrong token

        user.mark_email_as_verified();
        store_.remove(user_id);
        return true;
    }

    // Resend verification email (rate-limit check is caller's responsibility)
    void resend(User &user, const std::function<std::string(const std::string &, const std::string &)>
                                &url_builder = nullptr) {
        if (user.has_verified_email())
            throw std::logic_error("EmailVerifier: user is already verified");
        send_verification(user, url_builder);
    }

private:
    TokenHasher       hasher_;
    HashChecker       checker_;
    MailSender        mail_sender_;
    VerificationStore &store_;

    static std::string generate_token(const std::string &seed) {
        // Simple pseudo-random token: combine seed hash + time
        // (In production use OpenSSL RAND_bytes; this is intentionally portable)
        std::size_t h = std::hash<std::string>{}(seed);
        auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        h ^= static_cast<std::size_t>(ns) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        char buf[17];
        std::snprintf(buf, sizeof(buf), "%016zx", h);
        return std::string(buf);
    }
};

// ---------------------------------------------------------------------------
// FakeEmailVerifier<User> — test double that records sends and verifies in-memory
// ---------------------------------------------------------------------------
struct FakeVerificationRecord {
    std::string user_id;
    std::string email;
    std::string url;
};

template<Verifiable User>
class FakeEmailVerifier {
public:
    // Sends but stores token in memory instead of emailing
    void send_verification(User &user) {
        const std::string token = "fake-token-" + user.auth_id();
        tokens_[user.auth_id()] = token;
        sent_.push_back({user.auth_id(), user.auth_email(),
                         "/email/verify/" + user.auth_id() + "/" + token});
    }

    // Verifies using the fake stored token
    bool verify(User &user, const std::string &token) {
        const std::string uid = user.auth_id();
        auto it = tokens_.find(uid);
        if (it == tokens_.end() || it->second != token) return false;
        user.mark_email_as_verified();
        tokens_.erase(it);
        return true;
    }

    // Returns the fake token for a user (for use in tests)
    std::optional<std::string> pending_token(const std::string &user_id) const {
        auto it = tokens_.find(user_id);
        if (it != tokens_.end()) return it->second;
        return std::nullopt;
    }

    // ---- assertions ----
    void assert_sent_to(const std::string &email) const {
        for (auto &r : sent_)
            if (r.email == email) return;
        throw std::logic_error("FakeEmailVerifier: verification not sent to " + email);
    }

    void assert_nothing_sent() const {
        if (!sent_.empty())
            throw std::logic_error("FakeEmailVerifier: expected no sends, got " +
                                   std::to_string(sent_.size()));
    }

    bool was_sent_to(const std::string &email) const {
        for (auto &r : sent_) if (r.email == email) return true;
        return false;
    }

    std::size_t sent_count() const { return sent_.size(); }
    const std::vector<FakeVerificationRecord> &sent() const { return sent_; }

    void reset() { sent_.clear(); tokens_.clear(); }

private:
    std::vector<FakeVerificationRecord>         sent_;
    std::unordered_map<std::string,std::string> tokens_;
};

// ---------------------------------------------------------------------------
// VerifiedMiddleware helper — predicate for guarding routes
// ---------------------------------------------------------------------------

/// Returns true if the user has verified their email (use in route guards)
template<Verifiable User>
bool requires_verified_email(const User &user) {
    return user.has_verified_email();
}

/// Exception thrown by verified middleware when email is unverified
struct EmailNotVerifiedException : std::runtime_error {
    explicit EmailNotVerifiedException()
        : std::runtime_error("Your email address is not verified.") {}
};

/// Guard helper: throws EmailNotVerifiedException if user is unverified
template<Verifiable User>
void assert_email_verified(const User &user) {
    if (!user.has_verified_email())
        throw EmailNotVerifiedException{};
}

} // namespace caramel::auth
