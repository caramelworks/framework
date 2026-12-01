// tests/support_conditionable.cpp — unit tests for Conditionable<> and Macroable<>
#include <caramel/support/collection.hpp>
#include <caramel/support/conditionable.hpp>
#include <caramel/support/macroable.hpp>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
void require(bool condition, const char *msg) {
    if (!condition)
        throw std::runtime_error(msg);
}
} // namespace

// A simple builder class using the Conditionable mixin.
struct Builder : caramel::Conditionable<Builder> {
    int value{0};
    Builder &set(int v) { value = v; return *this; }
};

// A class using the Macroable mixin.
struct Widget : caramel::Macroable<Widget> {
    std::string label;
};

int main() {
    try {
        // --- Conditionable::when (true) ---
        {
            Builder b;
            b.when(true, [](Builder &x){ x.set(42); });
            require(b.value == 42, "when true executes fn");
        }

        // --- Conditionable::when (false) ---
        {
            Builder b;
            b.when(false, [](Builder &x){ x.set(99); });
            require(b.value == 0, "when false skips fn");
        }

        // --- Conditionable::unless (false → executes) ---
        {
            Builder b;
            b.unless(false, [](Builder &x){ x.set(7); });
            require(b.value == 7, "unless false executes fn");
        }

        // --- Conditionable::unless (true → skips) ---
        {
            Builder b;
            b.unless(true, [](Builder &x){ x.set(99); });
            require(b.value == 0, "unless true skips fn");
        }

        // --- Method chaining ---
        {
            Builder b;
            b.when(true, [](Builder &x){ x.set(1); })
             .unless(false, [](Builder &x){ x.value += 10; });
            require(b.value == 11, "chaining when+unless");
        }

        // --- Collection::when ---
        {
            auto c = caramel::collect({1, 2, 3});
            c.when(true, [](auto &col){ col.push(4); });
            require(c.count() == 4, "collection when true appends");
            c.when(false, [](auto &col){ col.push(99); });
            require(c.count() == 4, "collection when false skips");
        }

        // --- Collection::unless ---
        {
            auto c = caramel::collect({1, 2, 3});
            c.unless(false, [](auto &col){ col.push(4); });
            require(c.count() == 4, "collection unless false appends");
        }

        // --- Macroable::macro / has_macro / call ---
        {
            Widget::flush_macros();
            require(!Widget::has_macro("stamp"), "no macro before register");
            Widget::macro("stamp", [](Widget &w){ w.label = "stamped"; });
            require(Widget::has_macro("stamp"), "macro registered");
            Widget w;
            w.call("stamp");
            require(w.label == "stamped", "macro called correctly");
        }

        // --- Macroable::call unknown throws ---
        {
            Widget::flush_macros();
            Widget w;
            bool threw = false;
            try { w.call("nonexistent"); } catch (const std::runtime_error &) { threw = true; }
            require(threw, "unknown macro throws");
        }

        // --- Macroable: overwrite macro ---
        {
            Widget::flush_macros();
            Widget::macro("tag", [](Widget &w){ w.label = "v1"; });
            Widget::macro("tag", [](Widget &w){ w.label = "v2"; });
            Widget w;
            w.call("tag");
            require(w.label == "v2", "macro overwrite");
        }

        // --- Macroable: multiple macros independent ---
        {
            Widget::flush_macros();
            Widget::macro("a", [](Widget &w){ w.label += "A"; });
            Widget::macro("b", [](Widget &w){ w.label += "B"; });
            Widget w;
            w.call("a"); w.call("b");
            require(w.label == "AB", "two independent macros");
        }

        std::cout << "support.conditionable+macroable: all tests passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAILED: " << e.what() << '\n';
        return 1;
    }
}
