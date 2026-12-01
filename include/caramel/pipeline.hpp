#pragma once
#include <functional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace caramel {

// A fluent pipeline that passes a value through a sequence of stages.
//
// Each stage is a callable with signature:
//   Passable(Passable, std::function<Passable(Passable)> next)
//
// Usage:
//   auto result = Pipeline<std::string>{}
//       .send("hello")
//       .through(trim_stage, upper_stage)
//       .then_return();
//
// Or with a final destination:
//   auto result = Pipeline<std::string>{}
//       .send("hello")
//       .through(trim_stage)
//       .then([](std::string s) { return s + "!"; });
template <class Passable>
class Pipeline {
  public:
    using Stage = std::function<Passable(Passable, std::function<Passable(Passable)>)>;

    // Set the value to send through the pipeline.
    Pipeline &send(Passable passable) {
        passable_ = std::move(passable);
        return *this;
    }

    // Append a single stage.
    Pipeline &pipe(Stage stage) {
        if (!stage)
            throw std::invalid_argument("Pipeline stage must not be null");
        stages_.push_back(std::move(stage));
        return *this;
    }

    // Append multiple stages (variadic or initializer_list).
    Pipeline &through(std::vector<Stage> stages) {
        for (auto &s : stages)
            pipe(std::move(s));
        return *this;
    }
    template <class... Stages>
    Pipeline &through(Stages &&...stages) {
        (pipe(std::forward<Stages>(stages)), ...);
        return *this;
    }

    // Execute the pipeline and return the final value via a destination callable.
    template <class Fn>
    auto then(Fn destination) -> decltype(destination(std::declval<Passable>())) {
        return destination(run(0, std::move(passable_)));
    }

    // Execute the pipeline and return the final value directly.
    Passable then_return() {
        return run(0, std::move(passable_));
    }

  private:
    Passable run(std::size_t index, Passable value) {
        if (index >= stages_.size())
            return value;
        return stages_[index](std::move(value), [this, index](Passable v) mutable {
            return run(index + 1, std::move(v));
        });
    }

    Passable passable_{};
    std::vector<Stage> stages_;
};

} // namespace caramel
