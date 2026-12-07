/* Divergent chained-hash probes: hardware contexts versus the strongest
 * software schedules for memory-level parallelism.
 *
 * Every query walks its own bucket chain of dependent cold lines until it
 * finds its key. Chain lengths follow a selected distribution (same total
 * work, CV 0 .. 1.5), so the comparison isolates how each schedule copes
 * with divergence:
 *
 *   0 serial demand        plain dependent loads
 *   1 serial prefetch      hint then consume (no overlap)
 *   2 hardware stream      W resident contexts; a finished context takes the
 *                          next query from a shared counter
 *   3 group batch          classic group prefetching: W probes in lockstep,
 *                          next group starts when the whole group finishes
 *   4 AMAC                 W software slots; a finished slot refills
 *                          immediately (Kocberber et al., VLDB 2015)
 *   5 coroutine stream     C++20 coroutines, direct symmetric transfer,
 *                          finished coroutines take the next query
 *
 * All modes use the same node layout, hint primitive, shared query order,
 * per-query timestamps and correctness oracle.
 */
#include <stdint.h>
#include <stddef.h>
#include <coroutine>
#include "bp_utils.h"
#include "mt_seed.h"
#include "bp_prefetch.h"

#if BP_NUM_THREADS != 2 || BP_NUM_CONTEXTS != 10
#error "Use NUM_THREADS=2 NUM_CONTEXTS=10"
#endif

#define SIGNAL_BASE_ADDR ((volatile uint8_t *)0x00104000)
#define STACK_WORDS 256
#define MAX_WORKERS 10

extern "C" {
#include "chain_probe_data.h"
}

enum benchmark_mode {
  MODE_SERIAL_DEMAND = 0,
  MODE_SERIAL_PREFETCH = 1,
  MODE_HW_STREAM = 2,
  MODE_GROUP_BATCH = 3,
  MODE_AMAC = 4,
  MODE_CORO_STREAM = 5,
  MODE_COUNT
};

struct query_result {
  uint64_t checksum;
  uint64_t steps;
  uint64_t start;
  uint64_t end;
};

/* Patched in the unchanged ELF before release: mode | workers<<8 | set<<16. */
volatile uint64_t benchmark_config __attribute__((section(".data"))) = UINT64_MAX;

static volatile struct query_result results[CHAIN_QUERIES]
  __attribute__((aligned(4096), used));
static uint64_t stacks[MAX_WORKERS][STACK_WORDS] __attribute__((aligned(64)));

static const chain_line *pool;
static const uint32_t *heads;
static const uint64_t *targets;
static const uint32_t *lengths;
static unsigned query_count;
static unsigned workers;
static volatile unsigned next_query;
static volatile unsigned ring_next[MAX_WORKERS];
static volatile unsigned ring_prev[MAX_WORKERS];

static inline uint64_t cycles(void)
{
  uint64_t value;
  __asm__ volatile("csrr %0, 0xcc0" : "=r"(value) : : "memory");
  return value;
}

static inline void switch_to(uint64_t next)
{
  __asm__ volatile("csrw 0x800, %0" : : "r"(next) : "memory");
}

static inline void emit_marker(unsigned id)
{
  *SIGNAL_BASE_ADDR = id;
  __asm__ volatile("fence ow, ow" ::: "memory");
}

/* One node visit: both hinted words are loaded exactly once. */
static inline __attribute__((always_inline)) bool visit(
  const chain_line *&line, uint64_t target, uint64_t &checksum)
{
  uint64_t key, next;
  __asm__ volatile("ld %0, 0(%1)" : "=r"(key) : "r"(line) : "memory");
  __asm__ volatile("ld %0, 8(%1)" : "=r"(next) : "r"(line) : "memory");
  checksum += key;
  if (key == target) return true;
  line = &pool[(uint32_t)next];
  return false;
}

static inline void publish(unsigned q, uint64_t checksum, uint64_t steps,
                           uint64_t start)
{
  results[q].checksum = checksum;
  results[q].steps = steps;
  results[q].start = start;
  results[q].end = cycles();
}

/* ---------------------------------------------------------------- serial */

static __attribute__((noinline)) void serial_probe(unsigned prefetch)
{
  for (unsigned q = 0; q < query_count; ++q) {
    uint64_t start = cycles(), checksum = 0, steps = 0;
    const chain_line *line = &pool[heads[q]];
    const uint64_t target = targets[q];
    for (;;) {
      if (prefetch) bp_prefetch_r(line);
      ++steps;
      if (visit(line, target, checksum)) break;
    }
    publish(q, checksum, steps, start);
  }
}

/* ------------------------------------------------------- hardware stream */

/* Context-private argument: a0 = own context id. Each context repeatedly
 * claims the next query; before every dependent load it issues the hint and
 * hands the core to the next live context. A context that runs out of work
 * unlinks itself from the ring and is never resumed; context 0 returns once
 * it is the only live context. */
#ifdef CHAIN_DEBUG
#define DBG(id) emit_marker(id)
#else
#define DBG(id) do { } while (0)
#endif

static __attribute__((noinline, noclone, aligned(64),
                      optimize("no-unroll-loops"))) void hw_worker(uint64_t self)
{
  DBG(0xa0 + self);
  for (;;) {
    unsigned q = next_query;
    if (q >= query_count) break;
    next_query = q + 1;
    uint64_t start = cycles(), checksum = 0, steps = 0;
    const chain_line *line = &pool[heads[q]];
    const uint64_t target = targets[q];
    for (;;) {
      bp_prefetch_r(line);
      unsigned next = ring_next[self];
      if (next != self) switch_to(next);
      ++steps;
      if (visit(line, target, checksum)) break;
    }
    publish(q, checksum, steps, start);
  }
  DBG(0xb0 + self);
  if (self != 0) {
    unsigned prev = ring_prev[self], next = ring_next[self];
    ring_next[prev] = next;
    ring_prev[next] = prev;
    /* Publish the unlink before handing off. A parked context that is ever
     * resumed forwards control instead of spinning, so a stale ring pointer
     * cannot deadlock the ring. */
    __asm__ volatile("fence w, rw\n"
                     "1: csrw 0x800, %0\n"
                     "j 1b\n" : : "r"((uint64_t)next) : "memory");
  }
  while (ring_next[0] != 0) switch_to(ring_next[0]);
  DBG(0xbf);
}

static __attribute__((noinline)) void hw_stream(void)
{
  hw_worker(0);
}

/* ----------------------------------------------------------- group batch */

static __attribute__((noinline, optimize("no-unroll-loops"))) void group_batch(void)
{
  const chain_line *line[MAX_WORKERS];
  uint64_t target[MAX_WORKERS], checksum[MAX_WORKERS], steps[MAX_WORKERS];
  uint64_t start[MAX_WORKERS];
  unsigned query[MAX_WORKERS];
  bool live[MAX_WORKERS];
  for (unsigned base = 0; base < query_count; base += workers) {
    unsigned n = query_count - base < workers ? query_count - base : workers;
    for (unsigned i = 0; i < n; ++i) {
      query[i] = base + i;
      next_query = base + i + 1;
      start[i] = cycles();
      line[i] = &pool[heads[query[i]]];
      target[i] = targets[query[i]];
      checksum[i] = steps[i] = 0;
      live[i] = true;
      bp_prefetch_r(line[i]);
    }
    unsigned active = n;
    while (active) {
      for (unsigned i = 0; i < n; ++i) {
        if (!live[i]) continue;
        ++steps[i];
        if (visit(line[i], target[i], checksum[i])) {
          publish(query[i], checksum[i], steps[i], start[i]);
          live[i] = false;
          --active;
        } else {
          bp_prefetch_r(line[i]);
        }
      }
    }
  }
}

/* ------------------------------------------------------------------ AMAC */

static __attribute__((noinline, optimize("no-unroll-loops"))) void amac(void)
{
  const chain_line *line[MAX_WORKERS];
  uint64_t target[MAX_WORKERS], checksum[MAX_WORKERS], steps[MAX_WORKERS];
  uint64_t start[MAX_WORKERS];
  unsigned query[MAX_WORKERS];
  bool live[MAX_WORKERS];
  unsigned active = 0;
  for (unsigned i = 0; i < workers; ++i) {
    live[i] = false;
    unsigned q = next_query;
    if (q >= query_count) continue;
    next_query = q + 1;
    query[i] = q;
    start[i] = cycles();
    line[i] = &pool[heads[q]];
    target[i] = targets[q];
    checksum[i] = steps[i] = 0;
    live[i] = true;
    ++active;
    bp_prefetch_r(line[i]);
  }
  while (active) {
    for (unsigned i = 0; i < workers; ++i) {
      if (!live[i]) continue;
      ++steps[i];
      if (visit(line[i], target[i], checksum[i])) {
        publish(query[i], checksum[i], steps[i], start[i]);
        unsigned q = next_query;
        if (q < query_count) {
          next_query = q + 1;
          query[i] = q;
          start[i] = cycles();
          line[i] = &pool[heads[q]];
          target[i] = targets[q];
          checksum[i] = steps[i] = 0;
        } else {
          live[i] = false;
          --active;
          continue;
        }
      }
      bp_prefetch_r(line[i]);
    }
  }
}

/* ------------------------------------------------------ coroutine stream */

#define CORO_FRAME_BYTES 512
alignas(16) static uint8_t coro_frames[MAX_WORKERS][CORO_FRAME_BYTES];
static unsigned coro_frame_next;

struct probe_task {
  struct promise_type;
  using handle_type = std::coroutine_handle<promise_type>;
  struct final_transfer {
    bool await_ready() const noexcept { return false; }
    std::coroutine_handle<> await_suspend(std::coroutine_handle<>) const noexcept;
    void await_resume() const noexcept {}
  };
  struct promise_type {
    unsigned self;
    static void *operator new(size_t size)
    {
      if (size > CORO_FRAME_BYTES || coro_frame_next >= MAX_WORKERS) {
        bp_print_string((char *)"[BSG-FAIL] coroutine frame pool exhausted\n");
        bp_finish(1);
      }
      return coro_frames[coro_frame_next++];
    }
    static void operator delete(void *, size_t) noexcept {}
    probe_task get_return_object() { return probe_task{handle_type::from_promise(*this)}; }
    std::suspend_always initial_suspend() noexcept { return {}; }
    final_transfer final_suspend() noexcept { return {}; }
    void return_void() noexcept {}
    void unhandled_exception() noexcept { bp_finish(1); }
  };
  handle_type handle = nullptr;
  probe_task() = default;
  explicit probe_task(handle_type value) : handle(value) {}
  probe_task(probe_task &&other) noexcept : handle(other.handle) { other.handle = nullptr; }
  probe_task &operator=(probe_task &&other) noexcept
  {
    if (handle) handle.destroy();
    handle = other.handle;
    other.handle = nullptr;
    return *this;
  }
  void destroy()
  {
    if (handle) handle.destroy();
    handle = nullptr;
  }
};

static probe_task coro_tasks[MAX_WORKERS];
static volatile unsigned coro_after_final;

std::coroutine_handle<> probe_task::final_transfer::await_suspend(
  std::coroutine_handle<>) const noexcept
{
  unsigned next = coro_after_final;
  if (next == MAX_WORKERS) return std::noop_coroutine();
  return coro_tasks[next].handle;
}

struct hint_and_transfer {
  const chain_line *line;
  unsigned self;
  bool await_ready() const noexcept { return false; }
  void await_resume() const noexcept {}
  std::coroutine_handle<> await_suspend(std::coroutine_handle<> current) const
  {
    bp_prefetch_r(line);
    unsigned next = ring_next[self];
    if (next == self) return current;
    return coro_tasks[next].handle;
  }
};

static probe_task coro_probe(unsigned self)
{
  for (;;) {
    unsigned q = next_query;
    if (q >= query_count) break;
    next_query = q + 1;
    uint64_t start = cycles(), checksum = 0, steps = 0;
    const chain_line *line = &pool[heads[q]];
    const uint64_t target = targets[q];
    for (;;) {
      co_await hint_and_transfer{line, self};
      ++steps;
      if (visit(line, target, checksum)) break;
    }
    publish(q, checksum, steps, start);
  }
  unsigned prev = ring_prev[self], next = ring_next[self];
  if (next == self) {
    coro_after_final = MAX_WORKERS;
  } else {
    ring_next[prev] = next;
    ring_prev[next] = prev;
    coro_after_final = next;
  }
}

static __attribute__((noinline)) void coro_stream(void)
{
  coro_tasks[0].handle.resume();
}

static void destroy_coroutines(void)
{
  for (unsigned i = 0; i < MAX_WORKERS; ++i) coro_tasks[i].destroy();
  coro_frame_next = 0;
}

/* ------------------------------------------------------------- harness */

static void select_dataset(int set)
{
  switch (set) {
#define CASE(n) case n: pool = chain_pool_##n; heads = chain_heads_##n; \
    targets = chain_targets_##n; lengths = chain_lengths_##n; \
    query_count = CHAIN_QUERIES; break;
    CASE(0) CASE(1) CASE(2) CASE(3)
#undef CASE
  default:
    pool = chain_pool_warm; heads = chain_heads_warm;
    targets = chain_targets_warm; lengths = chain_lengths_warm;
    query_count = CHAIN_WARM_QUERIES;
  }
}

static void prepare(unsigned mode)
{
  destroy_coroutines();
  for (unsigned q = 0; q < CHAIN_QUERIES; ++q) {
    results[q].checksum = results[q].steps = 0;
    results[q].start = results[q].end = 0;
  }
  /* The request queue (head line, target key, expected length per query) is
   * hot in a real service. Touch it before the window so every schedule pays
   * only for the cold chain nodes, never for ~3k-cycle demand misses on
   * per-query metadata. The chain pool itself stays cold. */
  {
    volatile uint64_t sink = 0;
    for (unsigned q = 0; q < query_count; ++q)
      sink += heads[q] + targets[q] + lengths[q];
    (void)sink;
    /* Worker stacks: software schedules keep their state on the warm main
     * stack or in frames written during creation, so warm the top of each
     * hardware context's stack the same way. */
    for (unsigned i = 0; i < MAX_WORKERS; ++i)
      for (unsigned w = STACK_WORDS - 64; w < STACK_WORDS; w += 8)
        stacks[i][w] = 0;
  }
  next_query = 0;
  for (unsigned i = 0; i < workers; ++i) {
    ring_next[i] = (i + 1) % workers;
    ring_prev[i] = (i + workers - 1) % workers;
  }
  if (mode == MODE_HW_STREAM) {
    for (unsigned i = 1; i < workers; ++i) {
      uint64_t gp_value;
      __asm__ volatile("mv %0, gp" : "=r"(gp_value));
      seed_reg(i, 3, gp_value);
      seed_reg(i, 2, (uint64_t)&stacks[i][STACK_WORDS]);
      seed_reg(i, 10, i);
      seed_npc(i, (uint64_t)hw_worker);
    }
  } else if (mode == MODE_CORO_STREAM) {
    for (unsigned i = 0; i < workers; ++i) coro_tasks[i] = coro_probe(i);
  }
  __asm__ volatile("fence rw, rw" ::: "memory");
}

typedef void (*operation_fn)(void);

static void serial_demand_op(void) { serial_probe(0); }
static void serial_prefetch_op(void) { serial_probe(1); }

static operation_fn select_operation(unsigned mode)
{
  switch (mode) {
  case MODE_SERIAL_DEMAND: return serial_demand_op;
  case MODE_SERIAL_PREFETCH: return serial_prefetch_op;
  case MODE_HW_STREAM: return hw_stream;
  case MODE_GROUP_BATCH: return group_batch;
  case MODE_AMAC: return amac;
  default: return coro_stream;
  }
}

extern "C" __attribute__((noinline, noclone, aligned(64))) uint64_t run_window(
  operation_fn operation, unsigned begin_marker, unsigned end_marker)
{
  emit_marker(begin_marker);
  uint64_t begin = cycles();
  operation();
  uint64_t end = cycles();
  emit_marker(end_marker);
  return end - begin;
}

static void check_results(void)
{
  for (unsigned q = 0; q < query_count; ++q) {
    uint64_t checksum = 0, steps = 0;
    const chain_line *line = &pool[heads[q]];
    for (;;) {
      ++steps;
      checksum += line->key;
      if (line->key == targets[q]) break;
      line = &pool[(uint32_t)line->next];
    }
    if (results[q].steps != steps || results[q].checksum != checksum
        || steps != lengths[q] || results[q].end < results[q].start) {
      bp_print_string((char *)"[BSG-FAIL] chain probe result mismatch q=");
      bp_hprint_uint64(q);
      bp_print_string((char *)"\n");
      bp_finish(1);
    }
  }
}

static void sort64(uint64_t *v, unsigned n)
{
  for (unsigned i = 1; i < n; ++i) {
    uint64_t x = v[i];
    unsigned j = i;
    while (j && v[j - 1] > x) { v[j] = v[j - 1]; --j; }
    v[j] = x;
  }
}

int main(void)
{
  uint64_t config = benchmark_config;
  unsigned mode = config & 0xff;
  workers = (config >> 8) & 0xff;
  unsigned set = (config >> 16) & 0xff;
  if (!workers) workers = 8;
  if (mode >= MODE_COUNT || workers < 2 || workers > MAX_WORKERS
      || set >= CHAIN_DATASETS) {
    bp_print_string((char *)"[BSG-FAIL] chain probe config invalid\n");
    bp_finish(1);
  }

  emit_marker(0x8f);
  /* Identical instruction/predictor history for every mode. */
  select_dataset(-1);
  for (unsigned m = 0; m < MODE_COUNT; ++m) {
    prepare(m);
    run_window(select_operation(m), 0x90 + m, 0x80 + m);
    destroy_coroutines();
    check_results();
  }

  select_dataset(set);
  prepare(mode);
  uint64_t total = run_window(select_operation(mode), 0x60 + mode, 0x70 + mode);
  destroy_coroutines();
  check_results();

  static uint64_t latency[CHAIN_QUERIES];
  uint64_t sum = 0, checksum = 0, first = UINT64_MAX, last = 0;
  for (unsigned q = 0; q < query_count; ++q) {
    latency[q] = results[q].end - results[q].start;
    sum += latency[q];
    checksum += results[q].checksum;
    if (results[q].start < first) first = results[q].start;
    if (results[q].end > last) last = results[q].end;
  }
  sort64(latency, query_count);

  bp_print_string("Benchmark: CHAIN_PROBE mode="); bp_hprint_uint64(mode);
  bp_print_string(" workers="); bp_hprint_uint64(workers);
  bp_print_string(" set="); bp_hprint_uint64(set);
  bp_print_string(" queries="); bp_hprint_uint64(query_count);
  bp_print_string(" cycles="); bp_hprint_uint64(total);
  bp_print_string(" lat_mean="); bp_hprint_uint64(sum / query_count);
  bp_print_string(" lat_p50="); bp_hprint_uint64(latency[query_count / 2]);
  bp_print_string(" lat_p90="); bp_hprint_uint64(latency[(query_count * 9) / 10]);
  bp_print_string(" lat_max="); bp_hprint_uint64(latency[query_count - 1]);
  bp_print_string(" checksum="); bp_hprint_uint64(checksum);
  bp_print_string("\n[BSG-PASS] chain probe streams\n");
  bp_finish(0);
  return 0;
}
