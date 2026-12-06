// Tests for Stage 2: src/locked_queue.hpp
// Normal:  g++ -std=c++20 -O2 -Wall -Wextra -Isrc tests/test_locked_queue.cpp -o test_locked_queue && ./test_locked_queue
// TSan:    clang++ -std=c++20 -O1 -g -fsanitize=thread -DTSAN -Isrc tests/test_locked_queue.cpp -o test_locked_queue_tsan && ./test_locked_queue_tsan
#include "locked_queue.hpp"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <random>
#include <string>
#include <thread>

#ifdef TSAN
static constexpr std::uint64_t N = 200'000;      // ThreadSanitizer is ~10x slower
#else
static constexpr std::uint64_t N = 10'000'000;
#endif

static std::atomic<int> g_failures{0};
#define CHECK(cond, what)                                                        \
    do {                                                                         \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, what);           \
        }                                                                        \
    } while (0)

// ---------- single-threaded behaviour (same rules as Stage 1) ----------

static void test_worked_example_single() {
    LockedQueue<int> q(3);
    int x = -1;
    CHECK(q.empty() && q.size() == 0 && q.capacity() == 3, "fresh queue");
    CHECK(q.push(10) && q.push(20) && q.push(30), "fill");
    CHECK(!q.push(40), "push on full");
    CHECK(q.pop(x) && x == 10, "pop 10");
    CHECK(q.push(40), "push after pop");
    CHECK(q.pop(x) && x == 20, "pop 20");
    CHECK(q.pop(x) && x == 30, "pop 30");
    CHECK(q.pop(x) && x == 40, "pop 40");
    x = 777;
    CHECK(!q.pop(x) && x == 777, "pop on empty leaves out unchanged");
    CHECK(q.empty(), "empty at end");
}

static void test_random_vs_model_single() {
    std::mt19937_64 rng(7);
    for (std::size_t cap : {1u, 2u, 5u, 64u}) {
        LockedQueue<std::uint64_t> q(cap);
        std::deque<std::uint64_t> model;
        std::uint64_t x = 0;
        for (int step = 0; step < 100000; ++step) {
            if (rng() & 1) {
                std::uint64_t v = rng();
                bool want = model.size() < cap;
                CHECK(q.push(v) == want, "single random push");
                if (want) model.push_back(v);
            } else {
                bool want = !model.empty();
                CHECK(q.pop(x) == want, "single random pop");
                if (want) { CHECK(x == model.front(), "single random value"); model.pop_front(); }
            }
            CHECK(q.size() == model.size(), "single random size");
            if (g_failures > 20) return;
        }
    }
}

static void test_const_interface() {
    LockedQueue<int> q(4);
    q.push(1);
    const LockedQueue<int>& c = q;
    CHECK(c.size() == 1 && c.capacity() == 4 && !c.empty(), "const interface");
}

// ---------- one producer + one consumer, concurrently ----------

// Producer pushes 0..n-1 (retrying when full); consumer must receive exactly 0..n-1 in order.
// A third observer thread hammers size()/empty()/capacity() and checks every value is in range.
static void test_spsc_order(std::size_t cap, std::uint64_t n) {
    LockedQueue<std::uint64_t> q(cap);
    std::atomic<bool> done{false};
    std::uint64_t received = 0, out_of_order = 0, sum = 0;
    std::uint64_t full_retries = 0, empty_retries = 0;
    std::uint64_t bad_size = 0, bad_empty = 0, bad_cap = 0;

    std::thread producer([&] {
        for (std::uint64_t i = 0; i < n; ++i) {
            while (!q.push(i)) ++full_retries;
            if ((i & 4095) == 0) {                    // producer also queries the queue
                std::size_t s = q.size();
                if (s > cap) ++bad_size;
            }
        }
    });

    std::thread consumer([&] {
        std::uint64_t x = 0, expect = 0;
        while (expect < n) {
            if (q.pop(x)) {
                if (x != expect) ++out_of_order;
                sum += x;
                ++expect;
            } else {
                ++empty_retries;
                if (q.size() > cap) ++bad_size;       // consumer also queries the queue
            }
        }
        received = expect;
        done = true;
    });

    std::thread observer([&] {
        while (!done) {
            std::size_t s = q.size();
            bool e = q.empty();
            if (s > cap) ++bad_size;
            if (q.capacity() != cap) ++bad_cap;
            (void)e;
        }
        if (!q.empty()) ++bad_empty;                  // after all pops the queue must be empty
    });

    producer.join();
    consumer.join();
    observer.join();

    char what[128];
    std::snprintf(what, sizeof what, "cap %zu: received %llu of %llu", cap,
                  (unsigned long long)received, (unsigned long long)n);
    CHECK(received == n, what);
    std::snprintf(what, sizeof what, "cap %zu: %llu items out of order", cap,
                  (unsigned long long)out_of_order);
    CHECK(out_of_order == 0, what);
    CHECK(sum == n * (n - 1) / 2, "sum of received values (duplicate or lost item)");
    CHECK(bad_size == 0, "size() returned a value above capacity");
    CHECK(bad_cap == 0, "capacity() changed");
    CHECK(bad_empty == 0, "queue not empty after everything was popped");
    CHECK(q.size() == 0 && q.empty(), "final state");

    std::printf("  cap %-5zu  %llu items in order   (producer saw full %llu times, consumer saw empty %llu times)\n",
                cap, (unsigned long long)n, (unsigned long long)full_retries,
                (unsigned long long)empty_retries);
}

// Same, with std::string to make each copy non-trivial (and to let TSan see heap traffic).
static void test_spsc_strings(std::uint64_t n) {
    LockedQueue<std::string> q(16);
    std::uint64_t bad = 0;
    std::thread producer([&] {
        for (std::uint64_t i = 0; i < n; ++i) {
            std::string s = "msg-" + std::to_string(i);
            while (!q.push(s)) {}
        }
    });
    std::thread consumer([&] {
        std::string s;
        for (std::uint64_t i = 0; i < n; ) {
            if (q.pop(s)) {
                if (s != "msg-" + std::to_string(i)) ++bad;
                ++i;
            }
        }
    });
    producer.join();
    consumer.join();
    CHECK(bad == 0, "string items wrong or out of order");
    std::printf("  strings     %llu items in order\n", (unsigned long long)n);
}

int main() {
    test_worked_example_single();
    test_random_vs_model_single();
    test_const_interface();
    std::printf("single-threaded checks done\n");

    std::printf("one producer + one consumer + one observer:\n");
    test_spsc_order(1, N / 10);       // capacity 1 forces a hand-off on every item
    test_spsc_order(2, N / 2);
    test_spsc_order(64, N);
    test_spsc_order(1024, N);
    test_spsc_strings(N / 20);

    if (g_failures == 0) std::printf("all tests passed\n");
    else std::printf("%d failure(s)\n", g_failures.load());
    return g_failures ? 1 : 0;
}
