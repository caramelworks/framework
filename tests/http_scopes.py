"""Concurrent real HTTP requests receive isolated services and safe exception boundaries."""
import concurrent.futures
import pathlib
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request

cli = pathlib.Path(sys.argv[1]).resolve()
fixtures = pathlib.Path(__file__).resolve().parents[1] / "build/test-fixtures"
fixtures.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(prefix="http scopes ", dir=fixtures) as directory:
    app = pathlib.Path(directory) / "app"
    subprocess.run([cli, "new", app], check=True, stdout=subprocess.DEVNULL, timeout=10)
    (app / "routes/web.cpp").write_text(r'''
#include <caramel/http.hpp>
#include <caramel/container.hpp>
#include <atomic>
#include <chrono>
#include <stdexcept>
#include <thread>
struct State {
    static inline std::atomic<int> alive{0};
    int count = 0;
    State() { ++alive; }
    ~State() { --alive; }
};
struct Sequence { std::atomic<int> value{0}; };
struct Captive { std::shared_ptr<State> state; };
struct Message { virtual ~Message() = default; virtual std::string text() const = 0; };
struct DefaultMessage : Message { std::string text() const override { return "default"; } };
struct ControllerMessage : Message { std::string text() const override { return "controller"; } };
struct Controller {
    std::shared_ptr<caramel::Request> request;
    std::shared_ptr<State> state;
    std::shared_ptr<Message> message;
    Controller(std::shared_ptr<caramel::Request> req, std::shared_ptr<State> local,
               std::shared_ptr<Message> greeting)
        : request(std::move(req)), state(std::move(local)), message(std::move(greeting)) {}
    caramel::Response index(const caramel::Request &req) {
        if (&req != request.get() || ++state->count != 1)
            throw std::runtime_error("controller request state leaked");
        return {message->text() + req.path};
    }
    caramel::Response show(const caramel::Request &req) const { return {message->text() + req.path}; }
    caramel::Response fail(const caramel::Request &) { throw std::runtime_error("private controller detail"); }
};
void web_routes(caramel::Application& app) {
    app.services().scoped<State>();
    app.services().singleton<Sequence>();
    app.services().singleton<Message, DefaultMessage>();
    app.services().bind<Controller>(caramel::Container::inject<Controller, caramel::Request, State, Message>());
    app.services().when<Controller>().needs<Message>().give<ControllerMessage>();
    app.get("/controller", &Controller::index);
    app.get("/controller-const", &Controller::show);
    app.get("/controller-error", &Controller::fail);
    app.services().singleton<Captive>([](auto& scope) {
        return std::make_shared<Captive>(scope.template make<State>());
    });
    app.get("/scope", [](const caramel::Request& request, caramel::Container& scope) {
        auto state = scope.make<State>();
        if (++state->count != 1 || scope.make<State>() != state ||
            scope.make<caramel::Request>().get() != &request || request.path != "/scope")
            throw std::runtime_error("request state leaked");
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        return caramel::Response{std::to_string(++scope.make<Sequence>()->value)};
    });
    app.get("/error", [](const auto&, caramel::Container& scope) -> caramel::Response {
        scope.make<State>()->count = 100;
        throw std::runtime_error("private failure detail");
    });
    app.get("/captive", [](const auto&, caramel::Container& scope) {
        scope.make<State>(); // Even already-cached state cannot be injected into a singleton.
        scope.make<Captive>();
        return caramel::Response{"unsafe"};
    });
    app.get("/alive", [](const auto&) {
        return caramel::Response{std::to_string(State::alive.load())};
    });
}
''')
    subprocess.run(["cmake", "-S", app, "-B", app / "build", "-DCMAKE_BUILD_TYPE=Release"], check=True, timeout=30)
    subprocess.run(["cmake", "--build", app / "build", "--parallel", "2"], check=True, timeout=60)
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    process = subprocess.Popen([app / "build/caramel-app", "--port", str(port)], cwd=app)

    def get(path):
        try:
            with urllib.request.urlopen(f"http://127.0.0.1:{port}{path}", timeout=5) as response:
                return response.status, response.read().decode()
        except urllib.error.HTTPError as error:
            return error.code, error.read().decode()

    try:
        deadline = time.monotonic() + 10
        while True:
            try:
                assert get("/alive") == (200, "0")
                break
            except OSError:
                if process.poll() is not None or time.monotonic() >= deadline:
                    raise
                time.sleep(0.02)
        with concurrent.futures.ThreadPoolExecutor(max_workers=12) as executor:
            responses = list(executor.map(lambda _: get("/scope"), range(48)))
        assert all(status == 200 for status, _ in responses), responses
        assert sorted(int(body) for _, body in responses) == list(range(1, 49)), responses
        assert get("/alive") == (200, "0"), "Scoped instances survived request completion"
        assert get("/error") == (500, "Server Error"), "Exception escaped or leaked private details"
        assert get("/captive") == (500, "Server Error"), "Singleton retained request service"
        assert get("/alive") == (200, "0"), "Exceptional request retained scoped instances"
        assert get("/scope") == (200, "49"), "Worker failed after handler exception"
        assert get("/controller") == (200, "controller/controller")
        assert get("/controller") == (200, "controller/controller")
        assert get("/controller-const") == (200, "controller/controller-const")
        assert get("/controller-error") == (500, "Server Error")
        assert get("/alive") == (200, "0"), "Controller retained scoped services"
        assert get("/__caramel/ready")[0] == 404, "Production worker exposes development endpoint"
    finally:
        process.terminate()
        try:
            process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)
            raise
    assert process.returncode == 0
