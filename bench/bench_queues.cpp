// Stage 4 benchmark: LockedQueue vs SpscQueue
// Build: g++-16 -std=c++20 -O2 -DNDEBUG -Wall -Wextra -Isrc bench/bench_queues.cpp -o bench_queues
// Run from the repo root:  ./bench_queues        (writes bench/results.csv)
#include "locked_queue.hpp"
#include "spsc_queue.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using Clock = std::chrono::steady_clock;
using u64 = std::uint64_t;

static constexpr u64 N = 50'000'000;   // items per throughput run
static constexpr u64 R = 1'000'000;    // round trips per latency run
static constexpr int RUNS = 5;

[[noreturn]] static void fail(const char* what, u64 got, u64 expected) {
    std::fprintf(stderr, "CORRECTNESS ERROR (%s): got %llu expected %llu\n", what,
                 (unsigned long long)got, (unsigned long long)expected);
    std::exit(1);
}

// One throughput run. Returns Mitems/s.
template <class Q>
static double throughput_once(std::size_t cap) {
    Q q(cap);
    std::atomic<int> ready{0};
    std::atomic<bool> go{false};
    Clock::time_point end;

    std::thread producer([&] {
        ready.fetch_add(1);
        while (!go.load(std::memory_order_acquire)) {}
        for (u64 v = 0; v < N; ++v)
            while (!q.push(v)) {}
    });
    std::thread consumer([&] {
        ready.fetch_add(1);
        while (!go.load(std::memory_order_acquire)) {}
        u64 x = 0;
        for (u64 k = 0; k < N; ++k) {
            while (!q.pop(x)) {}
            if (x != k) fail("throughput order", x, k);
        }
        end = Clock::now();
    });

    while (ready.load() != 2) {}          // both threads created and waiting
    auto start = Clock::now();
    go.store(true, std::memory_order_release);
    producer.join();
    consumer.join();

    double secs = std::chrono::duration<double>(end - start).count();
    return static_cast<double>(N) / secs / 1'000'000.0;
}

// One round-trip run. Returns ns per round trip.
template <class Q>
static double roundtrip_once(std::size_t cap) {
    Q q1(cap), q2(cap);
    std::atomic<int> ready{0};
    std::atomic<bool> go{false};
    Clock::time_point end;

    std::thread a([&] {
        ready.fetch_add(1);
        while (!go.load(std::memory_order_acquire)) {}
        u64 w = 0;
        for (u64 v = 0; v < R; ++v) {
            while (!q1.push(v)) {}
            while (!q2.pop(w)) {}
            if (w != v) fail("roundtrip echo", w, v);
        }
        end = Clock::now();
    });
    std::thread b([&] {
        ready.fetch_add(1);
        while (!go.load(std::memory_order_acquire)) {}
        u64 x = 0;
        for (u64 i = 0; i < R; ++i) {
            while (!q1.pop(x)) {}
            while (!q2.push(x)) {}
        }
    });

    while (ready.load() != 2) {}
    auto start = Clock::now();
    go.store(true, std::memory_order_release);
    a.join();
    b.join();

    double secs = std::chrono::duration<double>(end - start).count();
    return secs / static_cast<double>(R) * 1'000'000'000.0;
}

struct Stats { double median, min, max; };

static Stats summarize(std::array<double, RUNS> v) {
    std::sort(v.begin(), v.end());
    return {v[RUNS / 2], v.front(), v.back()};
}

// Optional: BENCH_ONLY="queue,experiment,capacity" runs just that one configuration
// (used to split a long run into pieces); the normal run takes no input.
static const char* g_only = nullptr;

template <class Q>
static void run_queue(const char* name, std::ostream& csv) {
    constexpr std::array<std::size_t, 5> caps{1, 2, 64, 1024, 65536};
    for (const char* exp : {"throughput", "roundtrip"}) {
        bool tp = std::string(exp) == "throughput";
        for (std::size_t cap : caps) {
            if (g_only && std::string(g_only) != std::string(name) + "," + exp + "," + std::to_string(cap))
                continue;
            std::array<double, RUNS> r{};
            for (int i = 0; i < RUNS; ++i)
                r[i] = tp ? throughput_once<Q>(cap) : roundtrip_once<Q>(cap);
            Stats s = summarize(r);
            std::ostringstream line;
            line << std::fixed << std::setprecision(1)
                 << name << ',' << exp << ',' << cap << ','
                 << s.median << ',' << s.min << ',' << s.max << ','
                 << (tp ? "Mitems/s" : "ns") << '\n';
            std::cout << line.str() << std::flush;
            csv << line.str();
        }
    }
}

int main() {
    g_only = std::getenv("BENCH_ONLY");
    std::ofstream csv(g_only ? "/dev/null" : "bench/results.csv");
    if (!csv) {
        std::fprintf(stderr, "cannot open bench/results.csv (run from the repo root)\n");
        return 1;
    }
    const char* header = "queue,experiment,capacity,median,min,max,unit\n";
    std::cout << header;
    csv << header;

    run_queue<LockedQueue<u64>>("locked", csv);
    run_queue<SpscQueue<u64>>("spsc", csv);
    return 0;
}
