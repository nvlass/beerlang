# Beerlang Implementation Progress

**Last Updated:** 2026-12-12

## Current Status

### All Phases Complete — Feature-Rich Language Runtime

Beerlang is a fully functional Clojure-dialect with a stack-based VM, cooperative multitasking, async I/O, actor system, and comprehensive standard library. The language supports interactive REPL-driven development, project tooling, and library distribution.

**Test suite: all passing (100% pass rate)**
- 330 unit tests (26 suites)
- 778 REPL smoke tests (782 in a CFFI build)

**Milestones achieved:**
- Phase 1: Foundation (types, memory, VM core)
- Phase 2: Collections (cons, vector, hashmap)
- Phase 3: Functions & Calls (closures, tail calls)
- Phase 4: Reader (S-expressions, buffered I/O)
- Phase 5: Compiler (all core special forms)
- Phase 6: REPL v1 (native functions, interactive development)
- Phase 7: Macro system, stdlib, exception handling
- Phase 8: I/O Phase 1 (streams, file I/O, string functions)
- Phase 9: Namespace system (`beer.core`, `ns`, `require`, `:as` aliases)
- Phase 10: Cooperative multitasking (tasks, scheduler, channels), `finally` in try/catch
- Phase 11: Float (double) type — immediate values, mixed arithmetic
- Phase 12: Callable non-functions (IFn-like dispatch), stdlib additions
- Phase 13: Async I/O reactor (kqueue/epoll), non-blocking streams
- Phase 14: TCP sockets, `beer.tcp` namespace
- Phase 15: JSON parser/emitter, HTTP server library
- Phase 16: Project tooling (`beer` CLI, `beer.test`, `beer.shell`)
- Phase 17: Tar-based library distribution, `BEERPATH`
- Phase 18: Bytecode metaprogramming (`asm`/`disasm`)
- Phase 19: `eval`, `keyword`/`name` natives, REPL refactor
- Phase 20: Immortal function templates (refcount safety)
- Phase 21: `task-watch` — task completion monitoring
- Phase 22: `beer.hive` — local actor system with mailbox-based messaging
- Phase 23: Atoms — mutable reference type with CAS
- Phase 24: Docstrings & metadata for vars and functions
- Phase 25: Distributed `beer.hive` — two-node TCP actor messaging with HMAC-SHA256 auth
- Phase 26: `ByteBuffer` type — mutable binary buffer with NIO-style cursor, `beer.bytes` namespace
- Phase 27: Persistent vectors — 32-way trie + tail, O(1) clone, `assoc`/`pop`/`peek`/`subvec` on vectors; `lib/core.beer` list builders O(n²) → O(n)
- Phase 28: Sets (`#{...}`, `hash-set`, `set`, `disj`, callable sets) on the HAMT; `str`/`println` render collections like Clojure

## Completed Components

### Core Infrastructure
- **Tagged Union Values**: 16-byte tagged union struct (TAG_NIL, TAG_TRUE, TAG_FALSE, TAG_FIXNUM, TAG_FLOAT, TAG_CHAR, TAG_OBJECT)
- **Memory Management**: Reference counting with type-specific destructors, immortal objects
- **Object System**: Unified header (type, refcount, size, meta)
- **Leak Debugging**: `--dump-leaks` flag via `make track-leaks` build (`BEER_TRACK_ALLOCS`)

### Types
- **Fixnum**: 64-bit signed immediate values
- **Float**: 64-bit double immediate values (TAG_FLOAT), `%g` formatting
- **Bigint**: Arbitrary precision via mini-GMP, auto-promotion from fixnum
- **String**: Immutable UTF-8 with FNV-1a hash caching
- **Symbol/Keyword**: Interned with O(1) equality
- **Cons/List**: Traditional pairs with rich API (map, filter, fold)
- **Vector**: Persistent vector (Clojure-style 32-way trie + tail) with structural sharing; O(log32 N) persistent update, O(1) clone, amortized O(1) C-side building
- **HashMap**: HAMT (Hash Array Mapped Trie) with structural sharing
- **Set**: Persistent set wrapping the HAMT (element → itself); callable, order-independent equality and hashing
- **Atom**: Mutable reference type with `swap!`, `reset!`, `compare-and-set!`
- **StringBuilder**: Growable mutable UTF-8 buffer (`str/builder`, `str/append!`, `(str b)`); appends format like `str`, amortized O(1)
- **ByteBuffer**: Mutable, non-UTF8-validated binary buffer with NIO-style position/limit cursor; endian-explicit u8-u64/i8-i64 accessors, bulk fill!/copy!/blit, DMA-friendly raw address access (`beer.bytes` namespace). Driven by beeros driver work — see `docs/beerlang-bytebuffer.md` in the beeros repo

### Reader
- All Clojure literal types (numbers, strings, symbols, keywords, collections)
- Buffered file input (4KB chunks)
- Quote, quasiquote, unquote, unquote-splicing, deref (`@`), var-quote (`#'`)
- Anonymous fn reader macro (`#(+ % %2)`)
- Line/column error reporting

### Compiler
- **Special forms**: `quote`, `if`, `do`, `def`, `fn`, `let*`, `loop`, `recur`, `try`/`catch`/`finally`, `throw`, `spawn`, `yield`, `await`, `defmacro`
- **Closures**: Free variable detection, `OP_MAKE_CLOSURE`, nested capture propagation
- **Tail calls**: Detected at compile time, emits `OP_TAIL_CALL`
- **Loop/recur**: Compile-time tail position + arity validation
- **ENTER patching**: Correct local allocation even with inner `let` bindings
- **Defmacro docstrings**: Optional string after name, emits `alter-meta!` bytecode

### Virtual Machine
- Stack-based bytecode interpreter (30+ opcodes)
- Call frames with context switching (caller code/constants saved/restored)
- Self-contained function objects (carry their own bytecode/constants pointers)
- Automatic bigint promotion on overflow
- Callable non-functions: keywords, maps, vectors in head position (IFn-like)
- Immortal function templates (`REFCOUNT_IMMORTAL`) for shared constants
- LOAD_VAR cache: (home ns, symbol) → `Var*`, invalidated by `namespace_generation`
  (bumped on var/refer/alias create or remove). With cached `beer.core` and
  per-function home ns, an empty `loop` iteration went 946 → 245 ns
- Trace/debug logging gated on a global level (no `ulog_log` call per opcode)
- Bytecode verifier (`src/vm/verify.c`): all code is verified before it runs
  (`asm`, and loaded units on first run), so release builds skip
  per-instruction opcode/operand/end-of-code/constant checks; debug builds
  keep them and the per-opcode trace
- `make bench`: micro-benchmark set (`tests/integration/benchmarks/run.beer`, `beer.bench` runner) with a "vs previous run" column; `nano-time`, `current-time-millis`, `time`
- Strings: O(1) char indexing when the string is pure ASCII

### REPL & Runtime
- Read-Eval-Print loop with compilation
- Namespace/Var system for global bindings
- Script mode (`beer file.beer`) and REPL mode
- **Native functions**:
  - Arithmetic: `+`, `-`, `*`, `/` (all variadic, float-aware), `mod`, `rem`, `quot`
  - Comparison: `=`, `<`, `>`, `<=`, `>=` (all variadic, pairwise, mixed numeric types)
  - Collections: `list`, `vector`, `hash-map`, `cons`, `first`, `rest`, `nth`, `count`, `conj`, `empty?`, `get`, `assoc`, `dissoc`, `keys`, `vals`, `contains?`, `concat`, `reduce-kv`
  - Type predicates: `nil?`, `number?`, `string?`, `symbol?`, `keyword?`, `list?`, `vector?`, `map?`, `fn?`, `float?`, `int?`, `char?`, `atom?`
  - Type coercion: `float`, `int`, `keyword`, `name`, `symbol`
  - Utility: `not`, `str`, `type`, `apply`, `gensym`, `eval`, `read-string`, `pr-str`, `prn`
  - I/O: `println`, `print`, `open`, `close`, `read-line`, `read-bytes`, `write`, `flush`, `slurp`, `spit`
  - Concurrency: `chan`, `>!`, `<!`, `close!`, `task?`, `channel?`, `task-watch`
  - Atoms: `atom`, `deref`, `reset!`, `swap!`, `compare-and-set!`
  - Metadata: `meta`, `with-meta`, `alter-meta!`
  - Bytecode: `disasm`, `asm`
  - Namespace: `in-ns`, `load-string`, `set-macro!`, `macroexpand-1`, `macroexpand`, `ns-publics`, `all-ns`, `find-ns`
- **Loading in beerlang** (`lib/core.beer`): `require` (Clojure vector specs
  or flat options, several per call), `load-file`/`load`, `slurp`, `spit`, on
  small natives (`__file-read`, `__tar-read`, `__alias!`, `__refer!`, ...).
  File access goes through `beer.core/*fs*` when an embedder sets it
  (beeros). Load errors are catchable and name the file and form
- `(def x "doc" v)` attaches the docstring like `defn`; `def` inside a fn
  defines in the fn's namespace (Clojure); `load-file`/`load-string`
  restore `*ns*`; runtime errors print once
- `eval`/`load-string`/`load-file`/`require` run in the calling task
  (`__compile` returns a 0-arg fn per form), not in a child task under a
  nested scheduler loop
- **Dynamic vars**: `(def ^:dynamic *x* ...)`, `binding` (task-local,
  inherited by spawned tasks), `set!`; `*ns*`/`*out*`/`*in*`/`*err*` are
  dynamic, so REPL sessions (nREPL connections) have their own namespace;
  reader `^` metadata on def names
- `(interrupt! task)` / `vm_request_interrupt_task` interrupt a given task
  (skip `catch`, run `finally`); `(current-task)`; `(catch :interrupt e ...)`
  opts in to catching it (REPL loops)
- VM value stack and call frames grow on demand (were fixed at 256 values
  / 64 frames, so non-tail recursion ~64 deep failed); capped at 1M values /
  100k frames
- `apply` makes its call in the caller's VM (`vm_request_call`): fns given to
  `apply`, `swap!`, `reduce-kv`, `alter-meta!` (the last three now beerlang)
  yield and are interrupted like any code; `swap!` retries with
  `compare-and-set!`
- Exception handler stack grows on demand (was 16 nested `try`s);
  `offer!`/`poll!` non-blocking channel put/take; freeing a long list is
  iterative (a 1M-element list crashed the process)
- Allocation: `xmalloc`/`xcalloc`/`xrealloc` (`include/memory.h`) abort
  with "Out of memory (requested N bytes)" like `object_alloc`; used
  wherever a result was unchecked (~80 sites)
- Embedding: `beerlang.mk` (sources + `BEER_PLATFORM` posix/none + feature
  switches) shared by the host, WASM and embedders; `src/platform/none/`
  stub reactor; `core_load_source_ns`; docs/EMBEDDING.md
- **Interrupts**: Ctrl-C at the REPL / `vm_request_interrupt()` /
  `(request-interrupt!)` stop the foreground form between scheduler quanta;
  the interrupt skips `catch` and runs `finally` (`OP_PUSH_FINALLY`);
  blocked foreground tasks are woken, background tasks keep running
- Embedding: `core_load_source(vm, src, name)` runs a source buffer;
  `namespace_init_bare()` skips the `lib/core.beer` search

### Cooperative Multitasking
- Task (TYPE_TASK), Channel (TYPE_CHANNEL) heap types
- Scheduler with instruction-countdown auto-yield (quota=1000)
- `spawn`/`yield`/`await` special forms + VM opcodes
- Buffered and unbuffered (rendezvous) channels
- REPL scheduler drain after each expression
- `task-watch` for monitoring task completion with callbacks

### Async I/O
- Single-threaded reactor polled by the scheduler: per-fd reader/writer wait
  lists over kqueue (macOS) / epoll (Linux); idle scheduler blocks until the
  next fd event or timer
- Non-blocking streams with `O_NONBLOCK` on file fds
- `native_blocked` flag with `OP_CALL`/`OP_TAIL_CALL` retry logic
- Reads, writes/flush/close, `tcp/accept`, `tcp/connect`, `udp/recv` park the
  task instead of blocking the thread
- Standalone VMs (no scheduler) fall back to blocking I/O

### Networking
- TCP sockets: `tcp/listen`, `tcp/accept`, `tcp/connect`, `tcp/local-port`
- `beer.tcp` wrapper library with high-level API
- `beer.http` — Ring-inspired HTTP/1.1 server with middleware: persistent connections (RFC 9112 §9.3), pipelining, idle/read timeouts, HEAD/204/304 framing, `Expect: 100-continue`, 400/408/413/417/431/501/505 handling
- Socket reads never return a partial line or a split UTF-8 character (unread pushback); `set-read-timeout!` for timed `read-line`/`read-bytes`
- `beer.json` — native JSON parser/emitter (`src/runtime/json.c`): ~2 µs per small object
- `beer.json.pure` — pure-beerlang reference/oracle with the same semantics; smoke tests compare it against the natives

### Project Tooling
- `beer` CLI with subcommands: `new`, `run`, `build`, `ubertar`, `repl`
- `beer.edn` project configuration; `beer build`/`ubertar` store entries
  relative to their `:paths` root (`foo/core.beer`, what `require` looks up)
  and include `beer.edn`
- Tar-based library distribution with `BEERPATH` environment variable
- `beer.tar` namespace for tar manipulation
- `beer.shell/exec` — fork/exec/pipe with `{:exit :out :err}` result
- `beer.test` framework: `deftest`, `is`, `testing`, `run-tests`

### Actor System (beer.hive)
- Local actors: task + mailbox (channel), `send`/`receive`
- `hive/spawn-actor`, `hive/send`, `hive/receive`
- `hive/ask` / `hive/reply` — request-reply pattern with envelope wrapping
- `hive/register` / `hive/whereis` — actor name registry
- `hive/supervisor` — supervisor trees with `:one-for-one` strategy
- Local actors need no networking: the node layer (`beer.hive.node`,
  `beer.tcp`, `beer.crypto`) loads on first remote use, so `beer.hive`
  loads on `BEER_NET=0` / `BEER_PLATFORM=none` builds (beeros, WASM)

### Metadata & Docstrings
- `meta`, `with-meta`, `alter-meta!` natives for var/function metadata;
  `meta`/`alter-meta!` take qualified and aliased symbols (`'str/blank?`)
- `defn` and `defmacro` support optional docstrings and record `:arglists`
  (one parameter vector per arity)
- `doc` macro for printing documentation (name, arglists, docstring)
- `all-ns` / `find-ns` (namespace names as symbols), `ns-publics`
- `__print-doc` native for formatted doc output
- `with-out-str` (string streams, `STREAM_STRING`); the EDN nREPL sends `:out`
- `await` blocks the awaiting task until the target is done (it used to yield in a loop: a full core while waiting); `BEER_PLATFORM=embedder` (beeros request 16): tasks park on an embedder's `reactor.h`, e.g. one fd per IRQ, and the idle wait is the embedder's; `make test-embedder`
- `defonce`, `resolve`, `bound?`; `merge` starts from the largest map, so `(merge big small)` walks only `small` (15 → 3 µs for 38 + 3 keys)
- `'` is a symbol character after the first (`s'`, `:k'`); `(get-in m ks not-found)` returns not-found only when a key on the path is missing (a stored `nil`/`false` comes back as is) — beeros request 17
- Relocatable install (the binary finds `../share/beerlang/lib` next to itself; `make test-install`); `beerlang --version`, `*beerlang-version*`; release builds no longer print the leak report on exit
- fds the OS can't watch (`/dev/null` on kqueue/epoll, regular files on epoll) count as always ready: their waiters wake on the next poll (`beerlang </dev/null` used to hang)
- `::kw` and `::alias/kw` resolve at read time against the current namespace (Clojure's rules); every loader reads one form at a time, so a file's `(ns ...)` applies to the forms after it; `beerc/compile-file!` runs top-level `ns`/`in-ns`
- `beer.ffi`: `find-library` passes file names through; `open-library` falls back to the versioned soname from `ldconfig -p` on Linux
- Release tooling: `make dist`, `STATIC=1` (musl), `FFI_STATIC=1`, `scripts/ci-build.sh`, GitHub Actions CI and tag-driven releases (`.github/workflows/`)
- Clojure semantics: `(str nil)` is `""`, `and` returns the first falsy value; `dotimes`
- Map destructuring (`:keys`/`:strs`/`:syms`/`:or`/`:as`, `{x :x}`, keyword args
  via `& {:keys [...]}`) in `let`/`fn`/`loop`/`doseq`; `loop` destructures
- Maps are seqable (`[k v]` entries) and `seq` exists; `doseq` destructures
- `var` / `#'sym` (compile-time resolution), callable and derefable vars,
  `var?`, `#'ns/name` printing
- Natives documented through C doc tables (`include/docs.h`, `docs_register`),
  built into meta maps on first `meta`; every public `beer.core` var and the
  library namespaces have `:doc` and `:arglists`

### Standard Library (lib/core.beer)
- **Macros**: `defn`, `doc`, `when`, `and`, `or`, `cond`, `->`, `->>`, `let`, `with-open`, `doseq`, `ns`, `deftest`, `is`, `testing`
- **Sequence**: `map`, `filter`, `reduce`, `some`, `every?`, `not-any?`, `not-every?`, `take`, `drop`, `partition`, `interleave`, `into`, `frequencies`, `group-by`, `flatten`, `distinct`, `second`, `last`, `butlast`, `range`, `repeat`, `repeatedly`
- **Function combinators**: `comp`, `partial`, `juxt`, `identity`, `constantly`, `complement`
- **Numeric**: `inc`, `dec`, `zero?`, `pos?`, `neg?`, `even?`, `odd?`, `not=`, `max`, `min`, `abs`
- **Map**: `assoc-in`, `get-in`, `update`, `update-in`, `merge`, `select-keys`
- **Sorting**: `sort`, `sort-by` (merge sort)
- **Exception**: `ex-info`
- **Multi-arity functions**: `fn` (and `defn`) take `([params] body...)` clauses; one function object with an arity table, chosen by argument count in `CALL`/`TAIL_CALL`
- **Destructuring**: nested vector patterns (`[a [b c] & rest :as all]`) in `let`, `fn` and `defn` params (rewritten to `let` by the compiler)
- **Namespaces**: `require`/`ns` with `:as` and `:refer [syms]` / `:refer :all`; `keyword`/`symbol` take an optional namespace, `namespace`

## Key Design Decisions

1. **Reference Counting** over tracing GC — deterministic, simple
2. **Immediate Values** — fixnums, floats, chars, nil/true/false don't allocate
3. **Compile Everything** — REPL expressions compiled to bytecode, no interpreter
4. **Self-contained Functions** — carry code/constants pointers for cross-unit calls
5. **Tail Call Optimization** — built into VM, detected at compile time
6. **Immortal Templates** — `REFCOUNT_IMMORTAL` for shared function constants
7. **Cooperative Multitasking** — scheduler with instruction-countdown auto-yield
8. **HAMT** — persistent hash maps with structural sharing (replaced open-addressing)

## Known Issues

- Reader parses `/` as namespace separator (`(/ x 2)` can fail in nested parens)
- Reader parses `-` as negative number prefix in some contexts
- REPL shutdown leak warnings are expected (kept CompiledCode alive)

## Build Commands

```bash
make              # Standard build
make debug        # Debug build (-g -O0)
make asan         # Address sanitizer build
make track-leaks  # Build with allocation tracking (--dump-leaks)
make test         # Run all unit + smoke tests
make clean        # Remove build artifacts
```

## Source Structure

```
beerlang/
├── include/           # Headers
│   ├── beerlang.h     # Version and master include
│   ├── value.h        # Tagged union definitions + Object header
│   ├── memory.h       # Allocator and refcounting API
│   ├── compiler.h     # Compiler structs (LexicalEnv, CaptureList, RecurTarget)
│   ├── vm.h           # VM, CallFrame, opcodes
│   ├── function.h     # Function/closure with code/constants/meta
│   ├── namespace.h    # Var, Namespace, NamespaceRegistry
│   └── ...            # bigint, bstring, symbol, cons, vector, hashmap, atom, etc.
├── src/
│   ├── compiler/      # compiler.c — all special forms
│   ├── vm/            # vm.c, value.c, fixnum.c, disasm.c
│   ├── memory/        # alloc.c — refcounting + leak tracking
│   ├── reader/        # reader.c, buffer.c
│   ├── runtime/       # core.c (native fns), namespace.c, tcp.c, shell.c, json.c
│   ├── types/         # bigint, string, symbol, cons, vector, hashmap, function, native, atom
│   ├── task/          # task.c
│   ├── scheduler/     # scheduler.c
│   ├── channel/       # channel.c
│   ├── io/            # stream.c, reactor.c, io_reactor.c, tarindex.c
│   ├── repl/          # main.c — REPL + CLI entry point
│   └── lib/           # mini-gmp.c, ulog.c
├── lib/
│   ├── core.beer      # Core macros (defn, when, and, or, cond, ->, let, etc.)
│   └── beer/          # Standard libraries
│       ├── json.beer   # beer.json ns stub (natives in src/runtime/json.c)
│       ├── http.beer   # Ring-inspired HTTP server
│       ├── tcp.beer    # TCP socket wrapper
│       ├── shell.beer  # Shell execution wrapper
│       ├── test.beer   # Test framework
│       ├── hive.beer   # Actor system
│       └── tools.beer  # Build tooling
├── tests/
│   ├── smoke_test.sh  # 733 end-to-end REPL tests
│   └── ...            # Unit test directories (vm, compiler, types, etc.)
├── docs/
│   ├── API.md         # API reference
│   ├── QUICKSTART.md  # Getting started guide
│   └── design/        # Design documents (01-13)
└── examples/          # Example programs
```

## Next Steps

See TODO.md for the prioritized task list. Key remaining work:
1. **`beer.hive` Phase 2** — distributed actors (node-to-node TCP)
2. **CFFI** — C foreign function interface via libffi
3. **Embeddable library** — `libbeerlang` with C API
4. **AOT compilation** — serialize bytecode to skip parse+compile at runtime
