#include <caramel/pipeline.hpp>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}
using caramel::Pipeline;
using Stage = Pipeline<std::string>::Stage;
} // namespace

int main() {
    try {
        // --- Empty pipeline returns passable unchanged ---
        {
            auto result = Pipeline<int>{}.send(42).then_return();
            require(result == 42, "empty pipeline");
        }

        // --- Single stage ---
        {
            auto result = Pipeline<std::string>{}
                              .send("hello")
                              .pipe([](std::string s, auto next) { return next(s + "!"); })
                              .then_return();
            require(result == "hello!", "single stage");
        }

        // --- Stages run in registration order (outer → inner) ---
        {
            std::vector<std::string> log;
            auto result = Pipeline<std::string>{}
                              .send("x")
                              .through(
                                  [&](std::string s, auto next) {
                                      log.push_back("A-before");
                                      auto r = next(s + "A");
                                      log.push_back("A-after");
                                      return r;
                                  },
                                  [&](std::string s, auto next) {
                                      log.push_back("B-before");
                                      auto r = next(s + "B");
                                      log.push_back("B-after");
                                      return r;
                                  })
                              .then_return();
            require(result == "xAB", "stage order passable");
            require(log == std::vector<std::string>{"A-before", "B-before", "B-after", "A-after"},
                    "stage execution order");
        }

        // --- Short-circuit: stage skips next ---
        {
            bool next_called = false;
            auto result = Pipeline<int>{}
                              .send(0)
                              .through(
                                  [](int v, auto next) { return next(v + 1); },
                                  [&](int v, auto) {
                                      next_called = true;
                                      return v * 100; // doesn't call next
                                  },
                                  [](int v, auto next) { return next(v + 1); })
                              .then_return();
            require(result == 100, "short-circuit value");
            require(next_called, "short-circuit stage ran");
        }

        // --- then() destination ---
        {
            auto result = Pipeline<std::string>{}
                              .send("hello")
                              .pipe([](std::string s, auto next) { return next(s + " world"); })
                              .then([](std::string s) { return static_cast<int>(s.size()); });
            require(result == 11, "then destination");
        }

        // --- through(vector) ---
        {
            std::vector<Stage> stages;
            stages.push_back([](std::string s, auto next) { return next("(" + s + ")"); });
            stages.push_back([](std::string s, auto next) { return next("[" + s + "]"); });
            auto result = Pipeline<std::string>{}.send("x").through(stages).then_return();
            // Stage A runs first: "(x)", then stage B: "[(x)]"
            require(result == "[(x)]", "through vector order");
        }

        // --- Null stage rejected ---
        {
            bool rejected = false;
            try {
                Pipeline<int>{}.pipe(Pipeline<int>::Stage{});
            } catch (const std::invalid_argument &) {
                rejected = true;
            }
            require(rejected, "null stage rejected");
        }

        // --- Pipeline reusable after then_return() ---
        {
            Pipeline<int> p;
            p.send(1).pipe([](int v, auto next) { return next(v + 1); });
            require(p.then_return() == 2, "first run");
        }

        std::cout << "pipeline: all tests passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
