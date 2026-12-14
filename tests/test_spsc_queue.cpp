// Tests for Stage 3: src/spsc_queue.hpp
// Normal:  g++-16 -std=c++20 -O2 -Wall -Wextra -Isrc tests/test_spsc_queue.cpp -o test_spsc_queue && ./test_spsc_queue
// TSan:    clang++ -std=c++20 -O1 -g -fsanitize=thread -DTSAN -Isrc tests/test_spsc_queue.cpp -o test_spsc_queue_tsan && ./test_spsc_queue_tsan
#include "spsc_queue.hpp"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <new>
#include <random>
#include <string>
#include <thread>
#include <type_traits>

#ifdef TSAN
static constexpr std::uint64_t N = 200'000;      // ThreadSanitizer is ~10x slower
#else
static constexpr std::uint64_t N = 5'000'000;
#endif

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"   // false positive from the malloc/free counter below
#endif

// ---------- allocation counter (counts every operator new in the program) ----------
static std::atomic<long> g_allocs{0};
void* operator new(std::size_t n) {
    ++g_allocs;
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc{};
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

static std::atomic<int> g_failures{0};
#define CHECK(cond, what)                                                        \
    do {                                                                         \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, what);           \
        }                                                                        \
    } while (0)

// ---------- compile-time rules ----------
static_assert(!std::is_copy_constructible_v<SpscQueue<int>>, "must not be copy-constructible");
static_assert(!std::is_move_constructible_v<SpscQueue<int>>, "must not be move-constructible");
static_assert(!std::is_copy_assignable_v<SpscQueue<int>>,    "must not be copy-assignable");
static_assert(!std::is_move_assignable_v<SpscQueue<int>>,    "must not be move-assignable");

// ---------- single-threaded behaviour ----------

static void test_worked_example() {
    SpscQueue<int> q(3);
    int x = -1;
    CHECK(q.empty() && q.size() == 0 && q.capacity() == 3, "fresh queue");
    CHECK(q.push(10) && q.push(20) && q.push(30), "fill");
    CHECK(!q.push(40), "push on full");
    CHECK(q.size() == 3, "size 3 when full");
    CHECK(q.pop(x) && x == 10, "pop 10");
    CHECK(q.push(40), "push after pop");
    CHECK(q.pop(x) && x == 20, "pop 20");
    CHECK(q.pop(x) && x == 30, "pop 30");
    CHECK(q.pop(x) && x == 40, "pop 40");
    x = 777;
    CHECK(!q.pop(x) && x == 777, "pop on empty leaves out unchanged");
    CHECK(q.empty(), "empty at end");
}

static void test_capacity_one() {
    SpscQueue<int> q(1);
    int x = 0;
    for (int i = 0; i < 1000; ++i) {
        CHECK(q.push(i), "cap1 push");
        CHECK(!q.push(-1), "cap1 second push fails");
        CHECK(q.size() == 1, "cap1 size 1");
        CHECK(q.pop(x) && x == i, "cap1 pop");
        CHECK(!q.pop(x), "cap1 pop on empty");
    }
}

static void test_fill_drain_cycles() {
    for (std::size_t cap : {2u, 3u, 7u, 64u}) {
        SpscQueue<int> q(cap);
        int next_in = 0, next_out = 0, x = 0;
        for (int round = 0; round < 50; ++round) {
            while (q.push(next_in)) ++next_in;
            CHECK(q.size() == cap, "full after fill");
            while (q.pop(x)) { CHECK(x == next_out, "drain order"); ++next_out; }
            CHECK(q.empty(), "empty after drain");
        }
        CHECK(next_in == next_out, "everything pushed came out");
    }
}

static void test_random_vs_model() {
    std::mt19937_64 rng(7);
    for (std::size_t cap : {1u, 2u, 5u, 64u}) {
        SpscQueue<std::uint64_t> q(cap);
        std::deque<std::uint64_t> model;
        std::uint64_t x = 0;
        for (int step = 0; step < 200000; ++step) {
            if (rng() & 1) {
                std::uint64_t v = rng();
                bool want = model.size() < cap;
                CHECK(q.push(v) == want, "random push result");
                if (want) model.push_back(v);
            } else {
                bool want = !model.empty();
                bool got = q.pop(x);
                CHECK(got == want, "random pop result");
                if (want && got) { CHECK(x == model.front(), "random pop value"); model.pop_front(); }
            }
            CHECK(q.size() == model.size(), "random size");
            CHECK(q.empty() == model.empty(), "random empty");
        }
    }
}

static void test_strings_single() {
    SpscQueue<std::string> q(2);
    std::string s;
    CHECK(q.push("hello") && q.push(std::string(100, 'x')), "string push");
    CHECK(!q.push("full"), "string push on full");
    CHECK(q.pop(s) && s == "hello", "string pop 1");
    CHECK(q.pop(s) && s == std::string(100, 'x'), "string pop 2");
    CHECK(!q.pop(s), "string pop on empty");
}

static void test_const_interface() {
    SpscQueue<int> q(4);
    q.push(1);
    const SpscQueue<int>& c = q;
    CHECK(c.capacity() == 4 && c.size() == 1 && !c.empty(), "const size/capacity/empty");
}

static void test_no_alloc_single() {
    SpscQueue<std::uint64_t> q(64);
    std::uint64_t x = 0;
    long before = g_allocs.load();
    for (int i = 0; i < 100000; ++i) {
        q.push(i); q.push(i); q.pop(x); q.pop(x);
        (void)q.size(); (void)q.empty(); (void)q.capacity();
    }
    CHECK(g_allocs.load() == before, "no allocation in push/pop/size/empty/capacity");
}

// ---------- concurrent ----------

static void test_concurrent(std::size_t cap) {
    SpscQueue<std::uint64_t> q(cap);
    std::atomic<bool> bad_size{false};
    long before = g_allocs.load();

    std::thread producer([&] {
        for (std::uint64_t i = 0; i < N; ++i) {
            while (!q.push(i)) {
                std::size_t s = q.size();                  // observed by the producer
                if (s > cap) bad_size = true;
            }
        }
    });
    std::thread consumer([&] {
        std::uint64_t expect = 0, x = 0;
        while (expect < N) {
            if (q.pop(x)) {
                if (x != expect) {
                    std::printf("FAIL cap %zu: got %llu expected %llu\n", cap,
                                (unsigned long long)x, (unsigned long long)expect);
                    ++g_failures;
                    return;
                }
                ++expect;
            } else {
                std::size_t s = q.size();                  // observed by the consumer
                if (s > cap) bad_size = true;
                (void)q.empty();
            }
        }
    });
    producer.join();
    consumer.join();
    CHECK(!bad_size, "size() stayed within [0, capacity] during concurrent use");
    CHECK(q.empty(), "empty after concurrent run");
    // std::thread creation itself may allocate; count only what exceeds that budget
    CHECK(g_allocs.load() - before <= 8, "no per-operation allocation during concurrent run");
    std::printf("  concurrent cap %-5zu  %llu items  ok\n", cap, (unsigned long long)N);
}

static void test_concurrent_strings() {
    SpscQueue<std::string> q(16);
    const std::uint64_t M = N / 10;
    std::thread producer([&] {
        for (std::uint64_t i = 0; i < M; ++i) {
            std::string v = std::to_string(i);
            while (!q.push(v)) {}
        }
    });
    std::thread consumer([&] {
        std::string x;
        for (std::uint64_t i = 0; i < M; ++i) {
            while (!q.pop(x)) {}
            if (x != std::to_string(i)) { ++g_failures; std::printf("FAIL string %llu\n", (unsigned long long)i); return; }
        }
    });
    producer.join();
    consumer.join();
    std::printf("  concurrent strings  %llu items  ok\n", (unsigned long long)M);
}

int main() {
    test_worked_example();
    test_capacity_one();
    test_fill_drain_cycles();
    test_random_vs_model();
    test_strings_single();
    test_const_interface();
    test_no_alloc_single();
    std::printf("single-threaded tests done\n");

    for (std::size_t cap : {1u, 2u, 64u, 1024u}) test_concurrent(cap);
    test_concurrent_strings();

    if (g_failures == 0) std::printf("ALL TESTS PASSED\n");
    else std::printf("%d FAILURES\n", g_failures.load());
    return g_failures == 0 ? 0 : 1;
}
