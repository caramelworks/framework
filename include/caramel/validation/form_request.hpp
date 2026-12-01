#pragma once
// caramel/validation/form_request.hpp
// Laravel-compatible FormRequest — a self-validating request class.
//
// Subclass FormRequest, override rules() (and optionally authorize(),
// messages(), attributes()), then call validate() to get the validated input
// or throw a ValidationException on failure.
//
// Example:
//   class StoreUserRequest : public FormRequest {
//   public:
//       Rules rules() const override {
//           return {
//               {"name",  {"required", "string", "max:100"}},
//               {"email", {"required", "email"}},
//               {"age",   {"required", "integer", "min:18"}},
//           };
//       }
//       bool authorize() const override { return true; }
//   };
//
//   StoreUserRequest req({{"name","Alice"},{"email","a@b.com"},{"age","25"}});
//   auto input = req.validate(); // throws ValidationException on failure

#include <caramel/validation/validator.hpp>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace caramel {

// ---------------------------------------------------------------------------
// AuthorizationException — thrown when authorize() returns false
// ---------------------------------------------------------------------------
class AuthorizationException : public std::runtime_error {
public:
    AuthorizationException()
        : std::runtime_error("This action is unauthorized.") {}
    explicit AuthorizationException(const std::string &msg)
        : std::runtime_error(msg) {}
};

// ---------------------------------------------------------------------------
// FormRequest
// ---------------------------------------------------------------------------
class FormRequest {
public:
    using Input    = Validator::Input;
    using Rules    = Validator::Rules;
    using Messages = Validator::Messages;

    explicit FormRequest(Input data) : data_(std::move(data)) {}
    virtual ~FormRequest() = default;

    // ---- override in subclasses ----

    // Validation rules — required override
    virtual Rules rules() const = 0;

    // Authorization check — override to restrict access
    virtual bool authorize() const { return true; }

    // Custom error messages — override to customize
    virtual Messages messages() const { return {}; }

    // Human-readable attribute names — override to rename fields in errors
    virtual std::unordered_map<std::string, std::string> attributes() const { return {}; }

    // ---- API ----

    // Validate and return the validated input map.
    // Throws AuthorizationException if authorize() returns false.
    // Throws ValidationException if validation fails.
    Input validate() const {
        if (!authorize())
            throw AuthorizationException();

        return Validator::make(data_, rules(), messages()).validated();
    }

    // Validate without throwing; returns a Validator::Result
    Validator::Result safe_validate() const {
        if (!authorize())
            throw AuthorizationException();
        return Validator::make(data_, rules(), messages()).validate();
    }

    // Check whether the request passes validation (no throw)
    bool passes() const {
        if (!authorize()) return false;
        return Validator::make(data_, rules(), messages()).validate().passes;
    }

    bool fails() const { return !passes(); }

    // Raw input access
    const Input &all()   const { return data_; }
    bool has(const std::string &key) const { return data_.count(key) > 0; }

    std::string input(const std::string &key,
                      const std::string &default_val = "") const {
        auto it = data_.find(key);
        return (it != data_.end()) ? it->second : default_val;
    }

    // Retrieve only the listed keys
    Input only(const std::vector<std::string> &keys) const {
        Input result;
        for (auto &k : keys) {
            auto it = data_.find(k);
            if (it != data_.end())
                result[k] = it->second;
        }
        return result;
    }

    // Retrieve all except the listed keys
    Input except(const std::vector<std::string> &keys) const {
        Input result = data_;
        for (auto &k : keys)
            result.erase(k);
        return result;
    }

    // Replace/merge input data
    void merge(const Input &extra) {
        for (auto &[k, v] : extra)
            data_[k] = v;
    }

protected:
    Input data_;
};

} // namespace caramel
