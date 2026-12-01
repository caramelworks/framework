#pragma once
// caramel/http/resource.hpp — API Resources (Laravel JsonResource equivalent)
//
// Transforms model data into consistent JSON API responses.
//
// Usage:
//   struct UserResource : JsonResource<UserResource> {
//     using JsonResource::JsonResource;
//     json::JsonValue to_array() const {
//       return json::JsonObject{
//         {"id",    model.id()},
//         {"name",  model.string("name")},
//         {"email", model.string("email")},
//       };
//     }
//   };
//
//   // Single resource:
//   auto res = UserResource{user}.to_response();
//
//   // Collection:
//   auto res = UserResource::collection(users).to_response();
//
// ResourceCollection wraps items in {"data": [...]} mirroring Laravel's
// default resource collection format.

#include <caramel/http.hpp>
#include <caramel/support/json.hpp>
#include <string>
#include <vector>

namespace caramel {

// ---------------------------------------------------------------------------
// ResourceCollection — wraps a vector of resources under "data" key
// ---------------------------------------------------------------------------
template<typename Resource>
class ResourceCollection {
  public:
    explicit ResourceCollection(std::vector<Resource> items)
        : items_(std::move(items)) {}

    json::JsonValue to_json() const {
        json::JsonArray arr;
        arr.reserve(items_.size());
        for (const auto &item : items_)
            arr.push_back(item.to_array());
        return json::JsonObject{{"data", json::JsonValue{std::move(arr)}}};
    }

    Response to_response(int status = 200) const {
        return Response::json(json::serialize(to_json()), status);
    }

  private:
    std::vector<Resource> items_;
};

// ---------------------------------------------------------------------------
// JsonResource<Derived> — CRTP base for single-model API resources
//
// Derived must implement:
//   json::JsonValue to_array() const;
//
// Derived may also expose its wrapped model via the public `model` member.
// ---------------------------------------------------------------------------
template<typename Derived>
class JsonResource {
  public:
    // Convert this resource to a JSON response (wraps to_array() in {"data":…})
    Response to_response(int status = 200) const {
        json::JsonObject root;
        root["data"] = derived().to_array();
        return Response::json(json::serialize(json::JsonValue{std::move(root)}), status);
    }

    // Convert to a bare JSON value (the array itself, no "data" wrapper).
    // Useful when embedding inside a larger JSON structure.
    json::JsonValue to_json() const { return derived().to_array(); }

    // Build a collection of this resource type from a vector of models.
    template<typename ModelCollection>
    static ResourceCollection<Derived> collection(ModelCollection &&models) {
        std::vector<Derived> resources;
        resources.reserve(std::size(models));
        for (auto &&m : models)
            resources.emplace_back(std::forward<decltype(m)>(m));
        return ResourceCollection<Derived>{std::move(resources)};
    }

  private:
    const Derived &derived() const { return *static_cast<const Derived*>(this); }
};

} // namespace caramel
