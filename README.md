# Beerlang

**A hops-inspired Clojure flavour**

Beerlang is a Clojure-syntax LISP compiled to bytecode and executed on a stack-based virtual machine written in C. It features cooperative multitasking, reference-counted garbage collection, and a rich standard library — all designed to fit in cache.

## Features

- **Clojure syntax** — lists, vectors, hash maps, keywords, destructuring
- **Compile everything** — all code (including REPL input) compiles to bytecode
- **Macros** — `defmacro`, quasiquote, `gensym`; core forms like `defn`, `let`, `cond`, `->`, `->>` are macros
- **Closures & tail calls** — automatic tail call optimization, named self-recursion
- **Exception handling** — `try`/`catch`/`finally`/`throw` with map-based exceptions
- **Namespaces** — `ns`, `require` with `:as` aliases, qualified symbol resolution
- **Cooperative multitasking** — green threads with `spawn`/`yield`/`await`, CSP channels
- **Atoms** — `atom`, `swap!`, `reset!`, `@deref` for managed mutable state
- **Actor system** — `beer.hive` for Erlang-inspired message-passing actors with supervisors
- **Networking** — TCP sockets (`beer.tcp`), HTTP server (`beer.http`), JSON parsing (`beer.json`)
- **CFFI** — call C functions in shared libraries at runtime via `beer.ffi` (libffi backend, `make CFFI=1`)
- **Callable non-functions** — keywords, maps, and vectors work in head position
- **Rich stdlib** — `map`, `filter`, `reduce`, `comp`, `partial`, `sort`, string utilities, file I/O, and more
- **Numeric tower** — fixnums, floats, arbitrary-precision bigints with auto-promotion

## Beerlang site

Beerlang now has a site! https://beerlang.dev

## Beer/OS

And a fun "bare-metal" implementation -- https://github.com/nvlass/beeros

## Quick taste

```clojure
;; Factorial
(defn factorial [n]
  (loop [i n acc 1]
    (if (<= i 1) acc
      (recur (- i 1) (* acc i)))))

(factorial 20) ; => 2432902008176640000

;; Pipeline
(->> (range 1 11)
     (filter odd?)
     (map #(* % %))
     (reduce +))   ; => 165

;; Concurrent tasks with channels
(let [c (chan)]
  (spawn (>! c 42))
  (<! c))           ; => 42

;; Mutable state with atoms
(def counter (atom 0))
(swap! counter inc)
@counter  ; => 1

;; Keywords and maps as functions
(:name {:name "Beerlang" :type "language"}) ; => "Beerlang"
({:a 1 :b 2} :b)                           ; => 2
```

## Getting started

Download a release from the
[releases page](https://github.com/nvlass/beerlang/releases):

| Platform | Tarball |
|----------|---------|
| macOS 11+, Apple silicon | `beerlang-<version>-darwin-arm64.tar.gz` |
| Linux, glibc 2.35+ (with `beer.ffi`) | `beerlang-<version>-linux-<arch>-cffi.tar.gz` |
| any Linux (static, no `beer.ffi`) | `beerlang-<version>-linux-<arch>-static.tar.gz` |

`<arch>` is `x86_64` or `arm64`. Then unpack it and put `bin/` on your `PATH`:

```bash
tar xzf beerlang-0.1.0-linux-x86_64-static.tar.gz
export PATH="$PWD/beerlang-0.1.0-linux-x86_64-static/bin:$PATH"
beerlang --version
beerlang                          # REPL
beerlang -e '(println "hello")'
beer new myapp && cd myapp && beer run
```

The unpacked directory can live anywhere; `beerlang` finds its library next
to itself.

On macOS, a downloaded binary is quarantined and Gatekeeper refuses to run
it. Clear the flag once after unpacking:

```bash
xattr -dr com.apple.quarantine beerlang-0.1.0-darwin-arm64
```

On Intel Macs and other systems, build from source (below).

## Building

```bash
make          # Build beerlang
make CFFI=1   # Build with C foreign function interface (requires libffi)
make test     # Run unit tests + smoke tests
make repl     # Start the REPL
make debug    # Debug build (-g -O0)
make clean    # Clean build artifacts
```

## Requirements

- C compiler (gcc or clang)
- POSIX system (Linux, macOS, BSD)
- Make
- [rlwrap](https://github.com/hanslub42/rlwrap) (optional, for line editing in the REPL)
- [libffi](https://github.com/libffi/libffi) (optional, for `beer.ffi` CFFI support)

## Installation

```bash
make install                    # installs to /usr/local
make install PREFIX=$HOME/.local  # custom prefix
```

This places:
- `$(PREFIX)/bin/beerlang` — the REPL, script runner and project tool
- `$(PREFIX)/bin/beer` — a symlink to `beerlang` (`beer new`, `beer run`, `beer build`, `beer ubertar`)
- `$(PREFIX)/share/beerlang/lib/` — standard library (including `beer.tools`)

`beerlang` finds `share/beerlang/lib` relative to its own location, so the
installed tree can be moved anywhere. `make test-install` checks that.

`beer-probe` (C struct layouts for `beer.ffi`; needs a `CFFI=1` build) is installed too.

> **Note:** The `beer` CLI is currently being redesigned. Subcommand logic has moved from C into `beer.tools` (pure beerlang); the next step is to move dispatch out of the binary entirely into the shell script, so the binary stays a pure runtime. See `TODO.md` for details.

You can also set `BEERPATH` to a colon-separated list of directories for library lookup; they are searched before the bundled library:

```bash
export BEERPATH=/path/to/libs:/other/libs
```

Beerlang supports **tar-based library bundles** — place a `.tar` file in any `BEERPATH` directory and its `.beer` files are transparently available to `require`.

## Documentation

- [API Reference](docs/API.md) — native functions and standard library
- [Quick Start](docs/QUICKSTART.md) — getting started with the REPL
- [Embedding](docs/EMBEDDING.md) — building the runtime into another program (`beerlang.mk`, feature switches, hooks)
- [Design Documents](docs/design/) — language architecture and internals

## Credits

Designed by [@nvlass](https://github.com/nvlass). Implemented with [Claude Code](https://claude.ai) (Anthropic's AI coding assistant) — nvlass designed the language and architecture; Claude Code wrote the implementation from that specification.

## License

[MIT](LICENSE)
