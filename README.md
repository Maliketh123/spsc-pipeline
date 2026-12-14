# spsc-pipeline

A bounded single-producer single-consumer (SPSC) queue in C++20, built in three steps and benchmarked against a mutex-based version:

| Header | What it is |
|---|---|
| `src/queue.hpp` | `Queue<T>`: single-threaded bounded FIFO ring buffer |
| `src/locked_queue.hpp` | `LockedQueue<T>`: `Queue<T>` guarded by a `std::mutex` |
| `src/spsc_queue.hpp` | `SpscQueue<T>`: lock-free queue for exactly one producer thread and one consumer thread, built on `std::atomic` |

All three share one interface:

```cpp
explicit Q(std::size_t capacity);
bool push(const T& item);   // false if full
bool pop(T& out);           // false if empty
std::size_t size() const;
std::size_t capacity() const;
bool empty() const;
```

`push` and `pop` never block: they return `false` instead of waiting. `SpscQueue` uses no locks and allocates nothing after construction.

## Using the queue

```cpp
#include "spsc_queue.hpp"
#include <thread>

SpscQueue<int> q(1024);

std::thread producer([&] {
    for (int i = 0; i < 100; ++i)
        while (!q.push(i)) {}          // retry while full
});
std::thread consumer([&] {
    int x;
    for (int i = 0; i < 100; ++i)
        while (!q.pop(x)) {}           // retry while empty
});
producer.join();
consumer.join();
```

Exactly one thread may call `push` and exactly one other thread may call `pop`.

## Building and testing

Header-only; requires C++20. Run from the repository root.

```bash
# tests
g++ -std=c++20 -O2 -Wall -Wextra -Isrc tests/test_queue.cpp        -o test_queue        && ./test_queue
g++ -std=c++20 -O2 -Wall -Wextra -Isrc tests/test_locked_queue.cpp -o test_locked_queue && ./test_locked_queue
g++ -std=c++20 -O2 -Wall -Wextra -Isrc tests/test_spsc_queue.cpp   -o test_spsc_queue   && ./test_spsc_queue

# ThreadSanitizer (use clang++ on macOS)
clang++ -std=c++20 -O1 -g -fsanitize=thread -DTSAN -Isrc tests/test_spsc_queue.cpp -o test_spsc_queue_tsan && ./test_spsc_queue_tsan

# benchmark (writes bench/results.csv)
g++ -std=c++20 -O2 -DNDEBUG -Wall -Wextra -Isrc bench/bench_queues.cpp -o bench_queues && ./bench_queues
```

The `SpscQueue` tests cover FIFO order with no loss or duplication across two threads at capacities 1 to 1024 (5 million items each), `std::string` elements, `size()` staying within `[0, capacity]` under concurrency, zero allocations after construction, and non-copyability. All pass, with no races reported by ThreadSanitizer.

## Benchmark

Two experiments, element type `std::uint64_t`:

- **Throughput.** One producer pushes `0 … N−1` (retrying while full) and one consumer pops all `N` values, checking their order. Result: `N / seconds / 10^6` (Mitems/s). `N = 50,000,000`.
- **Round trip.** Thread A pushes a value into `q1` and waits for it to come back on `q2`; thread B echoes every value from `q1` to `q2`. One value in flight at a time. Result: nanoseconds per round trip over `R = 1,000,000` round trips.

Each configuration (2 queues × 2 experiments × capacities 1, 2, 64, 1024, 65536) runs 5 times; the table reports the median and the min–max range. Timing uses `std::chrono::steady_clock` and excludes queue construction and thread start-up.

### Results

Machine: Apple M4, Ubuntu 22.04 (aarch64) virtual machine with 4 vCPUs, g++ 11.4, `-O2 -DNDEBUG`. Threads were not pinned to cores.

**Throughput (Mitems/s, higher is better)**

| Capacity | `LockedQueue` median (min–max) | `SpscQueue` median (min–max) | Ratio |
|---:|---:|---:|---:|
| 1 | 3.0 (3.0–3.3) | 7.3 (7.1–7.5) | 2.4× |
| 2 | 4.1 (4.0–4.2) | 15.9 (14.7–17.0) | 3.9× |
| 64 | 10.5 (9.5–11.2) | 31.0 (30.4–31.6) | 3.0× |
| 1024 | 14.5 (14.2–14.7) | 49.4 (48.0–53.5) | 3.4× |
| 65536 | 25.2 (24.4–27.5) | 33.7 (33.5–34.2) | 1.3× |

**Round trip (ns, lower is better)**

| Capacity | `LockedQueue` median (min–max) | `SpscQueue` median (min–max) | Ratio |
|---:|---:|---:|---:|
| 1 | 998.9 (958.2–1028.2) | 223.4 (214.3–312.8) | 4.5× |
| 2 | 983.8 (958.2–1057.2) | 219.7 (207.5–240.0) | 4.5× |
| 64 | 1050.0 (1034.8–1075.6) | 212.8 (206.5–230.6) | 4.9× |
| 1024 | 724.1 (702.0–733.4) | 202.0 (193.9–203.0) | 3.6× |
| 65536 | 877.6 (843.5–893.6) | 248.6 (232.6–290.4) | 3.5× |

Raw data: [`bench/results.csv`](bench/results.csv).

`SpscQueue` has higher throughput than `LockedQueue` at every capacity, by 2.4× to 3.9× up to capacity 1024 and by 1.3× at capacity 65536. Throughput of `SpscQueue` rises with capacity up to 1024 (49.4 Mitems/s) and falls at 65536 (33.7 Mitems/s), while `LockedQueue` keeps rising to its maximum of 25.2 Mitems/s at 65536. In the round-trip test `SpscQueue` takes 200–250 ns at every capacity, 3.5× to 4.9× less than `LockedQueue` (720–1050 ns).

### macOS note

Native macOS runs of the locked queue were much slower and much more variable. `LockedQueue` throughput at capacity 1024 measured 7.9 Mitems/s median (range 4.3–18.8) natively, against 14.5 in the Linux VM, and runs at capacities 1 and 2 did not finish in reasonable time. The likely causes are the behaviour of the macOS mutex under constant contention and macOS scheduling the threads across performance and efficiency cores, which cannot be pinned. The table above is therefore from Linux.

## Limitations

- Results come from a 4-vCPU Linux VM on a laptop; threads were not pinned to cores, and other load on the host was not controlled.
- All atomic operations in `SpscQueue` use the default `memory_order_seq_cst`; weaker orderings were not evaluated.
- Only one element type (`std::uint64_t`) was benchmarked.

## Author

Nikhil Acharya ([@Maliketh123](https://github.com/Maliketh123))

## License

MIT; see [LICENSE](LICENSE).
