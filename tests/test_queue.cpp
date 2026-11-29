// Tests for Stage 1: src/queue.hpp
// Build: g++ -std=c++20 -O2 -Wall -Wextra -Isrc tests/test_queue.cpp -o test_queue && ./test_queue
#include "queue.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <new>
#include <random>
#include <string>

// ---- allocation counter: every operator new after construction is a failure ----
static std::size_t g_allocs = 0;
void* operator new(std::size_t n) {
    ++g_allocs;
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

static int g_failures = 0;
#define CHECK(cond, what)                                                        \
    do {                                                                         \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, what);           \
        }                                                                        \
    } while (0)

// The worked example from the problem statement, capacity 3.
static void test_worked_example() {
    Queue<int> q(3);
    int x = -1;
    CHECK(q.empty(), "new queue is empty");
    CHECK(q.size() == 0, "new queue size 0");
    CHECK(q.capacity() == 3, "capacity 3");
    CHECK(q.push(10), "push 10");
    CHECK(q.push(20), "push 20");
    CHECK(q.push(30), "push 30");
    CHECK(q.size() == 3, "size 3 when full");
    CHECK(!q.push(40), "push 40 on full queue returns false");
    CHECK(q.size() == 3, "failed push leaves size unchanged");
    CHECK(q.pop(x) && x == 10, "pop gives 10");
    CHECK(q.push(40), "push 40 after a pop");
    CHECK(q.pop(x) && x == 20, "pop gives 20");
    CHECK(q.pop(x) && x == 30, "pop gives 30");
    CHECK(q.pop(x) && x == 40, "pop gives 40");
    x = 777;
    CHECK(!q.pop(x), "pop on empty returns false");
    CHECK(x == 777, "failed pop leaves out unchanged");
    CHECK(q.empty() && q.size() == 0, "empty again");
    CHECK(q.capacity() == 3, "capacity never changes");
}

// Capacity 1: every push fills the queue, every pop empties it.
static void test_capacity_one() {
    Queue<int> q(1);
    int x = 0;
    for (int i = 0; i < 1000; ++i) {
        CHECK(q.push(i), "cap1 push into empty");
        CHECK(!q.push(i + 1), "cap1 second push fails");
        CHECK(q.size() == 1, "cap1 size 1");
        CHECK(q.pop(x) && x == i, "cap1 pop returns the pushed value");
        CHECK(!q.pop(x), "cap1 pop on empty fails");
        CHECK(q.empty(), "cap1 empty after pop");
    }
}

// Fill to capacity, drain, repeat: exercises every wrap position.
static void test_fill_drain_cycles() {
    for (std::size_t cap : {2u, 3u, 7u, 64u, 1000u}) {
        Queue<std::uint64_t> q(cap);
        std::uint64_t next_in = 0, next_out = 0, x = 0;
        for (int round = 0; round < 50; ++round) {
            std::size_t k = 1 + (round * 7) % cap;   // partial fills at different offsets
            for (std::size_t i = 0; i < k; ++i) CHECK(q.push(next_in++), "cycle push");
            for (std::size_t i = 0; i < k; ++i) {
                CHECK(q.pop(x), "cycle pop");
                CHECK(x == next_out++, "cycle FIFO order");
            }
            for (std::size_t i = 0; i < cap; ++i) CHECK(q.push(next_in++), "cycle fill");
            CHECK(!q.push(0), "cycle push on full fails");
            CHECK(q.size() == cap, "cycle size == cap when full");
            for (std::size_t i = 0; i < cap; ++i) {
                CHECK(q.pop(x) && x == next_out++, "cycle drain order");
            }
            CHECK(q.empty(), "cycle empty after drain");
        }
    }
}

// Random push/pop against std::deque as the reference model.
static void test_random_vs_model() {
    std::mt19937_64 rng(12345);
    for (std::size_t cap : {1u, 2u, 5u, 16u, 100u}) {
        Queue<std::uint64_t> q(cap);
        std::deque<std::uint64_t> model;
        std::uint64_t x = 0;
        for (int step = 0; step < 200000; ++step) {
            if (rng() % 2) {
                std::uint64_t v = rng();
                bool ok = q.push(v);
                bool want = model.size() < cap;
                CHECK(ok == want, "random push result");
                if (want) model.push_back(v);
            } else {
                std::uint64_t before = 0xDEADBEEF;
                x = before;
                bool ok = q.pop(x);
                bool want = !model.empty();
                CHECK(ok == want, "random pop result");
                if (want) {
                    CHECK(x == model.front(), "random pop value");
                    model.pop_front();
                } else {
                    CHECK(x == before, "random failed pop leaves out unchanged");
                }
            }
            CHECK(q.size() == model.size(), "random size");
            CHECK(q.empty() == model.empty(), "random empty");
            if (g_failures > 20) return;
        }
    }
}

// Millions of operations at a small capacity: indices wrap many times.
static void test_long_run() {
    Queue<std::uint64_t> q(8);
    std::uint64_t in = 0, out = 0, x = 0;
    for (int i = 0; i < 5'000'000; ++i) {
        while (q.push(in)) ++in;
        for (int k = 0; k < 3; ++k) {
            if (!q.pop(x) || x != out++) { CHECK(false, "long run order"); return; }
        }
    }
    CHECK(in - out == q.size(), "long run size");
}

// Non-trivial element type.
static void test_strings() {
    Queue<std::string> q(2);
    std::string s;
    CHECK(q.push("alpha"), "string push");
    CHECK(q.push(std::string(100, 'b')), "string push long");
    CHECK(!q.push("gamma"), "string push on full");
    CHECK(q.pop(s) && s == "alpha", "string pop 1");
    CHECK(q.push("gamma"), "string push after pop");
    CHECK(q.pop(s) && s == std::string(100, 'b'), "string pop 2");
    CHECK(q.pop(s) && s == "gamma", "string pop 3");
    CHECK(!q.pop(s) && s == "gamma", "string pop empty");
}

// size(), capacity() and empty() must work on a const queue.
static void test_const_interface() {
    Queue<int> q(4);
    q.push(1);
    const Queue<int>& c = q;
    CHECK(c.size() == 1 && c.capacity() == 4 && !c.empty(), "const interface");
}

// No memory allocation after the constructor returns.
static void test_no_allocation() {
    Queue<std::uint64_t> q(1024);
    std::uint64_t x = 0;
    std::size_t before = g_allocs;
    for (int round = 0; round < 1000; ++round) {
        for (int i = 0; i < 1024; ++i) q.push(i);
        q.push(0);                       // push on full
        for (int i = 0; i < 1024; ++i) q.pop(x);
        q.pop(x);                        // pop on empty
        (void)q.size(); (void)q.capacity(); (void)q.empty();
    }
    CHECK(g_allocs == before, "push/pop/size/capacity/empty allocated memory");
}

int main() {
    test_worked_example();
    test_capacity_one();
    test_fill_drain_cycles();
    test_random_vs_model();
    test_long_run();
    test_strings();
    test_const_interface();
    test_no_allocation();
    if (g_failures == 0) std::printf("all tests passed\n");
    else std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
