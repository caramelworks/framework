// tests/support_collection2.cpp — extended Collection tests (new methods)
#include <caramel/support/collection.hpp>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
void require(bool condition, const char *msg) {
    if (!condition)
        throw std::runtime_error(msg);
}
} // namespace

int main() {
    try {
        using caramel::collect;
        using caramel::Collection;
        using caramel::flatten;

        // --- diff ---
        {
            auto d = collect({1, 2, 3, 4}).diff(collect({2, 4}));
            require(d.count() == 2, "diff count");
            require(d[0] == 1 && d[1] == 3, "diff values");
        }

        // --- diff empty result ---
        {
            auto d = collect({1, 2}).diff(collect({1, 2}));
            require(d.empty(), "diff empty");
        }

        // --- intersect ---
        {
            auto i = collect({1, 2, 3, 4}).intersect(collect({2, 4, 6}));
            require(i.count() == 2, "intersect count");
            require(i[0] == 2 && i[1] == 4, "intersect values");
        }

        // --- key_by ---
        {
            auto m = collect<std::string>({"a", "bb", "ccc"})
                         .key_by([](const std::string &s) { return s.size(); });
            require(m.at(1) == "a", "key_by 1");
            require(m.at(2) == "bb", "key_by 2");
            require(m.at(3) == "ccc", "key_by 3");
        }

        // --- count_by ---
        {
            auto cb = collect<std::string>({"a", "bb", "a", "ccc"})
                          .count_by([](const std::string &s) { return s.size(); });
            require(cb.at(1) == 2, "count_by size 1 → 2");
            require(cb.at(2) == 1, "count_by size 2 → 1");
            require(cb.at(3) == 1, "count_by size 3 → 1");
        }

        // --- flat_map ---
        {
            auto flat = collect({1, 2, 3}).flat_map([](int x) {
                return collect({x, x * 10});
            });
            require(flat.count() == 6, "flat_map count");
            require(flat[0] == 1 && flat[1] == 10, "flat_map first pair");
            require(flat[4] == 3 && flat[5] == 30, "flat_map last pair");
        }

        // --- zip ---
        {
            auto z = collect({1, 2, 3}).zip(collect({'a', 'b', 'c'}));
            require(z.count() == 3, "zip count");
            require(z[0].first == 1 && z[0].second == 'a', "zip[0]");
            require(z[2].first == 3 && z[2].second == 'c', "zip[2]");
        }

        // --- zip stops at shorter ---
        {
            auto z = collect({1, 2, 3}).zip(collect({10, 20}));
            require(z.count() == 2, "zip truncates to shorter");
        }

        // --- avg ---
        {
            double a = collect({1.0, 2.0, 3.0}).avg();
            require(a == 2.0, "avg");
        }

        // --- avg empty throws ---
        {
            bool threw = false;
            try { collect<double>({}).avg(); } catch (const std::runtime_error &) { threw = true; }
            require(threw, "avg empty throws");
        }

        // --- min / max ---
        {
            require(collect({3, 1, 2}).min() == 1, "min");
            require(collect({3, 1, 2}).max() == 3, "max");
        }

        // --- min / max empty throws ---
        {
            bool t1 = false, t2 = false;
            try { collect<int>({}).min(); } catch (const std::runtime_error &) { t1 = true; }
            try { collect<int>({}).max(); } catch (const std::runtime_error &) { t2 = true; }
            require(t1, "min empty throws");
            require(t2, "max empty throws");
        }

        // --- sole (single element) ---
        {
            require(collect({42}).sole() == 42, "sole single");
        }

        // --- sole throws if empty or multi ---
        {
            bool t1 = false, t2 = false;
            try { collect<int>({}).sole(); } catch (const std::runtime_error &) { t1 = true; }
            try { collect({1, 2}).sole(); } catch (const std::runtime_error &) { t2 = true; }
            require(t1, "sole empty throws");
            require(t2, "sole multi throws");
        }

        // --- sole(predicate) ---
        {
            require(collect({1, 2, 3}).sole([](int x){ return x == 2; }) == 2, "sole predicate");
        }

        // --- times ---
        {
            auto t = Collection<int>::times(4, [](std::size_t i) {
                return static_cast<int>((i + 1) * 10);
            });
            require(t.count() == 4, "times count");
            require(t[0] == 10 && t[3] == 40, "times values");
        }

        // --- tap ---
        {
            int calls = 0;
            auto c = collect({1, 2, 3});
            c.tap([&calls](const Collection<int> &) { ++calls; });
            require(calls == 1, "tap called once");
            require(c.count() == 3, "tap does not mutate");
        }

        // --- pipe ---
        {
            auto sz = collect({1, 2, 3}).pipe([](const Collection<int> &c) {
                return c.count();
            });
            require(sz == 3, "pipe returns fn result");
        }

        // --- flatten ---
        {
            auto nested = collect({collect({1, 2}), collect({3, 4})});
            auto flat = flatten(nested);
            require(flat.count() == 4, "flatten count");
            require(flat[0] == 1 && flat[3] == 4, "flatten values");
        }

        std::cout << "support.collection2: all tests passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "FAILED: " << e.what() << '\n';
        return 1;
    }
}
