#include "app/Providers/AppServiceProvider.hpp"
#include <caramel/http.hpp>
void register_providers(caramel::Application &app) { app.provider<AppServiceProvider>(); }
