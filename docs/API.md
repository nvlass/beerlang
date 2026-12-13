# Beerlang API Reference

## Special Forms

These are primitive language constructs handled by the compiler.

### `def`
Define a var in the current namespace. Inside a fn, an unqualified name
is defined in the namespace the fn was written in, not the one current
when it runs (as in Clojure).
```clojure
(def x 42)
(def greeting "hello")
(def answer "The answer." 42)   ; docstring → (meta 'answer)
```

### `if`
Conditional evaluation. Only evaluates the chosen branch.
```clojure
(if (> x 0) "positive" "non-positive")
```

### `do`
Evaluate expressions sequentially, return the last.
```clojure
(do (println "hello") (println "world") 42)  ;=> 42
```

### `fn`
Create an anonymous function. Optionally named for self-recursion.
```clojure
(fn [x y] (+ x y))
(fn factorial [n] (if (< n 2) 1 (* n (factorial (- n 1)))))
```
Multiple arities, as in Clojure: each clause is `([params] body...)`, and a
call runs the clause matching its argument count. At most one clause may be
variadic, and it must take at least as many fixed params as any other
clause. Each arity has its own `recur` target; all share one closure.
```clojure
(fn greet
  ([name] (greet name "Hello"))
  ([name greeting] (str greeting ", " name "!"))
  ([name greeting & more] (str greeting ", " name " and " (count more) " more")))
```
A call with no matching arity throws a catchable
`"CALL: wrong number of arguments (n) passed to <name>"`. `defn` with
several arities expands to this form, so multi-arity calls cost the same as
single-arity ones.

### `let*`
Lexical bindings (primitive form — prefer `let` macro).
```clojure
(let* [x 10 y 20] (+ x y))  ;=> 30
```

### `quote`
Prevent evaluation. Reader shorthand: `'form`.
```clojure
(quote (1 2 3))  ;=> (1 2 3)
'foo              ;=> foo
```

### `loop` / `recur`
Structured tail-recursive iteration. Bindings may destructure, like `let`.
```clojure
(loop [i 0 acc 0]
  (if (< i 10) (recur (+ i 1) (+ acc i)) acc))  ;=> 45
(loop [[x & more] [1 2 3] acc 0]
  (if x (recur more (+ acc x)) acc))            ;=> 6
```

Map patterns (in `let`, `fn` params, `loop`, `doseq`): `{:keys [a b]}`,
`{:strs [s]}`, `{:syms [q]}`, `{:or {b 0}}`, `{:as m}`, `{x :x}`, nested
patterns, and keyword arguments with `(defn f [x & {:keys [opt]}] ...)`.

### `try` / `catch` / `finally` / `throw`
Exception handling. Only maps can be thrown.
```clojure
(try
  (throw {:type :oops :msg "bad"})
  (catch e (println (:msg e)))
  (finally (println "done")))
```
An interrupt (Ctrl-C at the REPL, `request-interrupt!`, `interrupt!`)
unwinds the task with `{:type :interrupt :message "interrupted"}`: `finally`
blocks run, `catch` doesn't see it. Code that must survive one — a REPL
loop written in beerlang — opts in with `(catch :interrupt e ...)`, which
takes only the interrupt; a `try` can have one of each:
```clojure
(try (eval form)
  (catch :interrupt e :interrupted)
  (catch e (println "error:" (:message e))))
```

### `defmacro`
Define a macro.
```clojure
(defmacro unless [test & body]
  `(if (not ~test) (do ~@body)))
```

### `spawn`
Create a new cooperative task.
```clojure
(def t (spawn (+ 1 2)))
(await t)  ;=> 3
```

### `yield`
Yield control to the scheduler.
```clojure
(yield)
```
Tasks are also preempted automatically at safe points — every jump (loops,
`recur`) and every function entry — once they have used their quantum
(1000 safe points), so a long-running loop can't starve other tasks.
Straight-line code between safe points is never interrupted.

### `await`
Wait for a task to complete and return its result.
```clojure
(await (spawn (+ 1 2)))  ;=> 3
```

### `>!` / `<!`
Send to / receive from a channel. Blocks the task if needed.
```clojure
(def ch (chan 1))
(>! ch 42)
(<! ch)  ;=> 42
```

### `var`
The Var a symbol names, resolved when the form is compiled (like code:
home namespace, aliases, then `beer.core`; an unknown name is a compile
error). Reader shorthand: `#'sym`. Calling a var calls its current value,
so a var stored in a map, handed to `spawn` or given to a server sees
later redefinitions; `@#'f` / `deref` reads it (dynamic bindings
included), `meta` and `alter-meta!` take it, `var?` tests for one.
```clojure
(defn handler [req] "v1")
(def routes {"/" #'handler})
(defn handler [req] "v2")
((routes "/") {})   ;=> "v2"
#'handler           ;=> #'user/handler
```

`(resolve 'sym)` returns the var a symbol names at run time (current
namespace, then `beer.core`; qualified names through aliases), or nil.
`bound?` is there for Clojure code: a `def` always gives a var a value.

### `defonce`
`(defonce name init)` defines `name` only if the current namespace has no
var of that name yet; otherwise `init` isn't evaluated and the var keeps
its value. For state that should survive reloading a file:
```clojure
(defonce conns (atom {}))   ; reloading the file keeps the connections
```

---

## Callable Non-Functions

Keywords, hash maps, sets, vectors and vars (`#'f` calls f's current value) can be used in head (call) position, like Clojure's `IFn`:

```clojure
;; Keyword as map lookup (1-2 args)
(:foo {:foo 42})          ;=> 42
(:missing {:a 1} "nope")  ;=> "nope"

;; Map as lookup function (1-2 args)
({:a 1 :b 2} :b)          ;=> 2
({:a 1} :missing "nope")   ;=> "nope"

;; Vector as index function (1 arg)
([10 20 30] 1)             ;=> 20

;; Works dynamically — keyword bound to a variable
(let [k :name] (k {:name "alice"}))  ;=> "alice"

;; Useful as higher-order functions
(map :age [{:age 30} {:age 25}])     ;=> (30 25)
```

---

## Native Functions

### Arithmetic

| Function | Description | Example |
|----------|-------------|---------|
| `+` | Addition (variadic) | `(+ 1 2 3)` → `6` |
| `-` | Subtraction / negation | `(- 10 3)` → `7`, `(- 5)` → `-5` |
| `*` | Multiplication (variadic) | `(* 2 3 4)` → `24` |
| `/` | Division (returns float for non-exact) | `(/ 10 3)` → `3.33333`, `(/ 6 2)` → `3` |
| `mod` | Modulus (sign matches divisor) | `(mod -7 3)` → `2` |
| `rem` | Remainder (sign matches dividend) | `(rem -7 3)` → `-1` |
| `quot` | Truncating integer division | `(quot 7 2)` → `3` |

All arithmetic supports fixnum, bigint, and float with automatic promotion.

### Comparison

| Function | Description | Example |
|----------|-------------|---------|
| `=` | Equality (cross-type sequence equality) | `(= [1 2] '(1 2))` → `true` |
| `<` | Less than (variadic, strictly increasing) | `(< 1 2 3)` → `true` |
| `>` | Greater than (variadic, strictly decreasing) | `(> 3 2 1)` → `true` |
| `<=` | Less than or equal | `(<= 1 1 2)` → `true` |
| `>=` | Greater than or equal | `(>= 3 3 1)` → `true` |

### Collections

| Function | Description | Example |
|----------|-------------|---------|
| `list` | Create a list | `(list 1 2 3)` → `(1 2 3)` |
| `vector` | Create a vector | `(vector 1 2 3)` → `[1 2 3]` |
| `hash-map` | Create a map from key-value pairs | `(hash-map :a 1 :b 2)` → `{:a 1 :b 2}` |
| `cons` | Prepend to a sequence | `(cons 0 '(1 2))` → `(0 1 2)` |
| `first` | First element (works on lists, vectors, strings) | `(first [1 2 3])` → `1` |
| `rest` | All but first | `(rest [1 2 3])` → `(2 3)` |
| `nth` | Get element by index | `(nth [10 20 30] 1)` → `20` |
| `count` | Number of elements | `(count [1 2 3])` → `3` |
| `conj` | Add to collection (lists prepend, vectors append) | `(conj [1 2] 3)` → `[1 2 3]` |
| `empty?` | Test if empty | `(empty? [])` → `true` |
| `get` | Get from map/vector with optional default | `(get {:a 1} :a)` → `1` |
| `assoc` | Associate key-value pairs | `(assoc {:a 1} :b 2)` → `{:a 1 :b 2}` |
| `dissoc` | Remove keys from map | `(dissoc {:a 1 :b 2} :b)` → `{:a 1}` |
| `keys` | Map keys as list | `(keys {:a 1 :b 2})` → `(:a :b)` |
| `vals` | Map values as list | `(vals {:a 1 :b 2})` → `(1 2)` |
| `reduce-kv` | Reduce over map key-value pairs | `(reduce-kv (fn [acc k v] (+ acc v)) 0 {:a 1 :b 2})` → `3` |
| `contains?` | Check key existence (maps and vector indices) | `(contains? {:a 1} :a)` → `true` |
| `concat` | Concatenate sequences | `(concat [1 2] [3 4])` → `(1 2 3 4)` |
| `seq` | `nil` if empty, else a list of the elements (`[k v]` entries for a map, chars for a string) | `(seq {:a 1})` → `([:a 1])` |

Maps are seqable like in Clojure: `first`, `rest`, `map`, `filter`,
`reduce`, `doseq`, `into`, `sort`, ... see `[k v]` entries.

### Type Predicates

| Function | Description | Example |
|----------|-------------|---------|
| `nil?` | Test for nil | `(nil? nil)` → `true` |
| `number?` | Fixnum, bigint, or float | `(number? 3.14)` → `true` |
| `int?` | Fixnum or bigint | `(int? 42)` → `true` |
| `float?` | Float | `(float? 3.14)` → `true` |
| `string?` | String | `(string? "hi")` → `true` |
| `symbol?` | Symbol | `(symbol? 'foo)` → `true` |
| `keyword?` | Keyword | `(keyword? :foo)` → `true` |
| `char?` | Character | `(char? \a)` → `true` |
| `list?` | List (cons or nil) | `(list? '(1 2))` → `true` |
| `vector?` | Vector | `(vector? [1 2])` → `true` |
| `map?` | Hash map | `(map? {:a 1})` → `true` |
| `fn?` | Function | `(fn? +)` → `true` |
| `stream?` | I/O stream | `(stream? *out*)` → `true` |
| `task?` | Task | `(task? (spawn 1))` → `true` |
| `channel?` | Channel | `(channel? (chan))` → `true` |
| `atom?` | Atom | `(atom? (atom 0))` → `true` |
| `var?` | Var | `(var? #'map)` → `true` |

### String Functions

| Function | Description | Example |
|----------|-------------|---------|
| `str` | Concatenate as string; nil adds nothing | `(str "hi" " " 42 nil)` → `"hi 42"` |
| `subs` | Substring | `(subs "hello" 1 3)` → `"el"` |
| `str/upper-case` | Uppercase | `(str/upper-case "hi")` → `"HI"` |
| `str/lower-case` | Lowercase | `(str/lower-case "HI")` → `"hi"` |
| `str/trim` | Trim whitespace | `(str/trim "  hi  ")` → `"hi"` |
| `str/join` | Join sequence with separator | `(str/join ", " [1 2 3])` → `"1, 2, 3"` |
| `str/split` | Split string | `(str/split "a,b,c" ",")` → `["a" "b" "c"]` |
| `str/includes?` | Substring check | `(str/includes? "hello" "ell")` → `true` |
| `str/starts-with?` | Prefix check | `(str/starts-with? "hello" "he")` → `true` |
| `str/ends-with?` | Suffix check | `(str/ends-with? "hello" "lo")` → `true` |
| `str/replace` | Replace all occurrences | `(str/replace "aabb" "a" "x")` → `"xxbb"` |
| `str/byte-count` | UTF-8 byte length (`count` is characters) | `(str/byte-count "héllo")` → `6` |
| `str/builder` | New mutable string builder, optionally seeded | `(str/builder "[")` |
| `str/append!` | Append values (formatted like `str`), returns the builder | `(str/append! b 1 ", " :k)` |

Build strings in a loop with a builder rather than `(str acc x)`, which
copies the whole accumulator each time. `(str b)` returns the contents;
`append!` accepts anything `str` does, including other builders and the
builder itself.

Strings also work as sequences with `first`, `rest`, `nth`, `count`, `empty?`, and `map`.

### I/O

| Function | Description | Example |
|----------|-------------|---------|
| `print` | Print values (display mode) | `(print "x=" 42)` |
| `println` | Print values with newline | `(println "hello")` |
| `pr-str` | Readable string representation | `(pr-str "hi")` → `"\"hi\""` |
| `prn` | Print readable with newline | `(prn {:a 1})` |
| `open` | Open file stream | `(open "f.txt" :read)` |
| `close` | Close stream | `(close s)` |
| `read-line` | Read line from stream or stdin | `(read-line)` |
| `read-bytes` | Read up to n bytes from stream, as a string (text) | `(read-bytes s 1024)` |
| `read-bytes!` | Read up to `(remaining buf)` bytes into a ByteBuffer at its position; returns the count, `nil` at end of input. Returns as soon as some bytes arrive, so loop for an exact amount | `(read-bytes! s buf)` |
| `write-bytes` | Write a ByteBuffer from position to limit; advances the position | `(write-bytes s buf)` |
| `write` | Write string to stream | `(write *out* "hi")` |
| `flush` | Flush stream buffer | `(flush *out*)` |
| `slurp` | Read entire file as string | `(slurp "f.txt")` |
| `spit` | Write a string, or a ByteBuffer (all of it), to a file | `(spit "f.txt" "data")` |

`spit` supports `:append true`: `(spit "f.txt" "more" :append true)`

#### File system hook (`*fs*`)

`slurp`, `spit`, `load`/`load-file` and `require`'s `*load-path*` search
read and write through `beer.core/*fs*` when it is set; `nil` (the
default) means the host file system. An embedder with its own file system
installs a map:

```clojure
(def beer.core/*fs*
  {:read   (fn [path] ...)            ; contents as a string, or nil if unreadable
   :write! (fn [path s append?] ...)}) ; s: a string, or a ByteBuffer from spit
```

`require` still falls back to the `BEERPATH` tar index when no
`*load-path*` entry has the file. `open` and streams stay on the host.

### Utility

| Function | Description | Example |
|----------|-------------|---------|
| `not` | Boolean negation | `(not false)` → `true` |
| `symbol` | Create symbol from string | `(symbol "foo")` → `foo` |
| `gensym` | Generate unique symbol | `(gensym "tmp")` → `tmp42` |
| `type` | Type as keyword | `(type 42)` → `:fixnum` |
| `float` | Coerce to float | `(float 3)` → `3.0` |
| `int` | Coerce to fixnum (truncate); char → code point | `(int 3.7)` → `3`, `(int \a)` → `97` |
| `nano-time` | Monotonic nanoseconds, for measuring intervals (arbitrary origin) | `(- (nano-time) t0)` |
| `current-time-millis` | Wall-clock ms since the Unix epoch | `(current-time-millis)` |
| `time` | Macro: evaluate, print elapsed ms, return the value | `(time (fib 20))` |
| `apply` | Apply function (or keyword/map/vector/set) to arg list; the fn runs in the calling task, and in tail position it is a tail call | `(apply + [1 2 3])` → `6` |
| `macroexpand-1` | Expand macro once | `(macroexpand-1 '(when true 1))` |
| `macroexpand` | Fully expand macros | `(macroexpand '(when true 1))` |
| `set-macro!` | Mark a var as a macro | `(set-macro! 'my-macro)` |
| `in-ns` | Switch/create namespace | `(in-ns 'my.ns)` |
| `require` | Load namespaces, with optional alias/refer; specs as vectors or flat. A natives-only namespace (`beer.bytes`) needs no file | `(require '[foo.bar :as fb :refer [x]] 'baz)`, `(require 'foo.bar :as 'fb)` |
| `eval` | Compile and execute a form in the calling task; a top-level `do` is evaluated subform by subform (Clojure); exceptions pass through unchanged | `(eval '(+ 1 2))` → `3` |
| `read-string` | Parse a string into a beerlang value (one form) | `(read-string "(+ 1 2)")` → `(+ 1 2)` |
| `keyword` | Create keyword from string | `(keyword "foo")` → `:foo` |
| `name` | Get name of symbol or keyword as string | `(name :foo)` → `"foo"` |
| `load-file` | Load and execute a .beer file (`load` is the same fn); `*ns*` is restored afterwards | `(load-file "path/to/file.beer")` |
| `load-string` | Load and execute every form in a string; optional name for errors | `(load-string "(def x 1) x" "x.beer")` → `1` |
| `request-interrupt!` | Interrupt the foreground form (what Ctrl-C does at the REPL); background tasks keep running | `(request-interrupt!)` |
| `interrupt!` | Interrupt a given task: it unwinds with `{:type :interrupt}` (skips `catch`, runs `finally`), woken if blocked; `false` if it already finished | `(interrupt! t)` |
| `current-task` | The running task (nil outside one) | `(current-task)` |
| `ns-publics` | List symbols defined in a namespace | `(ns-publics 'beer.core)` |
| `all-ns` | Names (symbols) of all namespaces, sorted | `(all-ns)` → `(beer.core ... user)` |
| `find-ns` | The name if that namespace exists, else `nil` | `(find-ns 'beer.string)` → `beer.string` |

### Concurrency

| Function | Description | Example |
|----------|-------------|---------|
| `chan` | Create channel (unbuffered or buffered) | `(chan)`, `(chan 10)` |
| `close!` | Close channel | `(close! ch)` |
| `offer!` | Put a value only if it can go in now (waiting taker or buffer room); never blocks; `true`/`false` (`false` on a closed channel) | `(offer! ch ev)` |
| `poll!` | Take a value only if one is available now, else `nil`; never blocks | `(poll! ch)` |
| `sleep` | Suspend the current task for n milliseconds | `(sleep 500)` |
| `task-watch` | Watch a task; calls callback with result on completion | `(task-watch t (fn [v] (println v)))` |

Use special forms `>!`, `<!`, `spawn`, `await`, `yield` for task/channel operations.

### Atoms

Atoms provide managed mutable state with atomic updates.

| Function | Description | Example |
|----------|-------------|---------|
| `atom` | Create an atom with initial value | `(atom 0)` |
| `deref` / `@` | Read current value | `(deref a)`, `@a` |
| `reset!` | Set atom to new value, returns new value | `(reset! a 42)` → `42` |
| `swap!` | Apply fn to current value (with optional extra args); retries with compare-and-set! if another task changed the atom meanwhile, so fn may run more than once | `(swap! a inc)`, `(swap! a + 10)` |
| `compare-and-set!` | CAS: set new if current equals old | `(compare-and-set! a 0 1)` → `true` |
| `atom?` | Test if value is an atom | `(atom? a)` → `true` |

### Metadata

Functions and vars can carry metadata (arbitrary maps).

| Function | Description | Example |
|----------|-------------|---------|
| `meta` | Get metadata from a symbol's var or a function; qualified and aliased symbols resolve like in code | `(meta 'foo)` → `{:arglists ([x]) :doc "..."}`, `(meta 'str/blank?)` |
| `with-meta` | Return function with new metadata | `(with-meta f {:tag "x"})` |
| `alter-meta!` | Apply fn to var's current metadata | `(alter-meta! 'foo assoc :added true)` |
| `doc` | Print documentation for a symbol (macro) | `(doc map)` |

Natives carry `:arglists` and `:doc` too (from C doc tables, built on first
`meta`), so `(doc conj)` works for every public `beer.core` var.

`defn` and `defmacro` record `:arglists` (one parameter vector per arity) and
support an optional docstring after the name; `doc` prints both:
```clojure
(defn greet "Greet a person by name." [name] (str "Hello, " name))
(doc greet)
;; -------------------------
;; greet
;; ([name])
;;   Greet a person by name.
;; -------------------------
```

### Tar Archives (beer.tar)

Require with `(require 'beer.tar :as 'tar)`.

| Function | Description | Example |
|----------|-------------|---------|
| `tar/list` | List entries in a tar file | `(tar/list "lib.tar")` → `[{:name "a.beer" :size 42 :offset 512} ...]` |
| `tar/read-entry` | Read a file from a tar as a string (throws if it isn't UTF-8 text) | `(tar/read-entry "lib.tar" "a.beer")` → `"(ns ...)"` |
| `tar/read-entry-bytes` | Read a file from a tar as a ByteBuffer | `(tar/read-entry-bytes "app.tar" "logo.png")` |
| `tar/bytes` | A tar archive as a ByteBuffer, from a map of name to contents (strings or ByteBuffers) | `(tar/bytes {"a.txt" "hi" "logo.png" png-buf})` |
| `tar/create` | Write a tar from a map: `tar/bytes` + `spit`, so it goes through `*fs*` | `(tar/create "out.tar" {"a.txt" "contents"})` |

### Shell Execution (beer.shell)

Require with `(require 'beer.shell :as 'shell)`.

| Function | Description | Example |
|----------|-------------|---------|
| `shell/exec` | Execute a shell command (variadic args) | `(shell/exec "ls" "-la")` → `{:exit 0 :out "..." :err ""}` |

### TCP Sockets (beer.tcp)

Require with `(require 'beer.tcp :as 'tcp)`.

| Function | Description | Example |
|----------|-------------|---------|
| `tcp/listen` | Listen on a port | `(tcp/listen 8080)` |
| `tcp/accept` | Accept a connection from a listener | `(tcp/accept listener)` |
| `tcp/connect` | Connect to host:port | `(tcp/connect "localhost" 8080)` |
| `tcp/local-port` | Get local port of a stream | `(tcp/local-port listener)` |

### UDP Sockets (beer.udp)

Require with `(require 'beer.udp :as 'udp)`.

| Function | Description | Example |
|----------|-------------|---------|
| `udp/socket` | Create an unbound UDP socket (for sending) | `(udp/socket)` |
| `udp/bind` | Create a UDP socket bound to a port (for receiving) | `(udp/bind 9999)`, `(udp/bind "0.0.0.0" 9999)` |
| `udp/send` | Send a datagram to host:port | `(udp/send sock "127.0.0.1" 9999 "hi")` |
| `udp/recv` | Receive a datagram (blocks cooperatively) | `(udp/recv sock 65507)` → `{:data "hi" :host "127.0.0.1" :port 55324}` |
| `udp/local-port` | Get bound local port | `(udp/local-port sock)` → `9999` |

`udp/recv` returns a map `{:data string :host string :port int}`. Use `(close sock)` from `beer.core` to close the socket.

**Echo server example:**
```clojure
(require 'beer.udp :as 'udp)

(defn echo-server [port]
  (let [sock (udp/bind port)]
    (println "UDP echo on port" port)
    (loop []
      (let [pkt (udp/recv sock 65507)]
        (when pkt
          (udp/send sock (:host pkt) (:port pkt) (:data pkt))
          (recur))))))

(spawn (echo-server 9999))
```

**Send a datagram:**
```clojure
(require 'beer.udp :as 'udp)
(def s (udp/socket))
(udp/send s "127.0.0.1" 9999 "hello")
(close s)
```

### Network REPL (beer.nrepl)

Require with `(require 'beer.nrepl)`.

Embeds a structured TCP REPL server into any running beerlang process.
The protocol is EDN map messages — one map per line in each direction —
inspired by Clojure's nREPL. Multiple concurrent clients are supported;
each connection runs in its own spawned task.

**Protocol**

```
Client → server   {:op "eval" :code "(+ 1 2)" :id "id-1"}
Server → client   {:id "id-1" :value "3"}
                  {:id "id-1" :status "done"}
```

The `:id` field ties responses to requests, enabling concurrent tooling
ops (e.g., eldoc firing while an eval is still running). Every request
receives a final `{:status "done"}` message.

**Supported ops**

| Op | Request fields | Response fields |
|----|---------------|-----------------|
| `"eval"` | `:code` — source string | `:value` (pr-str result) or `:err` |
| `"doc"` | `:sym` — symbol name string | `:doc` (docstring) or `:err` |
| `"describe"` | — | `:ops` (list), `:version` |

**Starting the server:**
```clojure
(require 'beer.nrepl)
(beer.nrepl/start! 7888)
```

| Function | Description | Example |
|----------|-------------|---------|
| `beer.nrepl/start!` | Start server on port; returns actual port bound | `(beer.nrepl/start! 7888)` → `7888` |
| `beer.nrepl/stop!` | Stop the server (in-flight clients finish naturally) | `(beer.nrepl/stop!)` |
| `beer.nrepl/clients` | Number of currently connected clients | `(beer.nrepl/clients)` → `1` |

**Connecting from the terminal:**
```
$ nc localhost 7888
{"op": ...}  ← send EDN maps
```
```bash
printf '{"op" "eval" "code" "(+ 1 2)" "id" "1"}\n' | nc localhost 7888
# → {:id "1" :value "3"}
# → {:id "1" :status "done"}
```

**Emacs integration** (requires `beerlang-repl.el`):

| Key | Command | Notes |
|-----|---------|-------|
| `C-c C-j` | `beerlang-connect` | Prompts for host:port (default `localhost:7888`) |
| `C-c C-q` | `beerlang-disconnect` | Close connection |
| `C-x C-e` `C-c C-c` `C-c C-r` … | All eval commands | Wrap in `{:op "eval"}` and route to nREPL |

Once connected, `C-c C-z` switches to `*beerlang-nrepl*` instead of the
local subprocess. Disconnect to fall back to the local REPL.

**Simple alternative:** for `nc`/telnet use, see `beer.nrepl.simple` below.

**Extending the protocol:** add a branch to `dispatch` in `beer.nrepl` —
each new op is a beerlang function that sends response maps and calls
`send-done`. No client-side changes needed for ops whose responses go to
the buffer; ops with registered callbacks (future: eldoc, completion)
register via `beer-nrepl--send-op` in `beerlang-repl.el`.

**Thread safety:** nREPL client tasks run on scheduler worker threads.
It is safe to `swap!` atoms, `>!`/`<!` channels, and call any pure
functions. Do not call UI or graphics primitives (e.g., `rl/*` in the
raylib example) directly from an nREPL client — those require the main OS
thread. Modify shared state via atoms; the main-thread loop picks up the
change on the next iteration.

### Simple eval REPL (beer.nrepl.simple)

Require with `(require 'beer.nrepl.simple)`.

A minimal eval-over-TCP server for interactive use with `nc`, `telnet`,
or any line-oriented terminal. No framing, no IDs, no ops — send a form,
get a `pr-str` result back. One line each direction.

```clojure
(require 'beer.nrepl.simple)
(beer.nrepl.simple/start! 7889)
```

```
$ nc localhost 7889
(+ 1 2)
3
(def x 42)
#'user/x
x
42
(map inc [1 2 3])
(2 3 4)
```

| Function | Description | Example |
|----------|-------------|---------|
| `beer.nrepl.simple/start!` | Start server; returns actual port | `(beer.nrepl.simple/start! 7889)` |
| `beer.nrepl.simple/stop!` | Stop server | `(beer.nrepl.simple/stop!)` |
| `beer.nrepl.simple/clients` | Active client count | `(beer.nrepl.simple/clients)` |

Both servers can run simultaneously on different ports — they have
independent state atoms. A common pattern is to run both: `beer.nrepl` on
7888 for Emacs, `beer.nrepl.simple` on 7889 for quick `nc` access.

### JSON (beer.json)

Require with `(require 'beer.json :as 'json)`.

| Function | Description | Example |
|----------|-------------|---------|
| `json/parse` | Parse JSON string to beerlang data | `(json/parse "{\"a\":1}")` → `{"a" 1}` |
| `json/emit` | Serialize beerlang data to JSON string | `(json/emit {:a 1})` → `"{\"a\":1}"` |

Implemented natively (`src/runtime/json.c`). `parse` gives maps with string
keys, vectors, fixnums (bigints past 61 bits), floats for anything with a
`.` or exponent, and handles `\uXXXX` escapes including surrogate pairs.
It is strict: trailing characters, leading zeros and control characters in
strings are errors. `emit` accepts maps, vectors, lists and sets (as
arrays), strings, keywords and symbols (as strings, namespace kept:
`:a/b` → `"a/b"`), chars, numbers, booleans and nil. Floats are written in
shortest round-trip form and stay floats (`10.0` → `10.0`); NaN/Infinity
and other types (atoms, functions, ...) are errors. All errors are
catchable with `try`/`catch`.

`beer.json.pure` (`lib/beer/json/pure.beer`) is a pure-beerlang
implementation with the same API and semantics, kept as the reference /
test oracle and as a fallback where the natives aren't available. It is
roughly 10–40× slower. Known differences: floats go through `str` (`%g`,
6 significant digits), error offsets are character indices (the natives
report bytes; equal on ASCII), and there is no nesting limit.

### Benchmarks (beer.bench)

`(bench/run-all benches opts prev)` runs micro-benchmarks and prints min and
median ns/op. A benchmark is `{:name "..." :f (fn [n] ...)}` where `:f` runs
the operation `n` times in its own loop; each is calibrated to about
`:target-ms` (100) per round and timed for `:rounds` (5) rounds after a
warm-up. `save-results` / `load-results` keep results as EDN; pass the
loaded map as `prev` to get a "vs prev" column (change in min ns/op).
`make bench` runs `tests/integration/benchmarks/run.beer` and compares with
the previous run (results in `.bench/`, kept across `make clean`).
`make bench REF=<sha>` builds that commit in `.bench/src` and runs the
current benchmark set against it, so two runs in a row compare two commits;
`EXTRA_CFLAGS=...` applies to that build too.

### HTTP Server (beer.http)

Require with `(require 'beer.http :as 'http)`.

| Function | Description | Example |
|----------|-------------|---------|
| `http/run-server` | Start HTTP server with handler | `(http/run-server handler {:port 8080})` |
| `http/handle-connection` | Serve one accepted connection | `(http/handle-connection handler conn opts)` |
| `http/wrap-content-type` | Middleware: set Content-Type header | `(http/wrap-content-type handler "text/html")` |

The handler receives a request map `{:method :uri :protocol :headers :body}`
(`:method` is a lower-case keyword such as `:get`; header names are
lower-cased strings) and returns a response map `{:status :headers :body}`.

Connections are persistent (RFC 9112 §9.3): HTTP/1.1 unless the client
sends `Connection: close`, HTTP/1.0 only with `Connection: keep-alive`.
A connection is closed after `:keep-alive-timeout` ms idle, after
`:max-requests` requests, when the handler's response has
`Connection: close`, and after any error response.

| Option | Default | Meaning |
|--------|---------|---------|
| `:port` | 8080 | Listen port (`run-server`) |
| `:keep-alive` | `true` | Allow persistent connections |
| `:keep-alive-timeout` | 5000 | Idle timeout in ms; also bounds each read within a request (408 on expiry) |
| `:max-requests` | 1000 | Requests per connection |
| `:max-headers` | 100 | Header fields per request (431 above it) |
| `:max-body` | 10 MiB | Request body limit in bytes (413 above it) |

Protocol handling: pipelined requests are answered in order; HEAD gets
GET's headers without a body; 1xx/204 responses carry no body or
Content-Length, 304 no body; `Expect: 100-continue` gets an interim
`100 Continue` before the body is read. Bodies need `Content-Length`
(`Transfer-Encoding` → 501); a missing `Host` on HTTP/1.1, bad or
conflicting `Content-Length`, whitespace before a header colon, or obs-fold
→ 400; non-HTTP/1.x → 505. Request bodies must be UTF-8 (strings are UTF-8).

Streams: `(set-read-timeout! stream ms)` makes `read-line` / `read-bytes` / `read-bytes!`
on a socket throw `"... timed out after N ms"` (catchable) if no data
arrives in time; `0`/`nil` disables it.

### Actor System (beer.hive)

Require with `(require 'beer.hive :as 'hive)`.

| Function | Description | Example |
|----------|-------------|---------|
| `hive/spawn-actor` | Spawn actor with handler and initial state | `(hive/spawn-actor handler {:count 0})` |
| `hive/send` | Send async message to actor | `(hive/send pid {:type :inc})` |
| `hive/ask` | Send message and await reply | `(hive/ask pid {:type :get})` |
| `hive/stop` | Stop an actor | `(hive/stop pid)` |
| `hive/whereis` | Look up actor by registered name | `(hive/whereis :counter)` |
| `hive/supervisor` | Create supervisor for child actors | `(hive/supervisor :one-for-one [...])` |

Actor handlers receive `(state msg)` and return `{:state new-state}` (or `{:state s :reply val}` for `ask`). Pass `{:name :some-name}` in opts to register.

#### Distributed nodes

| Function | Description | Example |
|----------|-------------|---------|
| `hive/start-node!` | Start this process's node (one per process); optional node id | `(hive/start-node! {:host "0.0.0.0" :port 7723 :secret "s"} "n1")` |
| `hive/connect-node!` | Connect to a peer and keep the connection up (heartbeats, reconnect) | `(hive/connect-node! "n2" "10.0.0.2" 7723)` |
| `hive/stop-node!` | Say goodbye to peers and stop | `(hive/stop-node!)` |
| `hive/monitor` / `hive/demonitor` | A channel that gets `{:type :down :node id}` if a remote actor's node goes away | `(hive/monitor {:node "n2" :actor "echo"})` |

A remote pid is `{:node "n2" :actor "echo"}` (a registered name);
`hive/send` and `hive/ask` take it like a local pid. Nodes authenticate with
an HMAC challenge on the shared secret; traffic isn't encrypted. Frames are
a varint length, a type byte and the EDN payload, at most 16 MiB.

By default nodes use host TCP (`beer.tcp`). `:transport` in the
`start-node!` config carries the traffic over anything else, such as an
OS's own network stack: a map of `:listen`, `:accept`, `:connect`,
`:read!` (like `read-bytes!`), `:write!` (a whole frame per call) and
`:close`, documented in `beer.hive.node`.
`tests/hive/mem_transport.beer` is a complete in-memory example.

---

## Standard Library (lib/core.beer)

### Macros

| Macro | Description | Example |
|-------|-------------|---------|
| `defn` | Define named function (optional docstring, multi-arity incl. one variadic arity `([a & more] ...)`) | `(defn add "Add two nums" [a b] (+ a b))` |
| `doc` | Print documentation for a symbol | `(doc add)` |
| `when` | Conditional without else branch | `(when (> x 0) (println "pos"))` |
| `if-let` | Bind and branch on truthiness | `(if-let [x (get m :a)] (inc x) 0)` |
| `when-let` | Bind and run body when truthy | `(when-let [[a b] (find-pair)] (+ a b))` |
| `and` | Short-circuit logical AND: first falsy value, else the last | `(and true 42)` → `42`, `(and nil 1)` → `nil` |
| `or` | Short-circuit logical OR | `(or nil false 42)` → `42` |
| `cond` | Multi-branch conditional | `(cond (< x 0) "neg" (> x 0) "pos" :else "zero")` |
| `->` | Thread-first | `(-> 5 (- 3) (* 2))` → `4` |
| `->>` | Thread-last | `(->> [1 2 3] (map inc) (filter odd?))` → `(3)` |
| `let` | Destructuring let bindings (vectors and maps; also in `fn` params, `loop` and `doseq`) | `(let [[a b] [1 2]] (+ a b))` → `3`, `(let [{:keys [x y] :or {y 0} :as m} {:x 1}] [x y])` → `[1 0]` |
| `with-open` | Auto-close resource | `(with-open [f (open "x" :read)] (read-line f))` |
| `ns` | Declare namespace with requires | `(ns my.lib (:require [other :as o]))` |
| `doseq` | Iterate sequence for side effects | `(doseq [x [1 2 3]] (println x))` |
| `dotimes` | Run body n times with i bound to 0 .. n-1 | `(dotimes [i 3] (println i))` |
| `with-out-str` | Evaluate body with `*out*` bound to a string stream; return what was printed | `(with-out-str (println "hi"))` → `"hi\n"` |
| `binding` | Task-local values for dynamic vars while the body runs (inherited by spawned tasks, restored after, also on throw) | `(binding [*out* f] (println "to f"))` |
| `set!` | Change the running task's binding of a dynamic var | `(binding [*x* 1] (set! *x* 2) *x*)` → `2` |

### Dynamic vars and metadata

`(def ^:dynamic *x* 1)` declares a dynamic var. `binding` gives the running
task its own value: bindings live in the task, so the body may yield, and
tasks spawned inside see them (Clojure's binding conveyance). Outside a
binding, `*x*` reads the root value; `def` sets the root, `set!` only works
inside a binding.

The reader takes `^:kw`, `^{...}` and `^Tag` metadata. On a `def`/`defn`
name it is merged into the var's metadata (`(defn ^:private f ...)`,
`:dynamic` makes the var dynamic). Symbols carry no metadata of their own,
so `^m sym` anywhere else is a compile error; on collections it is
dropped.

### Numeric

| Function | Description | Example |
|----------|-------------|---------|
| `inc` | Increment by 1 | `(inc 5)` → `6` |
| `dec` | Decrement by 1 | `(dec 5)` → `4` |
| `zero?` | Test for zero | `(zero? 0)` → `true` |
| `pos?` | Test positive | `(pos? 5)` → `true` |
| `neg?` | Test negative | `(neg? -1)` → `true` |
| `even?` | Test even | `(even? 4)` → `true` |
| `odd?` | Test odd | `(odd? 3)` → `true` |
| `max` | Maximum of values | `(max 1 3 2)` → `3` |
| `min` | Minimum of values | `(min 1 3 2)` → `1` |
| `abs` | Absolute value | `(abs -5)` → `5` |

### Comparison

| Function | Description | Example |
|----------|-------------|---------|
| `not=` | Not equal | `(not= 1 2)` → `true` |

### Function Utilities

| Function | Description | Example |
|----------|-------------|---------|
| `identity` | Return argument unchanged | `(identity 42)` → `42` |
| `constantly` | Return a function that always returns x | `((constantly 5) :any)` → `5` |
| `complement` | Negate a predicate | `((complement even?) 3)` → `true` |
| `comp` | Compose functions | `((comp inc inc) 0)` → `2` |
| `partial` | Partial application | `((partial + 10) 5)` → `15` |
| `juxt` | Apply multiple fns, return vector | `((juxt inc dec) 5)` → `[6 4]` |

### Sequence Functions

| Function | Description | Example |
|----------|-------------|---------|
| `map` | Transform each element | `(map inc [1 2 3])` → `(2 3 4)` |
| `filter` | Keep elements matching predicate | `(filter even? [1 2 3 4])` → `(2 4)` |
| `reduce` | Fold sequence with function | `(reduce + 0 [1 2 3])` → `6` |
| `second` | Second element | `(second [1 2 3])` → `2` |
| `ffirst` | First of first | `(ffirst [[1 2] [3]])` → `1` |
| `last` | Last element | `(last [1 2 3])` → `3` |
| `butlast` | All but last | `(butlast [1 2 3])` → `(1 2)` |
| `take` | Take first n elements | `(take 2 [1 2 3])` → `(1 2)` |
| `drop` | Drop first n elements | `(drop 2 [1 2 3])` → `(3)` |
| `take-while` | Take while predicate holds | `(take-while pos? [3 2 -1 4])` → `(3 2)` |
| `drop-while` | Drop while predicate holds | `(drop-while pos? [3 2 -1 4])` → `(-1 4)` |
| `partition` | Split into groups of n | `(partition 2 [1 2 3 4])` → `((1 2) (3 4))` |
| `range` | Generate number range | `(range 5)` → `(0 1 2 3 4)` |
| `repeat` | Repeat value n times | `(repeat 3 "x")` → `("x" "x" "x")` |
| `repeatedly` | Call fn n times | `(repeatedly 3 #(gensym))` |
| `reverse` | Reverse sequence | `(reverse [1 2 3])` → `(3 2 1)` |
| `into` | Pour elements into collection | `(into [] '(1 2 3))` → `[1 2 3]` |
| `some` | First truthy predicate result | `(some even? [1 3 4])` → `true` |
| `every?` | All match predicate | `(every? pos? [1 2 3])` → `true` |
| `not-any?` | None match predicate | `(not-any? neg? [1 2 3])` → `true` |
| `not-every?` | Not all match | `(not-every? even? [1 2])` → `true` |
| `frequencies` | Count occurrences | `(frequencies [:a :b :a])` → `{:a 2 :b 1}` |
| `group-by` | Group by function result | `(group-by even? [1 2 3 4])` → `{false (1 3) true (2 4)}` |
| `mapcat` | Map then concat | `(mapcat reverse [[1 2] [3 4]])` → `(2 1 4 3)` |
| `interleave` | Interleave two sequences | `(interleave [:a :b] [1 2])` → `(:a 1 :b 2)` |
| `zipmap` | Zip keys and values into map | `(zipmap [:a :b] [1 2])` → `{:a 1 :b 2}` |

### Map Functions

| Function | Description | Example |
|----------|-------------|---------|
| `get-in` | Nested lookup | `(get-in {:a {:b 1}} [:a :b])` → `1` |
| `assoc-in` | Nested associate | `(assoc-in {} [:a :b] 1)` → `{:a {:b 1}}` |
| `update` | Update value at key | `(update {:a 1} :a inc)` → `{:a 2}` |
| `update-in` | Nested update | `(update-in {:a {:b 1}} [:a :b] inc)` → `{:a {:b 2}}` |
| `merge` | Merge maps (last wins) | `(merge {:a 1} {:b 2})` → `{:a 1 :b 2}` |
| `select-keys` | Keep only specified keys | `(select-keys {:a 1 :b 2 :c 3} [:a :c])` → `{:a 1 :c 3}` |

### Sorting and Dedup

| Function | Description | Example |
|----------|-------------|---------|
| `sort` | Sort sequence (merge sort) | `(sort [3 1 2])` → `(1 2 3)` |
| `sort-by` | Sort by key function | `(sort-by count ["aa" "b" "ccc"])` → `("b" "aa" "ccc")` |
| `flatten` | Flatten nested sequences | `(flatten [[1 [2]] 3])` → `(1 2 3)` |
| `distinct` | Remove duplicates | `(distinct [1 2 1 3])` → `(1 2 3)` |

### Exception Helpers

| Function | Description | Example |
|----------|-------------|---------|
| `ex-info` | Create exception map | `(ex-info "oops" {:code 42})` → `{:type :error :message "oops" :data {:code 42}}` |

---

## Special Vars

| Var | Description |
|-----|-------------|
| `*ns*` | Current namespace name (symbol); dynamic: REPL sessions bind it, and `in-ns` changes the binding when there is one |
| `*in*` | Standard input stream (dynamic) |
| `*out*` | Standard output stream (dynamic) |
| `*err*` | Standard error stream (dynamic) |
| `*fs*` | File system hook, see I/O (dynamic) |
| `*loaded-libs*` | Map of loaded namespace files |
| `*load-path*` | Vector of library search paths (from `BEERPATH` env var + `"lib/"`; dynamic) |

---

## Bytecode Metaprogramming

`disasm` and `asm` expose the VM's bytecode representation as plain beerlang data, enabling inspection, transformation, and hand-crafted code generation.

### `disasm`

Decompile a bytecode function into a data map:

```clojure
(defn square [x] (* x x))
(disasm square)
;=> {:arity 1
;    :constants [*]
;    :code [[:ENTER 1] [:LOAD_LOCAL 0] [:LOAD_LOCAL 0]
;           [:LOAD_VAR 0] [:TAIL_CALL 2] [:RETURN]]}
```

- **`:arity`** — number of fixed parameters (-1 for variadic)
- **`:constants`** — constant pool (values referenced by index in `:code`)
- **`:code`** — vector of `[opcode-keyword operand ...]` tuples

### `asm`

Assemble a data map back into a callable function:

```clojure
(def sq (asm (disasm (fn [x] (* x x)))))
(sq 7)   ;=> 49
```

The map must have `:code`, `:constants`, and `:arity`. Round-tripping `(asm (disasm f))` produces an equivalent function.

The assembled code is verified before `asm` returns, because the VM does not
re-check it while running: every opcode must be one the VM executes, operands
must fit, jumps must land on instructions, the last instruction must not fall
through past the end (end with `:RETURN`, `:HALT`, `:JUMP` or `:THROW`),
constant indices must be in range and `:LOAD_VAR`/`:STORE_VAR` must name a
symbol. Otherwise `asm` throws, e.g.
`"asm: invalid bytecode: the last instruction (offset 3) falls through past the end of the code"`.
Stack depth and local indices are still checked at run time.

### Use cases

```clojure
;; Inspect what the compiler generates
(disasm (fn [x] (if (> x 0) x (- x))))

;; Transform a function's bytecode
(let [d (disasm my-fn)]
  (asm (assoc d :code (transform (:code d)))))
```

---

## Testing (beer.test)

Require with `(require 'beer.test :as 't)`.

| Macro/Function | Description | Example |
|----------------|-------------|---------|
| `deftest` | Define a named test | `(t/deftest my-test (t/is (= 1 1)))` |
| `is` | Assert a condition | `(t/is (= 4 (+ 2 2)))` |
| `testing` | Label a group of assertions | `(t/testing "addition" (t/is (= 2 (+ 1 1))))` |
| `run-tests` | Run all tests in current namespace | `(t/run-tests)` |

---

## C Foreign Function Interface (`beer.ffi`)

Requires `make CFFI=1` at build time (links `-lffi`). Without it, `beer.ffi` is not registered.

```clojure
(ns myscript (:require [beer.ffi :as ffi]))
```

### Low-level primitives

| Function | Signature | Description |
|----------|-----------|-------------|
| `ffi/open` | `(ffi/open path)` → cpointer | Load a shared library (`dlopen`) |
| `ffi/sym` | `(ffi/sym handle name)` → cpointer | Look up a symbol (`dlsym`) |
| `ffi/close` | `(ffi/close handle)` → nil | Unload library (`dlclose`) |
| `ffi/call` | `(ffi/call fn-ptr arg-types ret-type args)` → value | Call a C function via libffi |
| `ffi/malloc` | `(ffi/malloc n)` → cpointer | Allocate n zero-initialised bytes |
| `ffi/free` | `(ffi/free ptr)` → nil | Free a `ffi/malloc`'d pointer |
| `ffi/cget` | `(ffi/cget ptr type offset)` → value | Read a typed value from a raw pointer |
| `ffi/cset!` | `(ffi/cset! ptr type offset val)` → nil | Write a typed value to a raw pointer |
| `ffi/cpointer?` | `(ffi/cpointer? x)` → bool | True if x is a cpointer |
| `ffi/cnull?` | `(ffi/cnull? ptr)` → bool | True if ptr is nil or NULL |

**Type keywords** for `ffi/call`, `ffi/cget`, `ffi/cset!`:

| Keyword | C type |
|---------|--------|
| `:void` | `void` (return only) |
| `:bool` | `int` (0/1), marshalled to/from `true`/`false` |
| `:int8` `:uint8` | `int8_t` / `uint8_t` |
| `:int16` `:uint16` | `int16_t` / `uint16_t` |
| `:int32` `:uint32` | `int32_t` / `uint32_t` |
| `:int64` `:uint64` | `int64_t` / `uint64_t` |
| `:float` | `float` |
| `:double` | `double` |
| `:pointer` | `void*` — passed/returned as cpointer or nil |
| `:string` | `char*` — Beerlang string copied to null-terminated C string for the call |

### High-level macros

Use these with the `ffi/` alias:

**`ffi/def-cfn`** — bind a C function by name:
```clojure
(ffi/def-cfn sqrt "m" "sqrt" [:double] :double)
(sqrt 2.0)   ;=> 1.41421...
```
Args: `fn-name lib-name c-symbol arg-types ret-type`

**`ffi/def-cstruct`** — name a struct descriptor map:
```clojure
(ffi/def-cstruct Point {:size 16
                        :fields [{:name :x :type :double :offset 0}
                                 {:name :y :type :double :offset 8}]})
```

**`ffi/def-cstruct-accessors`** — generate helpers from a named struct:
```clojure
(ffi/def-cstruct-accessors Point)
;; generates: point-x, set-point-x!, point-y, set-point-y!, point-alloc, point-size
(def p (point-alloc))
(set-point-x! p 3.0)
(point-x p)   ;=> 3.0
(ffi/free p)
```

**`ffi/load-bindings`** — install all fns and structs from a binding map:
```clojure
(def libm (read-string (slurp "bindings/libm.beer")))
(ffi/load-bindings libm)
;; all :fns and :structs are now defined in the current namespace
```

### Utility functions

| Function | Description |
|----------|-------------|
| `ffi/lib-handle` | Return a cached dlopen handle (opens on first call, via `open-library`) |
| `ffi/open-library` | dlopen a library by short or file name; on Linux falls back to the versioned soname (`libm.so` → `libm.so.6`) |
| `ffi/find-library` | Resolve short name to platform file name (`"m"` → `"libm.dylib"` / `"libm.so"`); names with `/`, `.so` or `.dylib` pass through |
| `ffi/ldconfig-soname` | The versioned soname `ldconfig -p` lists (`"libm.so"` → `"libm.so.6"`), or nil |
| `ffi/current-abi` | ABI string for the current platform, e.g. `"arm64-darwin"` |

### Probe generator (`beer.ffi.probe`)

```clojure
(ns myscript (:require [beer.ffi.probe :as probe]))
```

| Function | Description |
|----------|-------------|
| `probe/generate-source` | Generate a C probe source string from a spec map |
| `probe/show-source` | Print generated C without compiling (REPL helper) |
| `probe/measure` | Compile and run a C probe; return measured struct layouts |
| `probe/write-bindings` | Measure and write a binding file to a path |

**Spec map keys:** `:headers` (list of `#include` names), `:structs` (list of `{:name :fields}`), `:fns` (verbatim function descriptors), `:cc` (compiler, default `"cc"`), `:cflags` (extra flags), `:library`, `:version` (for `:meta`).

**Binding file format:**
```clojure
{:meta    {:library "zlib" :version "1.3.1" :abi "arm64-darwin" :cc "cc" ...}
 :fns     [{:name "compress" :lib "z" :sym "compress" :args [...] :ret :int32} ...]
 :structs {"arm64-darwin" [{:name "z_stream" :size 112 :fields [...]}]}}
```
`:structs` is keyed by ABI string, allowing a single file to cover multiple platforms.

**`beer-probe` CLI** — generate binding files from a shell:
```bash
beer-probe spec.beer bindings/libz.beer   # write binding file
beer-probe spec.beer                       # print measured layouts to stdout
```
