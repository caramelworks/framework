#include "app/Providers/AppServiceProvider.hpp"
#include <caramel/http.hpp>
// <<caramel-providers>>
// <</caramel-providers>>
void register_providers(caramel::Application &app) {
    app.provider<AppServiceProvider>();
    // <<caramel-provider-registrations>>
    // <</caramel-provider-registrations>>
}
