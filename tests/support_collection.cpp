#include <caramel/support/collection.hpp>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}
} // namespace

int main() {
    try {
        using caramel::collect;
        using caramel::Collection;

        // Basic construction / count / empty
        {
            auto c = collect({1, 2, 3});
            require(c.count() == 3, "count");
            require(!c.empty(), "not empty");
            require(collect<int>({}).empty(), "empty");
        }

        // each
        {
            int sum = 0;
            collect({1, 2, 3}).each([&](const int &v) { sum += v; });
            require(sum == 6, "each sum");
        }

        // map
        {
            auto doubled = collect({1, 2, 3}).map([](const int &v) { return v * 2; });
            require(doubled.to_vector() == std::vector<int>{2, 4, 6}, "map");
        }

        // filter
        {
            auto evens = collect({1, 2, 3, 4, 5}).filter([](const int &v) { return v % 2 == 0; });
            require(evens.to_vector() == std::vector<int>{2, 4}, "filter");
        }

        // reject
        {
            auto odds = collect({1, 2, 3, 4}).reject([](const int &v) { return v % 2 == 0; });
            require(odds.to_vector() == std::vector<int>{1, 3}, "reject");
        }

        // reduce
        {
            int product = collect({1, 2, 3, 4}).reduce(1, [](int acc, const int &v) {
                return acc * v;
            });
            require(product == 24, "reduce product");
        }

        // sum
        {
            require(collect({1, 2, 3}).sum() == 6, "sum");
            require(collect<int>({}).sum() == 0, "sum empty");
        }

        // first / last
        {
            auto c = collect({10, 20, 30});
            require(c.first() == 10, "first");
            require(c.last() == 30, "last");
        }
        {
            auto c = collect({1, 2, 3, 4});
            require(c.first([](int v) { return v > 2; }).value() == 3, "first predicate");
            require(!c.first([](int v) { return v > 10; }).has_value(), "first predicate no match");
            require(c.last([](int v) { return v < 3; }).value() == 2, "last predicate");
        }
        {
            bool threw = false;
            try { collect<int>({}).first(); } catch (const std::out_of_range &) { threw = true; }
            require(threw, "first empty throws");
        }

        // all / any / none
        {
            require(collect({2, 4, 6}).all([](int v) { return v % 2 == 0; }), "all even");
            require(!collect({2, 3, 6}).all([](int v) { return v % 2 == 0; }), "not all even");
            require(collect({1, 3, 5}).any([](int v) { return v > 4; }), "any > 4");
            require(!collect({1, 2, 3}).any([](int v) { return v > 10; }), "none > 10");
            require(collect({1, 3, 5}).none([](int v) { return v % 2 == 0; }), "none even");
        }

        // unique
        {
            auto u = collect({1, 2, 2, 3, 1}).unique();
            require(u.to_vector() == std::vector<int>{1, 2, 3}, "unique");
        }

        // sort
        {
            auto s = collect({3, 1, 4, 1, 5}).sort();
            require(s.to_vector() == std::vector<int>{1, 1, 3, 4, 5}, "sort asc");
        }
        {
            auto s = collect({1, 2, 3}).sort([](int a, int b) { return a > b; });
            require(s.to_vector() == std::vector<int>{3, 2, 1}, "sort desc");
        }

        // reverse
        {
            auto r = collect({1, 2, 3}).reverse();
            require(r.to_vector() == std::vector<int>{3, 2, 1}, "reverse");
        }

        // take / skip
        {
            auto c = collect({1, 2, 3, 4, 5});
            require(c.take(3).to_vector() == std::vector<int>{1, 2, 3}, "take");
            require(c.take(10).count() == 5, "take more than size");
            require(c.take(0).empty(), "take 0");
            require(c.skip(2).to_vector() == std::vector<int>{3, 4, 5}, "skip");
            require(c.skip(10).empty(), "skip more than size");
        }

        // chunk
        {
            auto chunks = collect({1, 2, 3, 4, 5}).chunk(2);
            require(chunks.count() == 3, "chunk count");
            require(chunks[0].to_vector() == std::vector<int>{1, 2}, "chunk[0]");
            require(chunks[1].to_vector() == std::vector<int>{3, 4}, "chunk[1]");
            require(chunks[2].to_vector() == std::vector<int>{5}, "chunk[2] partial");
        }
        {
            bool threw = false;
            try { collect({1}).chunk(0); } catch (const std::invalid_argument &) { threw = true; }
            require(threw, "chunk 0 throws");
        }

        // concat / contains
        {
            auto a = collect({1, 2});
            auto b = collect({3, 4});
            auto c = a.concat(b);
            require(c.to_vector() == std::vector<int>{1, 2, 3, 4}, "concat");
            require(c.contains(3), "contains true");
            require(!c.contains(99), "contains false");
        }

        // pluck
        {
            struct Item { int id; std::string name; };
            auto items = collect<Item>({{1, "a"}, {2, "b"}, {3, "c"}});
            auto ids = items.pluck([](const Item &i) { return i.id; });
            require(ids.to_vector() == std::vector<int>{1, 2, 3}, "pluck ids");
        }

        // from range
        {
            std::vector<int> v{10, 20, 30};
            auto c = Collection<int>::from(v);
            require(c.count() == 3 && c[1] == 20, "from range");
        }

        // push / prepend / merge (mutating)
        {
            auto c = collect({2, 3});
            c.push(4).prepend(1);
            require(c.to_vector() == std::vector<int>{1, 2, 3, 4}, "push+prepend");
            c.merge(collect({5, 6}));
            require(c.count() == 6, "merge count");
        }

        std::cout << "support.collection: all tests passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
