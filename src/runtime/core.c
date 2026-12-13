/* Core Native Functions
 *
 * Essential native functions for beerlang runtime.
 * Currently includes arithmetic operations.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <inttypes.h>
#include <errno.h>
#include <time.h>
#include "native.h"
#include "vm.h"
#include "value.h"
#include "memory.h"
#include "docs.h"
#include "fixnum.h"
#include "bigint.h"
#include "bstring.h"
#include "cons.h"
#include "vector.h"
#include "hashmap.h"
#include "set.h"
#include "function.h"
#include "namespace.h"
#include "symbol.h"
#include "version.h"
#include "reader.h"
#include "compiler.h"
#include "stream.h"
#include "bytebuffer.h"
#include "task.h"
#include "channel.h"
#include "scheduler.h"
#include "io_reactor.h"
#include "tarindex.h"
#include "disasm.h"
#include "strbuilder.h"
#include "verify.h"
#include <fcntl.h>

/* Forward declarations */
Value native_load(VM* vm, int argc, Value* argv);
static Value native_request_interrupt(VM* vm, int argc, Value* argv);
static Value native_interrupt_task(VM* vm, int argc, Value* argv);
static Value native_current_task(VM* vm, int argc, Value* argv);
static Value native_compile(VM* vm, int argc, Value* argv);
static Value native_macroexpand_1(VM* vm, int argc, Value* argv);
static Value native_macroexpand(VM* vm, int argc, Value* argv);
static size_t value_sprint(Value v, char** buf, size_t* cap, size_t len);
static size_t sprint_coll_display(Value v, char** buf, size_t* cap, size_t len);
static size_t sprint_lit(const char* s, char** buf, size_t* cap, size_t len);

/* =================================================================
 * Arithmetic Operations
 * ================================================================= */

/* Helper: extract double from any numeric value */
static bool num_to_double(Value v, double* out) {
    if (is_float(v)) { *out = untag_float(v); return true; }
    if (is_fixnum(v)) { *out = (double)untag_fixnum(v); return true; }
    if (is_bigint(v)) { *out = bigint_to_double(v); return true; }
    return false;
}

/* Addition: (+) => 0, (+ x) => x, (+ x y ...) => sum */
static Value native_add(VM* vm, int argc, Value* argv) {
    if (argc == 0) return make_fixnum(0);
    if (argc == 1) { if (is_pointer(argv[0])) object_retain(argv[0]); return argv[0]; }

    Value result = argv[0];
    bool result_is_intermediate = false;
    bool result_is_float = is_float(result);

    for (int i = 1; i < argc; i++) {
        Value a = result;
        Value b = argv[i];

        /* Float promotion */
        if (result_is_float || is_float(b)) {
            double da, db;
            if (!num_to_double(a, &da) || !num_to_double(b, &db)) {
                if (result_is_intermediate) object_release(result);
                vm_error(vm, "+: arguments must be numbers");
                return VALUE_NIL;
            }
            if (result_is_intermediate) object_release(a);
            result = make_float(da + db);
            result_is_intermediate = false;
            result_is_float = true;
            continue;
        }

        if (is_fixnum(a) && is_fixnum(b)) {
            Value sum;
            if (!fixnum_add_checked(a, b, &sum)) {
                if (result_is_intermediate) object_release(a);
                result = sum;
                result_is_intermediate = false;
                continue;
            }
            Value a_big = bigint_from_fixnum(a);
            Value b_big = bigint_from_fixnum(b);
            Value big_result = bigint_add(a_big, b_big);
            object_release(a_big);
            object_release(b_big);
            if (result_is_intermediate) object_release(a);
            result = big_result;
            result_is_intermediate = true;
            continue;
        }

        if ((is_fixnum(a) || is_bigint(a)) && (is_fixnum(b) || is_bigint(b))) {
            Value a_big = is_fixnum(a) ? bigint_from_fixnum(a) : a;
            Value b_big = is_fixnum(b) ? bigint_from_fixnum(b) : b;
            Value big_result = bigint_add(a_big, b_big);
            if (is_fixnum(a)) object_release(a_big);
            if (is_fixnum(b)) object_release(b_big);
            if (result_is_intermediate) object_release(a);
            result = big_result;
            result_is_intermediate = true;
            continue;
        }

        if (result_is_intermediate) object_release(result);
        vm_error(vm, "+: arguments must be numbers");
        return VALUE_NIL;
    }

    return result;
}

/* Subtraction: (- x) => -x, (- x y ...) => x - y - ... */
static Value native_sub(VM* vm, int argc, Value* argv) {
    if (argc == 0) {
        vm_error(vm, "-: requires at least 1 argument");
        return VALUE_NIL;
    }

    /* (- x) => negation */
    if (argc == 1) {
        Value a = argv[0];
        if (is_float(a)) return make_float(-untag_float(a));
        if (is_fixnum(a)) {
            Value result;
            if (!fixnum_neg_checked(a, &result)) return result;
            Value a_big = bigint_from_fixnum(a);
            Value neg = bigint_neg(a_big);
            object_release(a_big);
            return neg;
        }
        if (is_bigint(a)) return bigint_neg(a);
        vm_error(vm, "-: argument must be a number");
        return VALUE_NIL;
    }

    Value result = argv[0];
    bool result_is_intermediate = false;
    bool result_is_float = is_float(result);

    for (int i = 1; i < argc; i++) {
        Value a = result;
        Value b = argv[i];

        if (result_is_float || is_float(b)) {
            double da, db;
            if (!num_to_double(a, &da) || !num_to_double(b, &db)) {
                if (result_is_intermediate) object_release(result);
                vm_error(vm, "-: arguments must be numbers");
                return VALUE_NIL;
            }
            if (result_is_intermediate) object_release(a);
            result = make_float(da - db);
            result_is_intermediate = false;
            result_is_float = true;
            continue;
        }

        if (is_fixnum(a) && is_fixnum(b)) {
            Value diff;
            if (!fixnum_sub_checked(a, b, &diff)) {
                if (result_is_intermediate) object_release(a);
                result = diff;
                result_is_intermediate = false;
                continue;
            }
            Value a_big = bigint_from_fixnum(a);
            Value b_big = bigint_from_fixnum(b);
            Value big_result = bigint_sub(a_big, b_big);
            object_release(a_big);
            object_release(b_big);
            if (result_is_intermediate) object_release(a);
            result = big_result;
            result_is_intermediate = true;
            continue;
        }

        if ((is_fixnum(a) || is_bigint(a)) && (is_fixnum(b) || is_bigint(b))) {
            Value a_big = is_fixnum(a) ? bigint_from_fixnum(a) : a;
            Value b_big = is_fixnum(b) ? bigint_from_fixnum(b) : b;
            Value big_result = bigint_sub(a_big, b_big);
            if (is_fixnum(a)) object_release(a_big);
            if (is_fixnum(b)) object_release(b_big);
            if (result_is_intermediate) object_release(a);
            result = big_result;
            result_is_intermediate = true;
            continue;
        }

        if (result_is_intermediate) object_release(result);
        vm_error(vm, "-: arguments must be numbers");
        return VALUE_NIL;
    }

    return result;
}

/* Multiplication: (*) => 1, (* x) => x, (* x y ...) => product */
static Value native_mul(VM* vm, int argc, Value* argv) {
    if (argc == 0) return make_fixnum(1);
    if (argc == 1) { if (is_pointer(argv[0])) object_retain(argv[0]); return argv[0]; }

    Value result = argv[0];
    bool result_is_intermediate = false;
    bool result_is_float = is_float(result);

    for (int i = 1; i < argc; i++) {
        Value a = result;
        Value b = argv[i];

        if (result_is_float || is_float(b)) {
            double da, db;
            if (!num_to_double(a, &da) || !num_to_double(b, &db)) {
                if (result_is_intermediate) object_release(result);
                vm_error(vm, "*: arguments must be numbers");
                return VALUE_NIL;
            }
            if (result_is_intermediate) object_release(a);
            result = make_float(da * db);
            result_is_intermediate = false;
            result_is_float = true;
            continue;
        }

        if (is_fixnum(a) && is_fixnum(b)) {
            Value prod;
            if (!fixnum_mul_checked(a, b, &prod)) {
                if (result_is_intermediate) object_release(a);
                result = prod;
                result_is_intermediate = false;
                continue;
            }
            Value a_big = bigint_from_fixnum(a);
            Value b_big = bigint_from_fixnum(b);
            Value big_result = bigint_mul(a_big, b_big);
            object_release(a_big);
            object_release(b_big);
            if (result_is_intermediate) object_release(a);
            result = big_result;
            result_is_intermediate = true;
            continue;
        }

        if ((is_fixnum(a) || is_bigint(a)) && (is_fixnum(b) || is_bigint(b))) {
            Value a_big = is_fixnum(a) ? bigint_from_fixnum(a) : a;
            Value b_big = is_fixnum(b) ? bigint_from_fixnum(b) : b;
            Value big_result = bigint_mul(a_big, b_big);
            if (is_fixnum(a)) object_release(a_big);
            if (is_fixnum(b)) object_release(b_big);
            if (result_is_intermediate) object_release(a);
            result = big_result;
            result_is_intermediate = true;
            continue;
        }

        if (result_is_intermediate) object_release(result);
        vm_error(vm, "*: arguments must be numbers");
        return VALUE_NIL;
    }

    return result;
}

/* Division: (/ & args) - variadic. Returns float for non-exact integer division. */
static Value native_div(VM* vm, int argc, Value* argv) {
    if (argc == 0) {
        vm_error(vm, "/: requires at least 1 argument");
        return VALUE_NIL;
    }

    /* (/ x) => 1/x (reciprocal) */
    if (argc == 1) {
        Value a = argv[0];
        double da;
        if (!num_to_double(a, &da)) {
            vm_error(vm, "/: argument must be a number");
            return VALUE_NIL;
        }
        if (da == 0.0) {
            vm_error(vm, "/: division by zero");
            return VALUE_NIL;
        }
        return make_float(1.0 / da);
    }

    /* (/ x y ...) => x / y / ... */
    Value result = argv[0];
    bool result_is_float = is_float(result);
    bool result_is_intermediate = false;

    for (int i = 1; i < argc; i++) {
        Value a = result;
        Value b = argv[i];

        /* Float path */
        if (result_is_float || is_float(b)) {
            double da, db;
            if (!num_to_double(a, &da) || !num_to_double(b, &db)) {
                if (result_is_intermediate) object_release(result);
                vm_error(vm, "/: arguments must be numbers");
                return VALUE_NIL;
            }
            if (db == 0.0) {
                if (result_is_intermediate) object_release(a);
                vm_error(vm, "/: division by zero");
                return VALUE_NIL;
            }
            if (result_is_intermediate) object_release(a);
            result = make_float(da / db);
            result_is_intermediate = false;
            result_is_float = true;
            continue;
        }

        /* Check for division by zero */
        if ((is_fixnum(b) && untag_fixnum(b) == 0) ||
            (is_bigint(b) && bigint_is_zero(b))) {
            if (result_is_intermediate) object_release(a);
            vm_error(vm, "/: division by zero");
            return VALUE_NIL;
        }

        /* Both fixnums */
        if (is_fixnum(a) && is_fixnum(b)) {
            int64_t av = untag_fixnum(a), bv = untag_fixnum(b);
            if (result_is_intermediate) object_release(a);
            if (av % bv != 0) {
                result = make_float((double)av / (double)bv);
                result_is_float = true;
            } else {
                result = make_fixnum(av / bv);
            }
            result_is_intermediate = false;
            continue;
        }

        /* At least one bigint */
        if (is_bigint(a) || is_bigint(b)) {
            Value a_big = is_fixnum(a) ? bigint_from_fixnum(a) : a;
            Value b_big = is_fixnum(b) ? bigint_from_fixnum(b) : b;
            Value big_result = bigint_div(a_big, b_big);
            if (is_fixnum(a)) object_release(a_big);
            if (is_fixnum(b)) object_release(b_big);
            if (result_is_intermediate) object_release(a);
            result = big_result;
            result_is_intermediate = true;
            continue;
        }

        if (result_is_intermediate) object_release(result);
        vm_error(vm, "/: arguments must be numbers");
        return VALUE_NIL;
    }

    return result;
}

/* mod: (mod a b) - modulus (result has sign of divisor, like Clojure) */
static Value native_mod(VM* vm, int argc, Value* argv) {
    if (argc != 2) {
        vm_error(vm, "mod: requires exactly 2 arguments");
        return VALUE_NIL;
    }
    if (!is_fixnum(argv[0]) || !is_fixnum(argv[1])) {
        vm_error(vm, "mod: arguments must be integers");
        return VALUE_NIL;
    }
    int64_t a = untag_fixnum(argv[0]);
    int64_t b = untag_fixnum(argv[1]);
    if (b == 0) {
        vm_error(vm, "mod: division by zero");
        return VALUE_NIL;
    }
    /* Clojure-style mod: result has sign of divisor */
    int64_t r = a % b;
    if (r != 0 && ((r ^ b) < 0)) r += b;
    return make_fixnum(r);
}

/* rem: (rem a b) - remainder (result has sign of dividend, like C %) */
static Value native_rem(VM* vm, int argc, Value* argv) {
    if (argc != 2) {
        vm_error(vm, "rem: requires exactly 2 arguments");
        return VALUE_NIL;
    }
    if (!is_fixnum(argv[0]) || !is_fixnum(argv[1])) {
        vm_error(vm, "rem: arguments must be integers");
        return VALUE_NIL;
    }
    int64_t a = untag_fixnum(argv[0]);
    int64_t b = untag_fixnum(argv[1]);
    if (b == 0) {
        vm_error(vm, "rem: division by zero");
        return VALUE_NIL;
    }
    return make_fixnum(a % b);
}

/* quot: (quot a b) - integer truncating division */
static Value native_quot(VM* vm, int argc, Value* argv) {
    if (argc != 2) {
        vm_error(vm, "quot: requires exactly 2 arguments");
        return VALUE_NIL;
    }
    Value a = argv[0], b = argv[1];

    /* Both fixnums */
    if (is_fixnum(a) && is_fixnum(b)) {
        int64_t bv = untag_fixnum(b);
        if (bv == 0) { vm_error(vm, "quot: division by zero"); return VALUE_NIL; }
        return make_fixnum(untag_fixnum(a) / bv);
    }

    /* Float → truncate to int */
    if (is_float(a) || is_float(b)) {
        double da, db;
        if (!num_to_double(a, &da) || !num_to_double(b, &db)) {
            vm_error(vm, "quot: arguments must be numbers");
            return VALUE_NIL;
        }
        if (db == 0.0) { vm_error(vm, "quot: division by zero"); return VALUE_NIL; }
        double q = da / db;
        return make_fixnum((int64_t)(q < 0 ? -(-q) : q));  /* trunc toward zero */
    }

    /* Bigint */
    if ((is_fixnum(a) || is_bigint(a)) && (is_fixnum(b) || is_bigint(b))) {
        Value a_big = is_fixnum(a) ? bigint_from_fixnum(a) : a;
        Value b_big = is_fixnum(b) ? bigint_from_fixnum(b) : b;
        if (bigint_is_zero(b_big)) {
            if (is_fixnum(a)) object_release(a_big);
            if (is_fixnum(b)) object_release(b_big);
            vm_error(vm, "quot: division by zero");
            return VALUE_NIL;
        }
        Value result = bigint_div(a_big, b_big);
        if (is_fixnum(a)) object_release(a_big);
        if (is_fixnum(b)) object_release(b_big);
        return result;
    }

    vm_error(vm, "quot: arguments must be numbers");
    return VALUE_NIL;
}

/* float?: (float? x) => true if x is a float */
static Value native_float_q(VM* vm, int argc, Value* argv) {
    if (argc != 1) { vm_error(vm, "float?: requires exactly 1 argument"); return VALUE_NIL; }
    return is_float(argv[0]) ? VALUE_TRUE : VALUE_FALSE;
}

/* int?: (int? x) => true if x is a fixnum or bigint */
static Value native_int_q(VM* vm, int argc, Value* argv) {
    if (argc != 1) { vm_error(vm, "int?: requires exactly 1 argument"); return VALUE_NIL; }
    return (is_fixnum(argv[0]) || is_bigint(argv[0])) ? VALUE_TRUE : VALUE_FALSE;
}

/* float: (float x) => coerce to float */
static Value native_float(VM* vm, int argc, Value* argv) {
    if (argc != 1) { vm_error(vm, "float: requires exactly 1 argument"); return VALUE_NIL; }
    double d;
    if (!num_to_double(argv[0], &d)) {
        vm_error(vm, "float: argument must be a number");
        return VALUE_NIL;
    }
    return make_float(d);
}

/* int: (int x) => coerce to fixnum (truncate toward zero) */
static Value native_int(VM* vm, int argc, Value* argv) {
    if (argc != 1) { vm_error(vm, "int: requires exactly 1 argument"); return VALUE_NIL; }
    Value v = argv[0];
    if (is_fixnum(v)) return v;
    if (is_float(v)) return make_fixnum((int64_t)untag_float(v));
    if (is_char(v)) return make_fixnum((int64_t)untag_char(v));
    if (is_bigint(v)) {
        int64_t n;
        if (bigint_to_int64(v, &n)) return make_fixnum(n);
        vm_error(vm, "int: bigint too large for fixnum");
        return VALUE_NIL;
    }
    vm_error(vm, "int: argument must be a number or char");
    return VALUE_NIL;
}

/* =================================================================
 * I/O Functions
 * ================================================================= */

/* Stream bound to *out*, resolved like any unqualified symbol: current
 * namespace first, then beer.core. Falls back to stdout. */
static Value current_out(void) {
    Value sym = symbol_intern("*out*");
    Var* var = namespace_lookup(namespace_registry_current(global_namespace_registry), sym);
    if (!var) var = namespace_lookup(namespace_registry_get_core(global_namespace_registry), sym);
    Value out = var ? var_get_value(var) : VALUE_NIL;
    return is_stream(out) ? out : stream_get_stdout();
}

/* Write data to a stream from a native. Inside a task, a non-blocking stream
 * never stalls the thread: when the kernel buffer is full the task parks
 * until the fd is writable and the native is retried, with its data already
 * buffered (vm->write_resumed) so it isn't written twice. Flushes when
 * `drain` is set, a full buffer is pending, or a line-buffered stream gets a
 * newline. Returns false when the native must return at once (parked, or an
 * error was thrown). */
static bool native_stream_write(VM* vm, const char* who, Value stream,
                                const char* data, size_t len, bool drain) {
    Stream* st = (Stream*)untag_pointer(stream);
    bool resumed = vm->write_resumed;
    vm->write_resumed = false;
    char msg[160];
    if (st->closed || !st->writable) {
        snprintf(msg, sizeof(msg), "%s: stream is %s", who, st->closed ? "closed" : "not writable");
        vm_throw_error(vm, msg);
        return false;
    }
    if (!resumed && stream_append(stream, data, len) != 0) {
        snprintf(msg, sizeof(msg), "%s: out of memory", who);
        vm_throw_error(vm, msg);
        return false;
    }
    drain = drain || st->write_len >= STREAM_BUF_SIZE ||
            (st->line_buffered && len > 0 && memchr(data, '\n', len));
    if (!drain) return true;

    int rc;
    if (st->nonblocking && scheduler_can_park(vm)) {
        rc = stream_flush_nb(stream);
        if (rc == STREAM_WOULDBLOCK) {
            vm->write_resumed = true;
            scheduler_park_native(vm, st->fd, true);
            return false;
        }
    } else {
        rc = stream_flush(stream) == 0 ? STREAM_OK : STREAM_ERROR;
    }
    if (rc == STREAM_OK) return true;
    snprintf(msg, sizeof(msg), "%s: write failed: %s", who, strerror(errno));
    vm_throw_error(vm, msg);
    return false;
}

/* print/println/prn: render all args, then write them in one go so a parked
 * write retries the whole call cleanly */
static Value print_args(VM* vm, const char* who, int argc, Value* argv,
                        bool readable, bool newline) {
    size_t cap = 64, len = 0;
    char* buf = xmalloc(cap);
    for (int i = 0; i < argc; i++) {
        if (i > 0) len = sprint_lit(" ", &buf, &cap, len);
        len = readable ? value_sprint_readable(argv[i], &buf, &cap, len)
                       : value_sprint(argv[i], &buf, &cap, len);
    }
    if (newline) len = sprint_lit("\n", &buf, &cap, len);
    native_stream_write(vm, who, current_out(), buf, len, true);
    free(buf);
    return VALUE_NIL;
}

static Value native_print(VM* vm, int argc, Value* argv) {
    return print_args(vm, "print", argc, argv, false, false);
}

/* Println: (println arg1 arg2 ...) - prints values with newline */
static Value native_println(VM* vm, int argc, Value* argv) {
    return print_args(vm, "println", argc, argv, false, true);
}

/* =================================================================
 * Comparison Functions
 * ================================================================= */

/* Helper: compare two numeric values. Returns -2 on type error. */
static int compare_numbers(Value a, Value b) {
    /* Float promotion */
    if (is_float(a) || is_float(b)) {
        double da, db;
        if (!num_to_double(a, &da) || !num_to_double(b, &db)) return -2;
        return (da < db) ? -1 : (da > db) ? 1 : 0;
    }
    if (is_fixnum(a) && is_fixnum(b)) {
        int64_t av = untag_fixnum(a), bv = untag_fixnum(b);
        return (av < bv) ? -1 : (av > bv) ? 1 : 0;
    }
    if ((is_fixnum(a) || is_bigint(a)) && (is_fixnum(b) || is_bigint(b))) {
        Value a_big = is_fixnum(a) ? bigint_from_fixnum(a) : a;
        Value b_big = is_fixnum(b) ? bigint_from_fixnum(b) : b;
        int cmp = bigint_cmp(a_big, b_big);
        if (is_fixnum(a)) object_release(a_big);
        if (is_fixnum(b)) object_release(b_big);
        return cmp;
    }
    return -2; /* type error */
}

static int sign_of(int64_t x) { return (x > 0) - (x < 0); }

/* Three-way comparison with Clojure's ordering: nil sorts first, then
 * values compare within their kind -- numbers across fixnum/float/bigint,
 * false < true, chars by codepoint, strings/keywords/symbols
 * lexicographically, vectors by length then element-wise. Returns false
 * if a and b aren't comparable (e.g. a string and a number). */
static bool compare_values(Value a, Value b, int* out) {
    if (is_nil(a) || is_nil(b)) {
        *out = is_nil(a) ? (is_nil(b) ? 0 : -1) : 1;
        return true;
    }
    int n = compare_numbers(a, b);
    if (n != -2) { *out = sign_of(n); return true; }

    bool a_bool = is_true(a) || is_false(a);
    bool b_bool = is_true(b) || is_false(b);
    if (a_bool && b_bool) { *out = (int)is_true(a) - (int)is_true(b); return true; }
    if (is_char(a) && is_char(b)) {
        *out = sign_of((int64_t)untag_char(a) - (int64_t)untag_char(b));
        return true;
    }
    if (!is_pointer(a) || !is_pointer(b) || object_type(a) != object_type(b)) return false;

    switch (object_type(a)) {
        case TYPE_STRING:  *out = sign_of(string_cmp(a, b)); return true;
        case TYPE_KEYWORD: *out = sign_of(strcmp(keyword_name(a), keyword_name(b))); return true;
        case TYPE_SYMBOL:  *out = sign_of(strcmp(symbol_name(a), symbol_name(b))); return true;
        case TYPE_VECTOR: {
            size_t la = vector_length(a), lb = vector_length(b);
            if (la != lb) { *out = la < lb ? -1 : 1; return true; }
            for (size_t i = 0; i < la; i++) {
                if (!compare_values(vector_get(a, i), vector_get(b, i), out)) return false;
                if (*out != 0) return true;
            }
            *out = 0;
            return true;
        }
        default:
            return false;
    }
}

/* compare: (compare a b) => negative, zero or positive (-1/0/1) */
static Value native_compare(VM* vm, int argc, Value* argv) {
    if (argc != 2) {
        vm_error(vm, "compare: requires exactly 2 arguments");
        return VALUE_NIL;
    }
    int result;
    if (!compare_values(argv[0], argv[1], &result)) {
        char msg[128];
        snprintf(msg, sizeof(msg), "compare: cannot compare %s with %s",
                 value_type_name(argv[0]), value_type_name(argv[1]));
        vm_error(vm, msg);
        return VALUE_NIL;
    }
    return make_fixnum(result);
}

/* ----------------------------------------------------------------
 * Native sort fast path: stable bottom-up merge sort with
 * compare_values. Same order, stability and errors as the beerlang
 * sort with `compare`, without a closure call per comparison.
 * ---------------------------------------------------------------- */

typedef struct { Value key; Value val; } SortItem;
typedef struct { bool failed; Value a, b; } SortCtx;

static int sort_cmp(SortCtx* ctx, Value a, Value b) {
    int r = 0;
    if (!ctx->failed && !compare_values(a, b, &r)) {
        ctx->failed = true;
        ctx->a = a;
        ctx->b = b;
    }
    return r;
}

static void merge_sort_items(SortItem* items, size_t n, SortCtx* ctx) {
    if (n < 2) return;
    SortItem* tmp = xmalloc(n * sizeof(SortItem));
    for (size_t width = 1; width < n && !ctx->failed; width *= 2) {
        for (size_t lo = 0; lo < n; lo += 2 * width) {
            size_t mid = lo + width < n ? lo + width : n;
            size_t hi = lo + 2 * width < n ? lo + 2 * width : n;
            size_t i = lo, j = mid, k = lo;
            while (i < mid && j < hi) {
                /* Take from the right only if strictly smaller: stable */
                tmp[k++] = sort_cmp(ctx, items[j].key, items[i].key) < 0 ? items[j++] : items[i++];
            }
            while (i < mid) tmp[k++] = items[i++];
            while (j < hi) tmp[k++] = items[j++];
        }
        memcpy(items, tmp, n * sizeof(SortItem));
    }
    free(tmp);
}

/* Elements of coll as SortItems (key = val = element). Values are borrowed
 * from coll, which the caller keeps alive. Sets *ok = false on an
 * unsupported collection. */
static SortItem* sort_items_from(Value coll, size_t* n, bool* ok) {
    *n = 0;
    *ok = true;
    if (is_nil(coll)) return NULL;
    SortItem* items = NULL;
    if (is_vector(coll) || is_set(coll)) {
        Value vec = is_set(coll) ? set_elements(coll) : coll;
        *n = vector_length(vec);
        items = xmalloc((*n ? *n : 1) * sizeof(SortItem));
        for (size_t i = 0; i < *n; i++) {
            items[i].key = items[i].val = vector_get(vec, i);
        }
        if (is_set(coll)) object_release(vec);   /* elements live in the set */
    } else if (is_cons(coll)) {
        *n = (size_t)list_length(coll);
        items = xmalloc((*n ? *n : 1) * sizeof(SortItem));
        size_t i = 0;
        for (Value c = coll; is_cons(c); c = cdr(c), i++) {
            items[i].key = items[i].val = car(c);
        }
    } else if (is_string(coll)) {
        *n = string_char_length(coll);
        items = xmalloc((*n ? *n : 1) * sizeof(SortItem));
        for (size_t i = 0; i < *n; i++) {
            items[i].key = items[i].val = make_char(string_char_at(coll, i));
        }
    } else {
        *ok = false;
    }
    return items;
}

/* Sort items and return a list of their vals, or report a compare error. */
static Value sort_items_to_list(VM* vm, SortItem* items, size_t n) {
    SortCtx ctx = { false, VALUE_NIL, VALUE_NIL };
    merge_sort_items(items, n, &ctx);
    if (ctx.failed) {
        char msg[128];
        snprintf(msg, sizeof(msg), "compare: cannot compare %s with %s",
                 value_type_name(ctx.a), value_type_name(ctx.b));
        vm_error(vm, msg);
        return VALUE_NIL;
    }
    Value* vals = xmalloc((n ? n : 1) * sizeof(Value));
    for (size_t i = 0; i < n; i++) vals[i] = items[i].val;
    Value result = list_from_array(vals, n);
    free(vals);
    return result;
}

static Value native_seq_internal(VM* vm, int argc, Value* argv);

/* __sort-native: (__sort-native coll) => coll's elements sorted by compare */
static Value native_sort_native(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "sort: requires exactly 1 collection");
        return VALUE_NIL;
    }
    size_t n;
    bool ok;
    /* A map sorts its [k v] entries, which must outlive the items */
    Value coll = is_hashmap(argv[0]) ? native_seq_internal(vm, 1, argv) : argv[0];
    SortItem* items = sort_items_from(coll, &n, &ok);
    if (!ok) {
        vm_error(vm, "sort: argument must be a vector, list, set, map, string or nil");
        return VALUE_NIL;
    }
    Value result = sort_items_to_list(vm, items, n);
    free(items);
    if (!value_identical(coll, argv[0])) object_release(coll);
    return result;
}

/* __sort-pairs-native: (__sort-pairs-native pairs) where each pair is
 * [key x] => the x's, ordered by compare on their keys. sort-by builds
 * the pairs so keyfn runs once per element. */
static Value native_sort_pairs_native(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "sort-by: requires exactly 1 collection of pairs");
        return VALUE_NIL;
    }
    size_t n;
    bool ok;
    SortItem* items = sort_items_from(argv[0], &n, &ok);
    if (!ok) {
        vm_error(vm, "sort-by: argument must be a vector, list, set or nil");
        return VALUE_NIL;
    }
    for (size_t i = 0; i < n; i++) {
        Value pair = items[i].val;
        if (!is_vector(pair) || vector_length(pair) != 2) {
            free(items);
            vm_error(vm, "sort-by: internal error, expected [key value] pairs");
            return VALUE_NIL;
        }
        items[i].key = vector_get(pair, 0);
        items[i].val = vector_get(pair, 1);
    }
    Value result = sort_items_to_list(vm, items, n);
    free(items);
    return result;
}

/* Equality: (= a b ...) - true if all values are equal */
static Value native_eq(VM* vm, int argc, Value* argv) {
    if (argc < 2) {
        vm_error(vm, "=: requires at least 2 arguments");
        return VALUE_NIL;
    }

    for (int i = 0; i < argc - 1; i++) {
        if (!value_equal(argv[i], argv[i + 1])) return VALUE_FALSE;
    }
    return VALUE_TRUE;
}

/* Less than: (< a b ...) - true if strictly increasing */
static Value native_lt(VM* vm, int argc, Value* argv) {
    if (argc < 2) {
        vm_error(vm, "<: requires at least 2 arguments");
        return VALUE_NIL;
    }

    for (int i = 0; i < argc - 1; i++) {
        int cmp = compare_numbers(argv[i], argv[i + 1]);
        if (cmp == -2) {
            vm_error(vm, "<: arguments must be numbers");
            return VALUE_NIL;
        }
        if (cmp >= 0) return VALUE_FALSE;
    }
    return VALUE_TRUE;
}

/* Greater than: (> a b ...) - true if strictly decreasing */
static Value native_gt(VM* vm, int argc, Value* argv) {
    if (argc < 2) {
        vm_error(vm, ">: requires at least 2 arguments");
        return VALUE_NIL;
    }

    for (int i = 0; i < argc - 1; i++) {
        int cmp = compare_numbers(argv[i], argv[i + 1]);
        if (cmp == -2) {
            vm_error(vm, ">: arguments must be numbers");
            return VALUE_NIL;
        }
        if (cmp <= 0) return VALUE_FALSE;
    }
    return VALUE_TRUE;
}

/* Less than or equal: (<= a b ...) - true if non-decreasing */
static Value native_lte(VM* vm, int argc, Value* argv) {
    if (argc < 2) {
        vm_error(vm, "<=: requires at least 2 arguments");
        return VALUE_NIL;
    }

    for (int i = 0; i < argc - 1; i++) {
        int cmp = compare_numbers(argv[i], argv[i + 1]);
        if (cmp == -2) {
            vm_error(vm, "<=: arguments must be numbers");
            return VALUE_NIL;
        }
        if (cmp > 0) return VALUE_FALSE;
    }
    return VALUE_TRUE;
}

/* Greater than or equal: (>= a b ...) - true if non-increasing */
static Value native_gte(VM* vm, int argc, Value* argv) {
    if (argc < 2) {
        vm_error(vm, ">=: requires at least 2 arguments");
        return VALUE_NIL;
    }

    for (int i = 0; i < argc - 1; i++) {
        int cmp = compare_numbers(argv[i], argv[i + 1]);
        if (cmp == -2) {
            vm_error(vm, ">=: arguments must be numbers");
            return VALUE_NIL;
        }
        if (cmp < 0) return VALUE_FALSE;
    }
    return VALUE_TRUE;
}

/* =================================================================
 * Collection Functions
 * ================================================================= */

/* list: (list & args) => create a list from args */
static Value native_list(VM* vm, int argc, Value* argv) {
    (void)vm;
    if (argc == 0) return VALUE_NIL;
    return list_from_array(argv, argc);
}

/* vector: (vector & args) => create a vector from args */
static Value native_vector(VM* vm, int argc, Value* argv) {
    (void)vm;
    return vector_from_array(argv, argc);
}

/* hash-map: (hash-map k1 v1 k2 v2 ...) => create a hashmap */
static Value native_hash_map(VM* vm, int argc, Value* argv) {
    if (argc % 2 != 0) {
        vm_error(vm, "hash-map: requires even number of arguments");
        return VALUE_NIL;
    }
    Value vec = vector_from_array(argv, argc);
    Value map = hashmap_from_vec(vec);
    object_release(vec);
    return map;
}

/* cons: (cons x coll) => prepend x to coll */
static Value native_cons(VM* vm, int argc, Value* argv) {
    if (argc != 2) {
        vm_error(vm, "cons: requires exactly 2 arguments");
        return VALUE_NIL;
    }
    Value x = argv[0];
    Value coll = argv[1];

    /* If coll is a vector, convert to list first */
    if (is_vector(coll)) {
        Value lst = vector_to_list(coll);
        Value result = cons(x, lst);
        object_release(lst);
        return result;
    }

    /* coll must be a list (cons or nil) */
    if (!is_nil(coll) && !is_cons(coll)) {
        vm_error(vm, "cons: second argument must be a sequence");
        return VALUE_NIL;
    }
    return cons(x, coll);
}

/* first: (first coll) => first element of list or vector or string */
static Value native_first(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "first: requires exactly 1 argument");
        return VALUE_NIL;
    }
    Value coll = argv[0];
    if (is_nil(coll)) return VALUE_NIL;
    if (is_cons(coll)) { Value v = car(coll); if (is_pointer(v)) object_retain(v); return v; }
    if (is_vector(coll)) {
        if (vector_length(coll) == 0) return VALUE_NIL;
        Value v = vector_first(coll); if (is_pointer(v)) object_retain(v); return v;
    }
    if (is_string(coll)) {
        if (string_char_length(coll) == 0) return VALUE_NIL;
        return make_char(string_char_at(coll, 0));
    }
    if (is_set(coll)) {
        if (set_count(coll) == 0) return VALUE_NIL;
        Value elems = set_elements(coll);
        Value v = vector_get(elems, 0);
        if (is_pointer(v)) object_retain(v);
        object_release(elems);
        return v;
    }
    if (is_hashmap(coll)) {
        if (hashmap_size(coll) == 0) return VALUE_NIL;
        Value entries = hashmap_entries(coll);
        Value v = vector_get(entries, 0);
        object_retain(v);
        object_release(entries);
        return v;
    }
    vm_error(vm, "first: argument must be a sequence");
    return VALUE_NIL;
}

/* rest: (rest coll) => all but first element */
static Value native_rest(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "rest: requires exactly 1 argument");
        return VALUE_NIL;
    }
    Value coll = argv[0];
    if (is_nil(coll)) return VALUE_NIL;
    if (is_cons(coll)) { Value v = cdr(coll); if (is_pointer(v)) object_retain(v); return v; }
    if (is_vector(coll)) {
        size_t len = vector_length(coll);
        if (len <= 1) return VALUE_NIL;
        Value result = vector_slice(coll, 1, len);
        Value lst = vector_to_list(result);
        object_release(result);
        return lst;
    }
    if (is_string(coll)) {
        size_t len = string_char_length(coll);
        if (len <= 1) return VALUE_NIL;
        /* Build cons list of remaining chars */
        Value result = VALUE_NIL;
        for (size_t i = len - 1; i >= 1; i--) {
            Value ch = make_char(string_char_at(coll, i));
            Value new_result = cons(ch, result);
            if (is_pointer(result)) object_release(result);
            result = new_result;
        }
        return result;
    }
    if (is_set(coll)) {
        size_t len = set_count(coll);
        if (len <= 1) return VALUE_NIL;
        Value elems = set_elements(coll);
        Value tail = vector_slice(elems, 1, len);
        Value lst = vector_to_list(tail);
        object_release(tail);
        object_release(elems);
        return lst;
    }
    if (is_hashmap(coll)) {
        size_t len = hashmap_size(coll);
        if (len <= 1) return VALUE_NIL;
        Value entries = hashmap_entries(coll);
        Value tail = vector_slice(entries, 1, len);
        Value lst = vector_to_list(tail);
        object_release(tail);
        object_release(entries);
        return lst;
    }
    vm_error(vm, "rest: argument must be a sequence");
    return VALUE_NIL;
}

/* nth: (nth coll n) => nth element */
static Value native_nth(VM* vm, int argc, Value* argv) {
    if (argc != 2 && argc != 3) {
        vm_error(vm, "nth: requires 2 or 3 arguments");
        return VALUE_NIL;
    }
    Value coll = argv[0];
    Value idx_val = argv[1];
    if (!is_fixnum(idx_val)) {
        vm_error(vm, "nth: index must be an integer");
        return VALUE_NIL;
    }
    if (!is_nil(coll) && !is_cons(coll) && !is_vector(coll) && !is_string(coll)) {
        vm_error(vm, "nth: argument must be a sequence");
        return VALUE_NIL;
    }
    int64_t idx = untag_fixnum(idx_val);
    size_t len = is_nil(coll)    ? 0
               : is_cons(coll)   ? list_length(coll)
               : is_vector(coll) ? vector_length(coll)
               : string_char_length(coll);
    if (idx < 0 || (size_t)idx >= len) {
        if (argc == 3) {
            if (is_pointer(argv[2])) object_retain(argv[2]);
            return argv[2];
        }
        vm_error(vm, "nth: index out of bounds");
        return VALUE_NIL;
    }

    if (is_string(coll)) return make_char(string_char_at(coll, (size_t)idx));
    Value v = is_cons(coll) ? list_nth(coll, (size_t)idx) : vector_get(coll, (size_t)idx);
    if (is_pointer(v)) object_retain(v);
    return v;
}

/* count: (count coll) => number of elements */
static Value native_count(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "count: requires exactly 1 argument");
        return VALUE_NIL;
    }
    Value coll = argv[0];
    if (is_nil(coll)) return make_fixnum(0);
    if (is_cons(coll)) return make_fixnum(list_length(coll));
    if (is_vector(coll)) return make_fixnum((int64_t)vector_length(coll));
    if (is_hashmap(coll)) return make_fixnum((int64_t)hashmap_size(coll));
    if (is_set(coll)) return make_fixnum((int64_t)set_count(coll));
    if (is_string(coll)) return make_fixnum((int64_t)string_char_length(coll));
    vm_error(vm, "count: argument must be a collection or nil");
    return VALUE_NIL;
}

/* conj: (conj coll item) => add item to collection */
static Value native_conj(VM* vm, int argc, Value* argv) {
    if (argc < 2) {
        vm_error(vm, "conj: requires at least 2 arguments");
        return VALUE_NIL;
    }
    Value coll = argv[0];

    if (is_nil(coll)) {
        /* nil treated as empty list — conj prepends */
        Value result = VALUE_NIL;
        for (int i = argc - 1; i >= 1; i--) {
            Value new_result = cons(argv[i], result);
            if (i < argc - 1) object_release(result);
            result = new_result;
        }
        return result;
    }

    if (is_cons(coll)) {
        /* Lists: conj prepends */
        Value result = coll;
        object_retain(result);
        for (int i = 1; i < argc; i++) {
            Value new_result = cons(argv[i], result);
            object_release(result);
            result = new_result;
        }
        return result;
    }

    if (is_vector(coll)) {
        /* Vectors: conj appends */
        Value result = vector_clone(coll);
        for (int i = 1; i < argc; i++) {
            vector_push(result, argv[i]);
        }
        return result;
    }

    if (is_hashmap(coll)) {
        /* Maps: conj expects [k v] vectors */
        Value result = coll;
        object_retain(result);
        for (int i = 1; i < argc; i++) {
            if (!is_vector(argv[i]) || vector_length(argv[i]) != 2) {
                object_release(result);
                vm_error(vm, "conj: map entries must be [key value] vectors");
                return VALUE_NIL;
            }
            Value next = hashmap_assoc(result, vector_get(argv[i], 0), vector_get(argv[i], 1));
            object_release(result);
            result = next;
        }
        return result;
    }

    if (is_set(coll)) {
        Value result = coll;
        object_retain(result);
        for (int i = 1; i < argc; i++) {
            Value next = set_conj(result, argv[i]);
            object_release(result);
            result = next;
        }
        return result;
    }

    vm_error(vm, "conj: first argument must be a collection or nil");
    return VALUE_NIL;
}

/* empty?: (empty? coll) => true if coll has no elements or is nil */
static Value native_empty_q(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "empty?: requires exactly 1 argument");
        return VALUE_NIL;
    }
    Value coll = argv[0];
    if (is_nil(coll)) return VALUE_TRUE;
    if (is_cons(coll)) return VALUE_FALSE; /* a cons is never empty */
    if (is_vector(coll)) return vector_length(coll) == 0 ? VALUE_TRUE : VALUE_FALSE;
    if (is_hashmap(coll)) return hashmap_size(coll) == 0 ? VALUE_TRUE : VALUE_FALSE;
    if (is_set(coll)) return set_count(coll) == 0 ? VALUE_TRUE : VALUE_FALSE;
    if (is_string(coll)) return string_char_length(coll) == 0 ? VALUE_TRUE : VALUE_FALSE;
    vm_error(vm, "empty?: argument must be a collection or nil");
    return VALUE_NIL;
}

/* get: (get coll key) or (get coll key default) */
static Value native_get(VM* vm, int argc, Value* argv) {
    if (argc < 2 || argc > 3) {
        vm_error(vm, "get: requires 2 or 3 arguments");
        return VALUE_NIL;
    }
    Value coll = argv[0];
    Value key = argv[1];
    Value default_val = (argc == 3) ? argv[2] : VALUE_NIL;

    if (is_nil(coll)) { if (is_pointer(default_val)) object_retain(default_val); return default_val; }

    if (is_hashmap(coll)) {
        Value v = hashmap_get_default(coll, key, default_val);
        if (is_pointer(v)) object_retain(v);
        return v;
    }

    if (is_set(coll)) {
        Value v = set_contains(coll, key) ? set_get(coll, key) : default_val;
        if (is_pointer(v)) object_retain(v);
        return v;
    }

    /* Vectors support integer index lookup */
    if (is_vector(coll) && is_fixnum(key)) {
        int64_t idx = untag_fixnum(key);
        if (idx >= 0 && (size_t)idx < vector_length(coll)) {
            Value v = vector_get(coll, (size_t)idx);
            if (is_pointer(v)) object_retain(v);
            return v;
        }
        if (is_pointer(default_val)) object_retain(default_val);
        return default_val;
    }

    if (is_string(coll) && is_fixnum(key)) {
        int64_t idx = untag_fixnum(key);
        if (idx >= 0 && (size_t)idx < string_char_length(coll))
            return make_char(string_char_at(coll, (size_t)idx));
    }

    /* Like Clojure: anything else (numbers, keywords, fns...) has no keys */
    if (is_pointer(default_val)) object_retain(default_val);
    return default_val;
}

/* assoc: (assoc map k v ...) => new map with k->v added */
static Value native_assoc(VM* vm, int argc, Value* argv) {
    if (argc < 3 || (argc - 1) % 2 != 0) {
        vm_error(vm, "assoc: requires a map and even number of key-value args");
        return VALUE_NIL;
    }
    Value coll = argv[0];
    if (is_vector(coll)) {
        Value result = coll;
        object_retain(result);
        for (int i = 1; i < argc; i += 2) {
            if (!is_fixnum(argv[i])) {
                object_release(result);
                vm_error(vm, "assoc: vector index must be an integer");
                return VALUE_NIL;
            }
            int64_t idx = untag_fixnum(argv[i]);
            if (idx < 0 || (size_t)idx > vector_length(result)) {
                object_release(result);
                vm_error(vm, "assoc: vector index out of bounds");
                return VALUE_NIL;
            }
            Value next = vector_assoc_n(result, (size_t)idx, argv[i + 1]);
            object_release(result);
            result = next;
        }
        return result;
    }
    if (!is_hashmap(coll) && !is_nil(coll)) {
        vm_error(vm, "assoc: first argument must be a map, vector or nil");
        return VALUE_NIL;
    }
    Value result = is_nil(coll) ? hashmap_create_default() : coll;
    if (!is_nil(coll)) object_retain(result);
    for (int i = 1; i < argc; i += 2) {
        Value next = hashmap_assoc(result, argv[i], argv[i + 1]);
        object_release(result);
        result = next;
    }
    return result;
}

/* __seq: (__seq coll) => a vector as a list, anything else unchanged.
 * Lets lib/core.beer walk a vector with O(1) `rest` after one O(n)
 * conversion; `rest` on a vector copies the remainder every call. */
static Value native_seq_internal(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "__seq: requires exactly 1 argument");
        return VALUE_NIL;
    }
    Value coll = argv[0];
    if (is_vector(coll)) return vector_to_list(coll);
    if (is_set(coll)) {
        Value elems = set_elements(coll);
        Value lst = vector_to_list(elems);
        object_release(elems);
        return lst;
    }
    if (is_hashmap(coll)) {
        Value entries = hashmap_entries(coll);
        Value lst = vector_to_list(entries);
        object_release(entries);
        return lst;
    }
    if (is_pointer(coll)) object_retain(coll);
    return coll;
}

/* seq: (seq coll) => nil if coll is empty, else a list of its elements:
 * [k v] entries for a map, characters for a string */
static Value native_seq(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "seq: requires exactly 1 argument");
        return VALUE_NIL;
    }
    Value coll = argv[0];
    if (is_nil(coll) || is_cons(coll)) {
        if (is_pointer(coll)) object_retain(coll);
        return coll;
    }
    if (is_string(coll)) {
        Value result = VALUE_NIL;
        for (size_t i = string_char_length(coll); i > 0; i--) {
            Value next = cons(make_char(string_char_at(coll, i - 1)), result);
            if (is_pointer(result)) object_release(result);
            result = next;
        }
        return result;
    }
    if (!is_vector(coll) && !is_set(coll) && !is_hashmap(coll)) {
        vm_error(vm, "seq: argument must be a collection, string or nil");
        return VALUE_NIL;
    }
    return native_seq_internal(vm, argc, argv);
}

/* hash-set: (hash-set & xs) => set of the args (what #{...} reads as) */
static Value native_hash_set(VM* vm, int argc, Value* argv) {
    (void)vm;
    return set_from_array(argv, (size_t)argc);
}

/* set: (set coll) => set of coll's elements (vector, list, set, string, nil) */
static Value native_set(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "set: requires exactly 1 argument");
        return VALUE_NIL;
    }
    Value coll = argv[0];
    if (is_nil(coll)) return set_create();
    if (is_set(coll)) { object_retain(coll); return coll; }
    if (is_vector(coll)) {
        Value result = set_create();
        size_t n = vector_length(coll);
        for (size_t i = 0; i < n; i++) {
            Value next = set_conj(result, vector_get(coll, i));
            object_release(result);
            result = next;
        }
        return result;
    }
    if (is_cons(coll)) {
        Value result = set_create();
        for (Value c = coll; is_cons(c); c = cdr(c)) {
            Value next = set_conj(result, car(c));
            object_release(result);
            result = next;
        }
        return result;
    }
    if (is_string(coll)) {
        Value result = set_create();
        size_t n = string_char_length(coll);
        for (size_t i = 0; i < n; i++) {
            Value next = set_conj(result, make_char(string_char_at(coll, i)));
            object_release(result);
            result = next;
        }
        return result;
    }
    vm_error(vm, "set: argument must be a vector, list, set, string or nil");
    return VALUE_NIL;
}

/* disj: (disj set & xs) => set without xs */
static Value native_disj(VM* vm, int argc, Value* argv) {
    if (argc < 1) {
        vm_error(vm, "disj: requires a set");
        return VALUE_NIL;
    }
    if (is_nil(argv[0])) return VALUE_NIL;
    if (!is_set(argv[0])) {
        vm_error(vm, "disj: first argument must be a set");
        return VALUE_NIL;
    }
    Value result = argv[0];
    object_retain(result);
    for (int i = 1; i < argc; i++) {
        Value next = set_disj(result, argv[i]);
        object_release(result);
        result = next;
    }
    return result;
}

static Value native_set_q(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "set?: requires exactly 1 argument");
        return VALUE_NIL;
    }
    return is_set(argv[0]) ? VALUE_TRUE : VALUE_FALSE;
}

/* peek: (peek coll) => last of a vector, first of a list, nil for nil */
static Value native_peek(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "peek: requires exactly 1 argument");
        return VALUE_NIL;
    }
    Value coll = argv[0];
    Value x;
    if (is_nil(coll)) return VALUE_NIL;
    if (is_vector(coll)) {
        x = vector_last(coll);
    } else if (is_cons(coll)) {
        x = car(coll);
    } else {
        vm_error(vm, "peek: argument must be a vector or list");
        return VALUE_NIL;
    }
    if (is_pointer(x)) object_retain(x);
    return x;
}

/* pop: (pop coll) => vector without its last element, list without its first */
static Value native_pop(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "pop: requires exactly 1 argument");
        return VALUE_NIL;
    }
    Value coll = argv[0];
    if (is_vector(coll)) {
        if (vector_length(coll) == 0) {
            vm_error(vm, "pop: can't pop an empty vector");
            return VALUE_NIL;
        }
        return vector_pop_persistent(coll);
    }
    if (is_cons(coll)) {
        Value rest = cdr(coll);
        if (is_pointer(rest)) object_retain(rest);
        return rest;
    }
    if (is_nil(coll)) {
        vm_error(vm, "pop: can't pop an empty list");
        return VALUE_NIL;
    }
    vm_error(vm, "pop: argument must be a vector or list");
    return VALUE_NIL;
}

/* subvec: (subvec v start) / (subvec v start end) => copy of the range */
static Value native_subvec(VM* vm, int argc, Value* argv) {
    if (argc < 2 || argc > 3 || !is_vector(argv[0]) || !is_fixnum(argv[1]) ||
        (argc == 3 && !is_fixnum(argv[2]))) {
        vm_error(vm, "subvec: requires a vector, a start index and an optional end index");
        return VALUE_NIL;
    }
    int64_t len = (int64_t)vector_length(argv[0]);
    int64_t start = untag_fixnum(argv[1]);
    int64_t end = argc == 3 ? untag_fixnum(argv[2]) : len;
    if (start < 0 || end > len || start > end) {
        vm_error(vm, "subvec: index out of bounds");
        return VALUE_NIL;
    }
    return vector_slice(argv[0], (size_t)start, (size_t)end);
}

/* dissoc: (dissoc map k ...) => new map with keys removed */
static Value native_dissoc(VM* vm, int argc, Value* argv) {
    if (argc < 2) {
        vm_error(vm, "dissoc: requires at least 2 arguments");
        return VALUE_NIL;
    }
    Value coll = argv[0];
    if (!is_hashmap(coll)) {
        vm_error(vm, "dissoc: first argument must be a map");
        return VALUE_NIL;
    }
    Value result = coll;
    object_retain(result);
    for (int i = 1; i < argc; i++) {
        Value next = hashmap_dissoc(result, argv[i]);
        object_release(result);
        result = next;
    }
    return result;
}

/* keys: (keys map) => list of keys */
static Value native_keys(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "keys: requires exactly 1 argument");
        return VALUE_NIL;
    }
    if (is_nil(argv[0])) return VALUE_NIL;
    if (!is_hashmap(argv[0])) {
        vm_error(vm, "keys: argument must be a map");
        return VALUE_NIL;
    }
    Value keys_vec = hashmap_keys(argv[0]);
    Value result = vector_to_list(keys_vec);
    object_release(keys_vec);
    return result;
}

/* vals: (vals map) => list of values */
static Value native_vals(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "vals: requires exactly 1 argument");
        return VALUE_NIL;
    }
    if (is_nil(argv[0])) return VALUE_NIL;
    if (!is_hashmap(argv[0])) {
        vm_error(vm, "vals: argument must be a map");
        return VALUE_NIL;
    }
    Value vals_vec = hashmap_values(argv[0]);
    Value result = vector_to_list(vals_vec);
    object_release(vals_vec);
    return result;
}

/* contains?: (contains? map key) => true if map has key */
static Value native_contains_q(VM* vm, int argc, Value* argv) {
    if (argc != 2) {
        vm_error(vm, "contains?: requires exactly 2 arguments");
        return VALUE_NIL;
    }
    Value coll = argv[0];
    Value key = argv[1];
    if (is_nil(coll)) return VALUE_FALSE;
    if (is_hashmap(coll)) {
        return hashmap_contains(coll, key) ? VALUE_TRUE : VALUE_FALSE;
    }
    if (is_set(coll)) {
        return set_contains(coll, key) ? VALUE_TRUE : VALUE_FALSE;
    }
    /* Vectors: contains? checks if index is valid */
    if (is_vector(coll) && is_fixnum(key)) {
        int64_t idx = untag_fixnum(key);
        return (idx >= 0 && (size_t)idx < vector_length(coll)) ? VALUE_TRUE : VALUE_FALSE;
    }
    vm_error(vm, "contains?: first argument must be a map or vector");
    return VALUE_NIL;
}

/* concat: (concat & seqs) => concatenate lists */
static Value native_concat(VM* vm, int argc, Value* argv) {
    (void)vm;
    Value result = VALUE_NIL;
    for (int i = 0; i < argc; i++) {
        Value seq = argv[i];
        if (is_nil(seq)) continue;

        /* Convert vectors to lists */
        Value lst;
        bool needs_release = false;
        if (is_cons(seq)) {
            lst = seq;
        } else if (is_vector(seq)) {
            lst = vector_to_list(seq);
            needs_release = true;
        } else {
            if (is_pointer(result)) object_release(result);
            vm_error(vm, "concat: arguments must be sequences");
            return VALUE_NIL;
        }

        if (is_nil(result)) {
            result = lst;
            if (!needs_release && is_pointer(result)) object_retain(result);
        } else {
            Value appended = list_append(result, lst);
            object_release(result);
            if (needs_release) object_release(lst);
            result = appended;
        }
    }
    return result;
}

/* =================================================================
 * Type Predicate Functions
 * ================================================================= */

static Value native_nil_q(VM* vm, int argc, Value* argv) {
    if (argc != 1) { vm_error(vm, "nil?: requires exactly 1 argument"); return VALUE_NIL; }
    return is_nil(argv[0]) ? VALUE_TRUE : VALUE_FALSE;
}

static Value native_number_q(VM* vm, int argc, Value* argv) {
    if (argc != 1) { vm_error(vm, "number?: requires exactly 1 argument"); return VALUE_NIL; }
    return (is_fixnum(argv[0]) || is_float(argv[0]) || is_bigint(argv[0])) ? VALUE_TRUE : VALUE_FALSE;
}

static Value native_string_q(VM* vm, int argc, Value* argv) {
    if (argc != 1) { vm_error(vm, "string?: requires exactly 1 argument"); return VALUE_NIL; }
    return (is_pointer(argv[0]) && object_type(argv[0]) == TYPE_STRING) ? VALUE_TRUE : VALUE_FALSE;
}

static Value native_symbol_q(VM* vm, int argc, Value* argv) {
    if (argc != 1) { vm_error(vm, "symbol?: requires exactly 1 argument"); return VALUE_NIL; }
    return (is_pointer(argv[0]) && object_type(argv[0]) == TYPE_SYMBOL) ? VALUE_TRUE : VALUE_FALSE;
}

static Value native_keyword_q(VM* vm, int argc, Value* argv) {
    if (argc != 1) { vm_error(vm, "keyword?: requires exactly 1 argument"); return VALUE_NIL; }
    return (is_pointer(argv[0]) && object_type(argv[0]) == TYPE_KEYWORD) ? VALUE_TRUE : VALUE_FALSE;
}

static Value native_list_q(VM* vm, int argc, Value* argv) {
    if (argc != 1) { vm_error(vm, "list?: requires exactly 1 argument"); return VALUE_NIL; }
    return (is_nil(argv[0]) || is_cons(argv[0])) ? VALUE_TRUE : VALUE_FALSE;
}

static Value native_vector_q(VM* vm, int argc, Value* argv) {
    if (argc != 1) { vm_error(vm, "vector?: requires exactly 1 argument"); return VALUE_NIL; }
    return is_vector(argv[0]) ? VALUE_TRUE : VALUE_FALSE;
}

static Value native_map_q(VM* vm, int argc, Value* argv) {
    if (argc != 1) { vm_error(vm, "map?: requires exactly 1 argument"); return VALUE_NIL; }
    return is_hashmap(argv[0]) ? VALUE_TRUE : VALUE_FALSE;
}

static Value native_fn_q(VM* vm, int argc, Value* argv) {
    if (argc != 1) { vm_error(vm, "fn?: requires exactly 1 argument"); return VALUE_NIL; }
    return (is_function(argv[0]) || is_native_function(argv[0])) ? VALUE_TRUE : VALUE_FALSE;
}

/* =================================================================
 * Utility Functions
 * ================================================================= */

/* not: (not x) => boolean negation (nil and false are falsy) */
static Value native_not(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "not: requires exactly 1 argument");
        return VALUE_NIL;
    }
    /* nil and false are falsy, everything else is truthy */
    return (is_nil(argv[0]) || is_false(argv[0])) ? VALUE_TRUE : VALUE_FALSE;
}

/* Helper: append string representation of a value to a buffer.
 * Returns new length. Buffer is reallocated as needed. */
static size_t value_sprint(Value v, char** buf, size_t* cap, size_t len) {
    char tmp[64];
    const char* s = NULL;
    size_t slen = 0;
    char* owned = NULL;   /* heap-allocated s, freed after appending */

    if (is_nil(v)) {
        s = "nil"; slen = 3;
    } else if (is_true(v)) {
        s = "true"; slen = 4;
    } else if (is_false(v)) {
        s = "false"; slen = 5;
    } else if (is_fixnum(v)) {
        slen = (size_t)snprintf(tmp, sizeof(tmp), "%" PRId64, untag_fixnum(v));
        s = tmp;
    } else if (is_float(v)) {
        slen = (size_t)snprintf(tmp, sizeof(tmp), "%g", untag_float(v));
        s = tmp;
    } else if (is_char(v)) {
        uint32_t c = untag_char(v);
        slen = (size_t)utf8_encode(c, tmp);
        tmp[slen] = '\0';
        s = tmp;
    } else if (is_pointer(v)) {
        uint8_t type = object_type(v);
        switch (type) {
            case TYPE_STRING:
                s = string_cstr(v);
                slen = string_byte_length(v);
                break;
            case TYPE_SYMBOL:
                s = symbol_str(v);
                slen = strlen(s);
                break;
            case TYPE_KEYWORD:
                /* Include the leading colon */
                slen = (size_t)snprintf(tmp, sizeof(tmp), ":%s", keyword_str(v));
                s = tmp;
                break;
            case TYPE_BIGINT:
                owned = bigint_to_string(v, 10);
                s = owned;
                slen = strlen(owned);
                break;
            case TYPE_STRBUILDER:
                s = ((StringBuilder*)untag_pointer(v))->data;
                slen = ((StringBuilder*)untag_pointer(v))->len;
                break;
            case TYPE_CONS:
            case TYPE_VECTOR:
            case TYPE_HASHMAP:
            case TYPE_SET:
                return sprint_coll_display(v, buf, cap, len);
            default:
                /* Functions, atoms, tasks, ...: same as the REPL shows them */
                return value_sprint_readable(v, buf, cap, len);
        }
    } else {
        s = "#<unknown>"; slen = 10;
    }

    /* Ensure capacity */
    while (len + slen + 1 > *cap) {
        *cap = (*cap < 64) ? 64 : *cap * 2;
        *buf = xrealloc(*buf, *cap);
    }
    memcpy(*buf + len, s, slen);
    free(owned);
    return len + slen;
}

static size_t sprint_lit(const char* s, char** buf, size_t* cap, size_t len) {
    size_t slen = strlen(s);
    while (len + slen + 1 > *cap) {
        *cap = (*cap < 64) ? 64 : *cap * 2;
        *buf = xrealloc(*buf, *cap);
    }
    memcpy(*buf + len, s, slen);
    return len + slen;
}

/* Display-mode rendering of a collection (what print/println show):
 * elements are rendered with value_sprint, so strings and chars inside
 * appear raw, like Clojure's (println ["a" \b]) => [a b]. */
static size_t sprint_coll_display(Value v, char** buf, size_t* cap, size_t len) {
    uint8_t t = object_type(v);
    if (t == TYPE_CONS) {
        len = sprint_lit("(", buf, cap, len);
        for (Value c = v; is_cons(c); c = cdr(c)) {
            if (c.as.object != v.as.object) len = sprint_lit(" ", buf, cap, len);
            len = value_sprint(car(c), buf, cap, len);
        }
        return sprint_lit(")", buf, cap, len);
    }
    if (t == TYPE_VECTOR) {
        len = sprint_lit("[", buf, cap, len);
        size_t n = vector_length(v);
        for (size_t i = 0; i < n; i++) {
            if (i > 0) len = sprint_lit(" ", buf, cap, len);
            len = value_sprint(vector_get(v, i), buf, cap, len);
        }
        return sprint_lit("]", buf, cap, len);
    }
    if (t == TYPE_SET) {
        Value elems = set_elements(v);
        size_t n = vector_length(elems);
        len = sprint_lit("#{", buf, cap, len);
        for (size_t i = 0; i < n; i++) {
            if (i > 0) len = sprint_lit(" ", buf, cap, len);
            len = value_sprint(vector_get(elems, i), buf, cap, len);
        }
        object_release(elems);
        return sprint_lit("}", buf, cap, len);
    }
    /* TYPE_HASHMAP */
    Value keys = hashmap_keys(v);
    size_t n = vector_length(keys);
    len = sprint_lit("{", buf, cap, len);
    for (size_t i = 0; i < n; i++) {
        Value k = vector_get(keys, i);
        if (i > 0) len = sprint_lit(", ", buf, cap, len);
        len = value_sprint(k, buf, cap, len);
        len = sprint_lit(" ", buf, cap, len);
        len = value_sprint(hashmap_get(v, k), buf, cap, len);
    }
    object_release(keys);
    return sprint_lit("}", buf, cap, len);
}

static bool is_collection(Value v) {
    if (!is_pointer(v)) return false;
    uint8_t t = object_type(v);
    return t == TYPE_CONS || t == TYPE_VECTOR || t == TYPE_HASHMAP || t == TYPE_SET;
}

/* str: (str & args) => concatenate string representations.
 * Like Clojure, a collection argument renders readably ((str ["a"]) is
 * "[\"a\"]"); a top-level string or char is appended raw. */
static Value native_str(VM* vm, int argc, Value* argv) {
    (void)vm;
    if (argc == 0) return string_from_cstr("");

    size_t cap = 64;
    char* buf = xmalloc(cap);
    size_t len = 0;

    for (int i = 0; i < argc; i++) {
        if (is_nil(argv[i])) continue;   /* (str nil) is "" as in Clojure */
        len = is_collection(argv[i])
            ? value_sprint_readable(argv[i], &buf, &cap, len)
            : value_sprint(argv[i], &buf, &cap, len);
    }
    buf[len] = '\0';

    Value result = string_from_buffer(buf, len);
    free(buf);
    return result;
}

/* Optional namespace argument of (symbol ns name) / (keyword ns name):
 * nil or a string. Returns false (with vm_error) on a bad type. */
static bool ns_arg(VM* vm, const char* who, Value v, const char** out) {
    if (is_nil(v)) { *out = NULL; return true; }
    if (is_string(v)) { *out = string_cstr(v); return true; }
    char buf[96];
    snprintf(buf, sizeof(buf), "%s: namespace must be a string or nil", who);
    vm_error(vm, buf);
    return false;
}

/* symbol: (symbol name) or (symbol ns name) */
static Value native_symbol(VM* vm, int argc, Value* argv) {
    if (argc < 1 || argc > 2) {
        vm_error(vm, "symbol: requires 1 or 2 arguments");
        return VALUE_NIL;
    }
    Value x = argv[argc - 1];
    if (argc == 1 && is_pointer(x) && object_type(x) == TYPE_SYMBOL) {
        return x;
    }
    if (!is_string(x)) {
        vm_error(vm, "symbol: name must be a string");
        return VALUE_NIL;
    }
    const char* ns = NULL;
    if (argc == 2 && !ns_arg(vm, "symbol", argv[0], &ns)) return VALUE_NIL;
    return ns ? symbol_intern_ns(ns, string_cstr(x)) : symbol_intern(string_cstr(x));
}

/* name: (name x) => string name of symbol or keyword */
static Value native_name(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "name: requires exactly 1 argument");
        return VALUE_NIL;
    }
    Value x = argv[0];
    if (is_string(x)) { object_retain(x); return x; }  /* strings return themselves */
    if (is_pointer(x)) {
        uint8_t t = object_type(x);
        if (t == TYPE_SYMBOL)
            return string_from_cstr(symbol_name(x));
        if (t == TYPE_KEYWORD)
            return string_from_cstr(keyword_name(x));
    }
    vm_error(vm, "name: argument must be a symbol, keyword, or string");
    return VALUE_NIL;
}

/* namespace: (namespace x) => namespace string of a symbol/keyword, or nil */
static Value native_namespace(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "namespace: requires exactly 1 argument");
        return VALUE_NIL;
    }
    Value x = argv[0];
    if (is_pointer(x) && (object_type(x) == TYPE_SYMBOL || object_type(x) == TYPE_KEYWORD)) {
        bool sym = object_type(x) == TYPE_SYMBOL;
        if (!(sym ? symbol_has_namespace(x) : keyword_has_namespace(x))) return VALUE_NIL;
        const char* full = sym ? symbol_str(x) : keyword_str(x);
        return string_from_buffer(full, strchr(full, '/') - full);
    }
    vm_error(vm, "namespace: argument must be a symbol or keyword");
    return VALUE_NIL;
}

/* keyword: (keyword name) or (keyword ns name) */
static Value native_keyword(VM* vm, int argc, Value* argv) {
    if (argc < 1 || argc > 2) {
        vm_error(vm, "keyword: requires 1 or 2 arguments");
        return VALUE_NIL;
    }
    Value x = argv[argc - 1];
    if (argc == 1) {
        if (is_pointer(x) && object_type(x) == TYPE_KEYWORD) return x;
        if (is_pointer(x) && object_type(x) == TYPE_SYMBOL) return keyword_intern(symbol_str(x));
        if (is_string(x)) return keyword_intern(string_cstr(x));
        vm_error(vm, "keyword: argument must be a string, symbol, or keyword");
        return VALUE_NIL;
    }
    if (!is_string(x)) {
        vm_error(vm, "keyword: name must be a string");
        return VALUE_NIL;
    }
    const char* ns = NULL;
    if (!ns_arg(vm, "keyword", argv[0], &ns)) return VALUE_NIL;
    return ns ? keyword_intern_ns(ns, string_cstr(x)) : keyword_intern(string_cstr(x));
}

/* gensym: (gensym) or (gensym prefix) => unique symbol */
static int gensym_counter = 0;
static Value native_gensym(VM* vm, int argc, Value* argv) {
    (void)vm;
    const char* prefix = "G__";
    if (argc == 1 && is_pointer(argv[0]) && object_type(argv[0]) == TYPE_STRING) {
        prefix = string_cstr(argv[0]);
    }
    char buf[128];
    snprintf(buf, sizeof(buf), "%s%d", prefix, gensym_counter++);
    Value s = symbol_intern(buf);
    if (is_pointer(s)) object_retain(s);
    return s;
}

/* type: (type x) => keyword describing the type */
static Value native_type(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "type: requires exactly 1 argument");
        return VALUE_NIL;
    }
    Value v = argv[0];
    const char* name;

    if (is_nil(v))          name = "nil";
    else if (is_bool(v))    name = "boolean";
    else if (is_fixnum(v))  name = "fixnum";
    else if (is_float(v))   name = "float";
    else if (is_char(v))    name = "char";
    else if (is_pointer(v)) {
        uint8_t type = object_type(v);
        switch (type) {
            case TYPE_BIGINT:    name = "bigint";    break;
            case TYPE_STRING:    name = "string";    break;
            case TYPE_SYMBOL:    name = "symbol";    break;
            case TYPE_KEYWORD:   name = "keyword";   break;
            case TYPE_CONS:      name = "list";      break;
            case TYPE_VECTOR:    name = "vector";    break;
            case TYPE_HASHMAP:   name = "map";       break;
            case TYPE_SET:       name = "set";       break;
            case TYPE_FUNCTION:  name = "function";  break;
            case TYPE_NATIVE_FN: name = "function";  break;
            case TYPE_ATOM:      name = "atom";      break;
            case TYPE_VAR:       name = "var";       break;
            case TYPE_STRBUILDER: name = "string-builder"; break;
            default:             name = "unknown";   break;
        }
    } else {
        name = "unknown";
    }

    Value kw = keyword_intern(name);
    if (is_pointer(kw)) object_retain(kw);
    return kw;
}

/* Make ns current. When the running task has *ns* bound (a REPL session,
 * a load), only that binding changes; otherwise the global current
 * namespace and the root of *ns* */
static void set_current_ns(Namespace* ns) {
    Var* ns_var = namespace_ns_var();
    if (ns_var && var_is_bound(ns_var)) {
        var_set_binding(ns_var, symbol_intern(ns->name));
        return;
    }
    namespace_registry_set_current(global_namespace_registry, ns);
    Namespace* core_ns = namespace_registry_get_core(global_namespace_registry);
    if (core_ns) namespace_define(core_ns, symbol_intern("*ns*"), symbol_intern(ns->name));
}

/* Sets the binding of *ns* when one is active, else the global current ns */
void core_set_current_ns(Namespace* ns) {
    set_current_ns(ns);
}

/* ---- Dynamic vars: binding, set!, ^:dynamic (lib/core.beer macros) ---- */

/* Resolve sym as the caller's code would: aliases and unqualified names
 * against its home namespace, then beer.core */
static Var* resolve_caller_var(VM* vm, Value sym) {
    Namespace* home = vm_code_home_ns(vm);
    if (symbol_has_namespace(sym)) {
        const char* s = symbol_str(sym);
        const char* slash = strchr(s, '/');
        char ns_name[256];
        size_t len = (size_t)(slash - s);
        if (len >= sizeof(ns_name)) return NULL;
        memcpy(ns_name, s, len);
        ns_name[len] = '\0';
        const char* resolved = home ? namespace_resolve_alias(home, symbol_intern(ns_name)) : NULL;
        Namespace* ns = namespace_registry_get(global_namespace_registry, resolved ? resolved : ns_name);
        return ns ? namespace_lookup(ns, symbol_intern(slash + 1)) : NULL;
    }
    Var* var = home ? namespace_lookup(home, sym) : NULL;
    if (!var) var = namespace_lookup(namespace_registry_get_core(global_namespace_registry), sym);
    return var;
}

static Task* current_task(void) {
    return global_scheduler ? global_scheduler->current : NULL;
}

/* (__push-bindings ['a va 'b vb]) => the task's previous bindings, after
 * binding a and b (dynamic vars) in the running task */
static Value native_push_bindings(VM* vm, int argc, Value* argv) {
    char buf[256];
    if (argc != 1 || !is_pointer(argv[0]) || object_type(argv[0]) != TYPE_VECTOR ||
        vector_length(argv[0]) % 2 != 0) {
        vm_error(vm, "binding: requires a vector of var/value pairs");
        return VALUE_NIL;
    }
    Task* t = current_task();
    if (!t) {
        vm_error(vm, "binding: only inside a task");
        return VALUE_NIL;
    }
    Value prev = t->bindings;
    Value next;
    if (is_pointer(prev)) { next = prev; object_retain(next); }
    else next = hashmap_create_default();
    for (size_t i = 0; i < vector_length(argv[0]); i += 2) {
        Value sym = vector_get(argv[0], i);
        Var* var = is_pointer(sym) && object_type(sym) == TYPE_SYMBOL ? resolve_caller_var(vm, sym) : NULL;
        if (!var || !var->is_dynamic) {
            if (!var) snprintf(buf, sizeof(buf), "binding: unable to resolve var: %s",
                               is_pointer(sym) && object_type(sym) == TYPE_SYMBOL ? symbol_str(sym) : "?");
            else snprintf(buf, sizeof(buf), "binding: can't dynamically bind non-dynamic var: %s",
                          symbol_str(sym));
            object_release(next);
            vm_throw_error(vm, buf);
            return VALUE_NIL;
        }
        Value updated = hashmap_assoc(next, var_binding_key(var), vector_get(argv[0], i + 1));
        object_release(next);
        next = updated;
    }
    t->bindings = next;
    return prev;  /* the task's reference, handed to the caller */
}

/* (__pop-bindings prev) — restore what __push-bindings returned */
static Value native_pop_bindings(VM* vm, int argc, Value* argv) {
    Task* t = current_task();
    if (argc != 1 || !t) {
        vm_error(vm, "__pop-bindings: requires the previous bindings, inside a task");
        return VALUE_NIL;
    }
    Value old = t->bindings;
    t->bindings = argv[0];
    if (is_pointer(argv[0])) object_retain(argv[0]);
    if (is_pointer(old)) object_release(old);
    return VALUE_NIL;
}

/* (__set! 'x v) — set a dynamic var's binding in the running task */
static Value native_set_bang(VM* vm, int argc, Value* argv) {
    char buf[256];
    if (argc != 2 || !is_pointer(argv[0]) || object_type(argv[0]) != TYPE_SYMBOL) {
        vm_error(vm, "set!: usage (set! var-symbol value)");
        return VALUE_NIL;
    }
    Var* var = resolve_caller_var(vm, argv[0]);
    if (!var) {
        snprintf(buf, sizeof(buf), "set!: unable to resolve var: %s", symbol_str(argv[0]));
        vm_throw_error(vm, buf);
        return VALUE_NIL;
    }
    if (!var->is_dynamic || !var_is_bound(var)) {
        snprintf(buf, sizeof(buf), "set!: can't change/establish root binding of %s (not bound with binding)",
                 symbol_str(argv[0]));
        vm_throw_error(vm, buf);
        return VALUE_NIL;
    }
    var_set_binding(var, argv[1]);
    if (is_pointer(argv[1])) object_retain(argv[1]);
    return argv[1];
}

/* (__def-meta! 'x m) — merge m into var x's metadata after (def ^m x ...);
 * :dynamic makes it a dynamic var */
static Value native_def_meta(VM* vm, int argc, Value* argv) {
    if (argc != 2 || !is_pointer(argv[0]) || object_type(argv[0]) != TYPE_SYMBOL || !is_hashmap(argv[1])) {
        vm_error(vm, "__def-meta!: requires a symbol and a map");
        return VALUE_NIL;
    }
    Var* var = resolve_caller_var(vm, argv[0]);
    if (!var) {
        vm_error(vm, "__def-meta!: var not found");
        return VALUE_NIL;
    }
    Value merged;
    if (is_hashmap(var->meta)) merged = hashmap_merge(var->meta, argv[1]);
    else { merged = argv[1]; object_retain(merged); }
    if (is_pointer(var->meta)) object_release(var->meta);
    var->meta = merged;
    if (is_true(hashmap_get(argv[1], keyword_intern("dynamic")))) var->is_dynamic = true;
    return VALUE_NIL;
}

/* in-ns: (in-ns 'ns-name) => switch to namespace (create if needed) */

static Value native_in_ns(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "in-ns: requires exactly 1 argument");
        return VALUE_NIL;
    }
    Value sym = argv[0];
    if (!is_pointer(sym) || object_type(sym) != TYPE_SYMBOL) {
        vm_error(vm, "in-ns: argument must be a symbol");
        return VALUE_NIL;
    }

    const char* name = symbol_name(sym);
    Namespace* ns = namespace_registry_get_or_create(global_namespace_registry, name);
    if (!ns) {
        vm_error(vm, "in-ns: failed to create namespace");
        return VALUE_NIL;
    }
    set_current_ns(ns);

    if (is_pointer(sym)) object_retain(sym);
    return sym;
}

/* Primitives under beer.core/require, load-file, slurp and spit (lib/core.beer),
 * which route file access through the *fs* var in beer.core when an embedder sets it. */

static bool is_keyword_named(Value v, const char* name) {
    return is_pointer(v) && object_type(v) == TYPE_KEYWORD &&
           !keyword_has_namespace(v) && strcmp(keyword_name(v), name) == 0;
}

static bool is_symbol_value(Value v) {
    return is_pointer(v) && object_type(v) == TYPE_SYMBOL;
}

/* (__file-read path) => contents, or nil if it can't be read */
static Value native_file_read(VM* vm, int argc, Value* argv) {
    if (argc != 1 || !is_string(argv[0])) {
        vm_error(vm, "__file-read: requires a path string");
        return VALUE_NIL;
    }
    return stream_slurp(string_cstr(argv[0]));
}

/* (__tar-read "foo/bar.beer") => source from the BEERPATH tar index, or nil */
static Value native_tar_read(VM* vm, int argc, Value* argv) {
    if (argc != 1 || !is_string(argv[0])) {
        vm_error(vm, "__tar-read: requires a path string");
        return VALUE_NIL;
    }
    TarEntry* entry = tar_index_lookup(&global_tar_index, string_cstr(argv[0]));
    if (!entry) return VALUE_NIL;
    char* src = tar_index_read_entry(entry);
    if (!src) return VALUE_NIL;
    Value result = string_from_cstr(src);
    free(src);
    return result;
}

/* (__tar-add! "app.tar") => number of .beer entries added to the tar index
 * (they win over BEERPATH's), or nil if the file can't be read */
static Value native_tar_add(VM* vm, int argc, Value* argv) {
    if (argc != 1 || !is_string(argv[0])) {
        vm_error(vm, "__tar-add!: requires a path string");
        return VALUE_NIL;
    }
    int n = tar_index_add_file(&global_tar_index, string_cstr(argv[0]));
    return n < 0 ? VALUE_NIL : make_fixnum(n);
}

/* (__current-ns) => symbol naming the current namespace */
static Value native_current_ns(VM* vm, int argc, Value* argv) {
    (void)argv;
    if (argc != 0) {
        vm_error(vm, "__current-ns: takes no arguments");
        return VALUE_NIL;
    }
    Namespace* ns = namespace_registry_current(global_namespace_registry);
    return ns ? symbol_intern(ns->name) : VALUE_NIL;
}

/* (__alias! 'alias 'target-ns) in the current namespace */
static Value native_alias(VM* vm, int argc, Value* argv) {
    if (argc != 2 || !is_symbol_value(argv[0]) || !is_symbol_value(argv[1])) {
        vm_error(vm, "__alias!: requires an alias symbol and a namespace symbol");
        return VALUE_NIL;
    }
    Namespace* current = namespace_registry_current(global_namespace_registry);
    namespace_add_alias(current, argv[0], symbol_str(argv[1]));
    return VALUE_NIL;
}

/* (__refer! 'target-ns '[a b]) or (__refer! 'target-ns :all) into the current namespace */
static Value native_refer(VM* vm, int argc, Value* argv) {
    char buf[256];
    if (argc != 2 || !is_symbol_value(argv[0])) {
        vm_error(vm, "__refer!: requires a namespace symbol and a vector or :all");
        return VALUE_NIL;
    }
    const char* ns_name = symbol_str(argv[0]);
    Value refer = argv[1];
    bool all = is_keyword_named(refer, "all");
    bool ok = all || (is_pointer(refer) && object_type(refer) == TYPE_VECTOR);
    for (size_t j = 0; ok && !all && j < vector_length(refer); j++) {
        ok = is_symbol_value(vector_get(refer, j));
    }
    if (!ok) {
        vm_throw_error(vm, "require: :refer takes a vector of symbols or :all");
        return VALUE_NIL;
    }
    Namespace* target = namespace_registry_get(global_namespace_registry, ns_name);
    if (!target) {
        snprintf(buf, sizeof(buf), "require: namespace '%s' not found after loading", ns_name);
        vm_throw_error(vm, buf);
        return VALUE_NIL;
    }
    Namespace* current = namespace_registry_current(global_namespace_registry);
    Value syms = all ? hashmap_keys(target->vars) : refer;
    for (size_t i = 0; i < vector_length(syms); i++) {
        Value sym = vector_get(syms, i);
        Value var_val = hashmap_get(target->vars, sym);
        if (is_nil(var_val)) {
            snprintf(buf, sizeof(buf), "require: %s does not exist in '%s'",
                     symbol_str(sym), ns_name);
            if (all) object_release(syms);
            vm_throw_error(vm, buf);
            return VALUE_NIL;
        }
        namespace_refer(current, sym, (Var*)untag_pointer(var_val));
    }
    if (all) object_release(syms);
    return VALUE_NIL;
}

/* set-macro!: (set-macro! sym) => marks the var as a macro */
static Value native_set_macro(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "set-macro!: requires exactly 1 argument");
        return VALUE_NIL;
    }
    Value sym = argv[0];
    if (!is_pointer(sym) || object_type(sym) != TYPE_SYMBOL) {
        vm_error(vm, "set-macro!: argument must be a symbol");
        return VALUE_NIL;
    }

    Namespace* ns = namespace_registry_current(global_namespace_registry);
    if (!ns) {
        vm_error(vm, "set-macro!: no current namespace");
        return VALUE_NIL;
    }
    Var* var = namespace_lookup(ns, sym);
    if (!var) {
        vm_error(vm, "set-macro!: var not found");
        return VALUE_NIL;
    }
    var->is_macro = true;
    return VALUE_NIL;
}


/* apply: (apply f args) or (apply f a b ... args)
 * Last argument must be a sequence; preceding args are prepended */
static Value native_apply(VM* vm, int argc, Value* argv) {
    if (argc < 2) {
        vm_error(vm, "apply: requires at least 2 arguments");
        return VALUE_NIL;
    }

    Value fn = argv[0];
    if (!is_function(fn) && !is_native_function(fn) &&
        !(is_pointer(fn) && (object_type(fn) == TYPE_KEYWORD || object_type(fn) == TYPE_HASHMAP ||
                             object_type(fn) == TYPE_VECTOR || object_type(fn) == TYPE_SET ||
                             object_type(fn) == TYPE_VAR))) {
        vm_error(vm, "apply: first argument must be a function (or a keyword, map, vector, set or var)");
        return VALUE_NIL;
    }

    /* Collect all args: argv[1..argc-2] are fixed, argv[argc-1] is a sequence */
    Value seq = argv[argc - 1];
    int fixed_count = argc - 2; /* number of fixed args between fn and seq */

    /* Count total args */
    int seq_count = 0;
    if (is_nil(seq)) {
        seq_count = 0;
    } else if (is_cons(seq)) {
        int64_t n = list_length(seq);
        if (n < 0) {
            vm_error(vm, "apply: last argument must be a proper list");
            return VALUE_NIL;
        }
        seq_count = (int)n;
    } else if (is_vector(seq)) {
        seq_count = (int)vector_length(seq);
    } else {
        vm_error(vm, "apply: last argument must be a sequence");
        return VALUE_NIL;
    }

    int total = fixed_count + seq_count;

    /* Build args array */
    Value* args = NULL;
    if (total > 0) {
        args = xmalloc(sizeof(Value) * (size_t)total);

        /* Copy fixed args */
        for (int i = 0; i < fixed_count; i++) {
            args[i] = argv[i + 1];
        }

        /* Copy sequence args */
        if (is_cons(seq) || is_nil(seq)) {
            Value cur = seq;
            for (int i = 0; i < seq_count; i++) {
                args[fixed_count + i] = car(cur);
                cur = cdr(cur);
            }
        } else if (is_vector(seq)) {
            for (int i = 0; i < seq_count; i++) {
                args[fixed_count + i] = vector_get(seq, (size_t)i);
            }
        }
    }

    /* A native runs here directly; anything else (a bytecode fn, a keyword,
     * a map) is called by the VM in place of this call, in the caller's VM */
    Value result = VALUE_NIL;
    if (is_native_function(fn)) {
        NativeFn native_fn = native_function_ptr(fn);
        result = native_fn(vm, total, args);
    } else {
        vm_request_call(vm, fn, total, args);
    }

    free(args);
    return result;
}

/* =================================================================
 * String Functions
 * ================================================================= */

/* pr-str: (pr-str & args) => readable string representation */
static Value native_pr_str(VM* vm, int argc, Value* argv) {
    (void)vm;
    if (argc == 0) return string_from_cstr("");

    size_t cap = 64;
    char* buf = xmalloc(cap);
    size_t len = 0;

    for (int i = 0; i < argc; i++) {
        if (i > 0) {
            while (len + 2 > cap) { cap *= 2; buf = xrealloc(buf, cap); }
            buf[len++] = ' ';
        }
        len = value_sprint_readable(argv[i], &buf, &cap, len);
    }
    buf[len] = '\0';

    Value result = string_from_buffer(buf, len);
    free(buf);
    return result;
}

/* prn: (prn & args) => print readable, then newline, return nil */
static Value native_prn(VM* vm, int argc, Value* argv) {
    return print_args(vm, "prn", argc, argv, true, true);
}

/* read-string: (read-string s) => parse one form from a string */
static Value native_read_string(VM* vm, int argc, Value* argv) {
    if (argc != 1 || !is_string(argv[0])) {
        vm_error(vm, "read-string: requires 1 string argument");
        return VALUE_NIL;
    }
    const char* src = string_cstr(argv[0]);
    Reader* reader = reader_new(src, "<read-string>");
    Value result = reader_read(reader);
    if (reader_has_error(reader)) {
        char buf[256];
        snprintf(buf, sizeof(buf), "read-string: %s", reader_error_msg(reader));
        reader_free(reader);
        vm_error(vm, buf);
        return VALUE_NIL;
    }
    reader_free(reader);
    return result;
}

/* (__read-next s name pos) => [form pos'] for the next form of s from byte
 * offset pos (with its line and column, [pos line col]), or nil at the end.
 * load-string reads one form at a time so a file's (ns ...) is in effect
 * when ::kw in later forms is read. Read errors throw "load: read error in". */
static Value native_read_next(VM* vm, int argc, Value* argv) {
    if (argc != 3 || !is_string(argv[0]) || !is_string(argv[1]) || !is_vector(argv[2])
        || vector_length(argv[2]) != 3) {
        vm_error(vm, "__read-next: requires a source string, a name and [pos line col]");
        return VALUE_NIL;
    }
    const char* name = string_cstr(argv[1]);
    Reader* reader = reader_new(string_cstr(argv[0]), name);
    reader->pos = (size_t)untag_fixnum(vector_get(argv[2], 0));
    reader->line = (size_t)untag_fixnum(vector_get(argv[2], 1));
    reader->column = (size_t)untag_fixnum(vector_get(argv[2], 2));
    if (reader_at_end(reader)) {
        reader_free(reader);
        return VALUE_NIL;
    }
    Value form = reader_read(reader);
    if (reader_has_error(reader)) {
        char buf[512];
        snprintf(buf, sizeof(buf), "load: read error in %s: %s", name, reader_error_msg(reader));
        reader_free(reader);
        if (is_pointer(form)) object_release(form);
        vm_throw_error(vm, buf);
        return VALUE_NIL;
    }
    Value state = vector_create(3);
    vector_push(state, make_fixnum((int64_t)reader->pos));
    vector_push(state, make_fixnum((int64_t)reader->line));
    vector_push(state, make_fixnum((int64_t)reader->column));
    reader_free(reader);
    Value result = vector_create(2);
    vector_push(result, form);
    vector_push(result, state);
    if (is_pointer(form)) object_release(form);
    object_release(state);
    return result;
}

/* =================================================================
 * disasm / asm — bytecode metaprogramming
 * ================================================================= */

/* Kept-alive bytecode/constants from asm (same arrays as load) */
#define MAX_ASM_UNITS 256
static uint8_t* asm_bytecodes[MAX_ASM_UNITS];
static Value*   asm_constants[MAX_ASM_UNITS];
static int n_asm_units = 0;

static int find_label_idx(size_t* label_pcs, int n_labels, size_t target) {
    for (int i = 0; i < n_labels; i++) {
        if (label_pcs[i] == target) return i;
    }
    return -1;
}

static bool resolve_label(const char* name, const char** label_names,
                           size_t* label_pcs, int n_labels, size_t* out_pc) {
    for (int i = 0; i < n_labels; i++) {
        if (strcmp(label_names[i], name) == 0) {
            *out_pc = label_pcs[i];
            return true;
        }
    }
    return false;
}

/* disasm: (disasm fn) => {:code [...] :constants [...] :arity N} */
static Value native_disasm(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "disasm: requires exactly 1 argument");
        return VALUE_NIL;
    }
    if (!is_function(argv[0])) {
        vm_error(vm, "disasm: argument must be a bytecode function");
        return VALUE_NIL;
    }

    uint8_t* code = function_get_code(argv[0]);
    int code_size = function_get_code_size(argv[0]);
    Value* constants = function_get_constants(argv[0]);
    int num_constants = function_get_num_constants(argv[0]);
    uint32_t code_offset = function_code_offset(argv[0]);
    int arity = function_arity(argv[0]);

    if (!code || code_size <= 0) {
        vm_error(vm, "disasm: function has no bytecode");
        return VALUE_NIL;
    }

    /* Pass 1: collect jump targets → assign labels */
    #define MAX_LABELS 256
    size_t label_pcs[MAX_LABELS];
    int n_labels = 0;

    size_t pc = code_offset;
    while (pc < (size_t)code_size) {
        uint8_t op = code[pc];
        const OpcodeInfo* info = opcode_info_by_value(op);
        if (!info) break;

        if (op == OP_JUMP || op == OP_JUMP_IF_FALSE) {
            /* Relative int32 offset after the operand */
            int32_t offset = 0;
            if (pc + 5 <= (size_t)code_size) {
                for (int i = 0; i < 4; i++)
                    offset |= ((int32_t)code[pc + 1 + i]) << (i * 8);
            }
            size_t target = pc + 5 + (size_t)offset;
            /* Add to labels if not already there */
            bool found = false;
            for (int i = 0; i < n_labels; i++) {
                if (label_pcs[i] == target) { found = true; break; }
            }
            if (!found && n_labels < MAX_LABELS)
                label_pcs[n_labels++] = target;
        } else if (op == OP_PUSH_HANDLER || op == OP_PUSH_FINALLY || op == OP_PUSH_INTERRUPT_CATCH) {
            /* Absolute uint32 PC */
            uint32_t target = 0;
            if (pc + 5 <= (size_t)code_size) {
                for (int i = 0; i < 4; i++)
                    target |= ((uint32_t)code[pc + 1 + i]) << (i * 8);
            }
            bool found = false;
            for (int i = 0; i < n_labels; i++) {
                if (label_pcs[i] == (size_t)target) { found = true; break; }
            }
            if (!found && n_labels < MAX_LABELS)
                label_pcs[n_labels++] = (size_t)target;
        }

        pc += (size_t)info->total_size;
    }

    /* Sort labels by PC for consistent naming */
    for (int i = 0; i < n_labels - 1; i++)
        for (int j = i + 1; j < n_labels; j++)
            if (label_pcs[i] > label_pcs[j]) {
                size_t tmp = label_pcs[i];
                label_pcs[i] = label_pcs[j];
                label_pcs[j] = tmp;
            }

    /* Helper: find label index for a PC (inline, not a macro) */

    /* Pass 2: scan bytecode to find which constants are actually used */
    bool used_consts[4096] = {false};
    int max_const_idx = -1;
    pc = code_offset;
    while (pc < (size_t)code_size) {
        uint8_t op = code[pc];
        const OpcodeInfo* info = opcode_info_by_value(op);
        if (!info) break;

        /* Opcodes that reference constants by index */
        if (op == OP_PUSH_CONST) {
            uint32_t idx = 0;
            for (int i = 0; i < 4; i++) idx |= ((uint32_t)code[pc+1+i]) << (i*8);
            if ((int)idx < num_constants && idx < 4096) {
                used_consts[idx] = true;
                if ((int)idx > max_const_idx) max_const_idx = (int)idx;
            }
        } else if (op == OP_LOAD_VAR || op == OP_STORE_VAR) {
            uint16_t idx = 0;
            for (int i = 0; i < 2; i++) idx |= ((uint16_t)code[pc+1+i]) << (i*8);
            if ((int)idx < num_constants && idx < 4096) {
                used_consts[idx] = true;
                if ((int)idx > max_const_idx) max_const_idx = (int)idx;
            }
        } else if (op == OP_MAKE_CLOSURE) {
            /* name_idx at offset 11-12 */
            uint16_t ni = 0;
            for (int i = 0; i < 2; i++) ni |= ((uint16_t)code[pc+11+i]) << (i*8);
            if ((int)ni < num_constants && ni < 4096) {
                used_consts[ni] = true;
                if ((int)ni > max_const_idx) max_const_idx = (int)ni;
            }
        }

        pc += (size_t)info->total_size;
        if (op == OP_RETURN || op == OP_HALT) break;
    }

    /* Build old→new constant index mapping */
    int const_remap[4096];
    int new_num_constants = 0;
    for (int i = 0; i <= max_const_idx && i < 4096; i++) {
        if (used_consts[i]) {
            const_remap[i] = new_num_constants++;
        } else {
            const_remap[i] = -1;
        }
    }

    /* Pass 3: build code vector with remapped constant indices */
    Value code_vec = vector_create(32);
    pc = code_offset;

    while (pc < (size_t)code_size) {
        /* Insert label if this PC is a target */
        int label_idx = find_label_idx(label_pcs, n_labels, pc);
        if (label_idx >= 0) {
            char lname[16];
            snprintf(lname, sizeof(lname), "L%d", label_idx);
            Value label_instr = vector_create(2);
            Value kw_label = keyword_intern("LABEL");
            Value kw_name = keyword_intern(lname);
            vector_push(label_instr, kw_label);
            vector_push(label_instr, kw_name);
            vector_push(code_vec, label_instr);
            object_release(label_instr);
        }

        uint8_t op = code[pc];
        const OpcodeInfo* info = opcode_info_by_value(op);
        if (!info) break;

        Value instr = vector_create(2);
        Value kw_op = keyword_intern(info->name);
        vector_push(instr, kw_op);

        if (op == OP_JUMP || op == OP_JUMP_IF_FALSE) {
            int32_t offset = 0;
            for (int i = 0; i < 4; i++)
                offset |= ((int32_t)code[pc + 1 + i]) << (i * 8);
            size_t target = pc + 5 + (size_t)offset;
            int li = find_label_idx(label_pcs, n_labels, target);
            if (li >= 0) {
                char lname[16];
                snprintf(lname, sizeof(lname), "L%d", li);
                Value kw = keyword_intern(lname);
                vector_push(instr, kw);
            } else {
                vector_push(instr, make_fixnum(offset));
            }
        } else if (op == OP_PUSH_HANDLER || op == OP_PUSH_FINALLY || op == OP_PUSH_INTERRUPT_CATCH) {
            uint32_t target = 0;
            for (int i = 0; i < 4; i++)
                target |= ((uint32_t)code[pc + 1 + i]) << (i * 8);
            int li = find_label_idx(label_pcs, n_labels, (size_t)target);
            if (li >= 0) {
                char lname[16];
                snprintf(lname, sizeof(lname), "L%d", li);
                Value kw = keyword_intern(lname);
                vector_push(instr, kw);
            } else {
                vector_push(instr, make_fixnum((int64_t)target));
            }
        } else if (op == OP_MAKE_CLOSURE) {
            uint32_t co = 0;
            for (int i = 0; i < 4; i++) co |= ((uint32_t)code[pc+1+i]) << (i*8);
            uint16_t nl = 0, nc = 0, ar = 0, ni = 0;
            for (int i = 0; i < 2; i++) nl |= ((uint16_t)code[pc+5+i]) << (i*8);
            for (int i = 0; i < 2; i++) nc |= ((uint16_t)code[pc+7+i]) << (i*8);
            for (int i = 0; i < 2; i++) ar |= ((uint16_t)code[pc+9+i]) << (i*8);
            for (int i = 0; i < 2; i++) ni |= ((uint16_t)code[pc+11+i]) << (i*8);
            vector_push(instr, make_fixnum((int64_t)co));
            vector_push(instr, make_fixnum((int64_t)nl));
            vector_push(instr, make_fixnum((int64_t)nc));
            vector_push(instr, make_fixnum((int16_t)ar));
            /* Remap name_idx */
            int remapped_ni = (ni < 4096 && used_consts[ni]) ? const_remap[ni] : (int)ni;
            vector_push(instr, make_fixnum((int64_t)remapped_ni));
        } else if (op == OP_PUSH_INT) {
            int64_t val = 0;
            for (int i = 0; i < 8; i++)
                val |= ((int64_t)code[pc + 1 + i]) << (i * 8);
            vector_push(instr, make_fixnum(val));
        } else if (op == OP_PUSH_CONST) {
            /* Remap constant index */
            uint32_t old_idx = 0;
            for (int i = 0; i < 4; i++)
                old_idx |= ((uint32_t)code[pc + 1 + i]) << (i * 8);
            int new_idx = (old_idx < 4096 && used_consts[old_idx]) ? const_remap[old_idx] : (int)old_idx;
            vector_push(instr, make_fixnum((int64_t)new_idx));
        } else if (op == OP_LOAD_VAR || op == OP_STORE_VAR) {
            /* Remap constant index (uint16) */
            uint16_t old_idx = 0;
            for (int i = 0; i < 2; i++)
                old_idx |= ((uint16_t)code[pc + 1 + i]) << (i * 8);
            int new_idx = (old_idx < 4096 && used_consts[old_idx]) ? const_remap[old_idx] : (int)old_idx;
            vector_push(instr, make_fixnum((int64_t)new_idx));
        } else if (info->total_size == 3) {
            /* uint16 operand (non-var) */
            uint16_t operand = 0;
            for (int i = 0; i < 2; i++)
                operand |= ((uint16_t)code[pc + 1 + i]) << (i * 8);
            vector_push(instr, make_fixnum((int64_t)operand));
        } else if (info->total_size == 5) {
            /* uint32 operand (non-PUSH_CONST) */
            uint32_t operand = 0;
            for (int i = 0; i < 4; i++)
                operand |= ((uint32_t)code[pc + 1 + i]) << (i * 8);
            vector_push(instr, make_fixnum((int64_t)operand));
        }
        /* total_size == 1: no operand, nothing to push */

        vector_push(code_vec, instr);
        object_release(instr);
        pc += (size_t)info->total_size;

        /* Stop after the function's RETURN (first RETURN after ENTER) */
        if (op == OP_RETURN || op == OP_HALT) break;
    }

    /* Insert any remaining label at the end */
    {
        int label_idx = find_label_idx(label_pcs, n_labels, pc);
        if (label_idx >= 0) {
            char lname[16];
            snprintf(lname, sizeof(lname), "L%d", label_idx);
            Value label_instr = vector_create(2);
            vector_push(label_instr, keyword_intern("LABEL"));
            vector_push(label_instr, keyword_intern(lname));
            vector_push(code_vec, label_instr);
            object_release(label_instr);
        }
    }


    /* Build constants vector — only include used constants */
    Value const_vec = vector_create(new_num_constants > 0 ? (size_t)new_num_constants : 1);
    for (int i = 0; i <= max_const_idx && i < 4096; i++) {
        if (!used_consts[i]) continue;
        Value c = constants[i];
        if (is_pointer(c)) object_retain(c);
        vector_push(const_vec, c);
        if (is_pointer(c)) object_release(c);
    }

    /* Build result map */
    Value result = hashmap_create_default();
    hashmap_set(result, keyword_intern("code"), code_vec);
    hashmap_set(result, keyword_intern("constants"), const_vec);
    hashmap_set(result, keyword_intern("arity"), make_fixnum((int64_t)arity));
    Function* fobj = (Function*)untag_pointer(argv[0]);
    if (fobj->n_arities > 0) {
        /* Multi-arity: every entry's arity (the listing starts at the first) */
        Value arities = vector_create(fobj->n_arities);
        for (uint16_t i = 0; i < fobj->n_arities; i++) {
            vector_push(arities, make_fixnum((int64_t)fobj->arities[i].arity));
        }
        hashmap_set(result, keyword_intern("arities"), arities);
        object_release(arities);
    }
    object_release(code_vec);
    object_release(const_vec);

    return result;
}

/* asm: (asm {:code [...] :constants [...] :arity N}) => function */
static Value native_asm(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "asm: requires exactly 1 argument (a map)");
        return VALUE_NIL;
    }
    if (!is_pointer(argv[0]) || object_type(argv[0]) != TYPE_HASHMAP) {
        vm_error(vm, "asm: argument must be a map with :code, :constants, :arity");
        return VALUE_NIL;
    }

    Value map = argv[0];
    Value code_val = hashmap_get(map, keyword_intern("code"));
    Value const_val = hashmap_get(map, keyword_intern("constants"));
    Value arity_val = hashmap_get(map, keyword_intern("arity"));

    if (is_nil(code_val) || !is_pointer(code_val) || object_type(code_val) != TYPE_VECTOR) {
        vm_error(vm, "asm: :code must be a vector of instruction vectors");
        return VALUE_NIL;
    }
    if (!is_fixnum(arity_val)) {
        vm_error(vm, "asm: :arity must be an integer");
        return VALUE_NIL;
    }

    int arity = (int)untag_fixnum(arity_val);
    size_t n_instrs = vector_length(code_val);

    /* Build constants array */
    int num_constants = 0;
    Value* const_arr = NULL;
    if (!is_nil(const_val) && is_pointer(const_val) && object_type(const_val) == TYPE_VECTOR) {
        num_constants = (int)vector_length(const_val);
        const_arr = xmalloc((size_t)num_constants * sizeof(Value));
        for (int i = 0; i < num_constants; i++) {
            const_arr[i] = vector_get(const_val, (size_t)i);
            if (is_pointer(const_arr[i])) object_retain(const_arr[i]);
        }
    } else {
        const_arr = xmalloc(sizeof(Value));
        num_constants = 0;
    }

    /* Pass 1: collect labels and compute PCs */
    #define MAX_ASM_LABELS 256
    struct { const char* name; size_t pc; } labels[MAX_ASM_LABELS];
    int n_labels = 0;
    size_t total_size = 0;

    for (size_t i = 0; i < n_instrs; i++) {
        Value instr = vector_get(code_val, i);
        if (!is_pointer(instr) || object_type(instr) != TYPE_VECTOR || vector_length(instr) < 1) {
            vm_error(vm, "asm: each instruction must be a non-empty vector");
            free(const_arr);
            return VALUE_NIL;
        }
        Value op_kw = vector_get(instr, 0);
        if (!is_pointer(op_kw) || object_type(op_kw) != TYPE_KEYWORD) {
            vm_error(vm, "asm: instruction opcode must be a keyword");
            free(const_arr);
            return VALUE_NIL;
        }
        const char* op_name = keyword_name(op_kw);

        if (strcmp(op_name, "LABEL") == 0) {
            if (vector_length(instr) < 2) {
                vm_error(vm, "asm: :LABEL requires a label name");
                free(const_arr);
                return VALUE_NIL;
            }
            Value label_kw = vector_get(instr, 1);
            if (!is_pointer(label_kw) || object_type(label_kw) != TYPE_KEYWORD) {
                vm_error(vm, "asm: label name must be a keyword");
                free(const_arr);
                return VALUE_NIL;
            }
            if (n_labels >= MAX_ASM_LABELS) {
                vm_error(vm, "asm: too many labels");
                free(const_arr);
                return VALUE_NIL;
            }
            labels[n_labels].name = keyword_name(label_kw);
            labels[n_labels].pc = total_size;
            n_labels++;
            continue;
        }

        const OpcodeInfo* info = opcode_info_by_name(op_name);
        if (!info) {
            char buf[256];
            snprintf(buf, sizeof(buf), "asm: unknown opcode :%s", op_name);
            vm_error(vm, buf);
            free(const_arr);
            return VALUE_NIL;
        }
        total_size += (size_t)info->total_size;
    }

    /* Extract parallel arrays for resolve_label helper */
    const char* label_names_arr[MAX_ASM_LABELS];
    size_t label_pcs_arr[MAX_ASM_LABELS];
    for (int li = 0; li < n_labels; li++) {
        label_names_arr[li] = labels[li].name;
        label_pcs_arr[li] = labels[li].pc;
    }

    /* Pass 2: emit bytecode */
    uint8_t* bytecode = xmalloc(total_size);
    size_t pc = 0;
    uint16_t n_locals = 0;

    for (size_t i = 0; i < n_instrs; i++) {
        Value instr = vector_get(code_val, i);
        Value op_kw = vector_get(instr, 0);
        const char* op_name = keyword_name(op_kw);

        if (strcmp(op_name, "LABEL") == 0) continue;

        const OpcodeInfo* info = opcode_info_by_name(op_name);
        bytecode[pc] = info->opcode;

        if (info->opcode == OP_ENTER && vector_length(instr) >= 2) {
            n_locals = (uint16_t)untag_fixnum(vector_get(instr, 1));
        }

        if (info->opcode == OP_JUMP || info->opcode == OP_JUMP_IF_FALSE) {
            /* Operand: label keyword → resolve to relative offset */
            if (vector_length(instr) < 2) {
                vm_error(vm, "asm: jump instruction requires a label operand");
                free(bytecode); free(const_arr);
                return VALUE_NIL;
            }
            Value operand = vector_get(instr, 1);
            int32_t offset;
            if (is_pointer(operand) && object_type(operand) == TYPE_KEYWORD) {
                size_t target_pc;
                if (!resolve_label(keyword_name(operand), label_names_arr, label_pcs_arr, n_labels, &target_pc)) {
                    char buf[256];
                    snprintf(buf, sizeof(buf), "asm: undefined label :%s", keyword_name(operand));
                    vm_error(vm, buf);
                    free(bytecode); free(const_arr);
                    return VALUE_NIL;
                }
                offset = (int32_t)((int64_t)target_pc - (int64_t)(pc + 5));
            } else {
                offset = (int32_t)untag_fixnum(operand);
            }
            for (int b = 0; b < 4; b++)
                bytecode[pc + 1 + b] = (uint8_t)((offset >> (b * 8)) & 0xFF);
        } else if (info->opcode == OP_PUSH_HANDLER || info->opcode == OP_PUSH_FINALLY || info->opcode == OP_PUSH_INTERRUPT_CATCH) {
            /* Operand: label keyword → resolve to absolute PC */
            if (vector_length(instr) < 2) {
                vm_error(vm, "asm: PUSH_HANDLER requires a label operand");
                free(bytecode); free(const_arr);
                return VALUE_NIL;
            }
            Value operand = vector_get(instr, 1);
            uint32_t target;
            if (is_pointer(operand) && object_type(operand) == TYPE_KEYWORD) {
                size_t target_pc;
                if (!resolve_label(keyword_name(operand), label_names_arr, label_pcs_arr, n_labels, &target_pc)) {
                    char buf[256];
                    snprintf(buf, sizeof(buf), "asm: undefined label :%s", keyword_name(operand));
                    vm_error(vm, buf);
                    free(bytecode); free(const_arr);
                    return VALUE_NIL;
                }
                target = (uint32_t)target_pc;
            } else {
                target = (uint32_t)untag_fixnum(operand);
            }
            for (int b = 0; b < 4; b++)
                bytecode[pc + 1 + b] = (uint8_t)((target >> (b * 8)) & 0xFF);
        } else if (info->opcode == OP_MAKE_CLOSURE) {
            /* 5 operands: code_offset(u32) n_locals(u16) n_closed(u16) arity(u16) name_idx(u16) */
            if (vector_length(instr) < 6) {
                vm_error(vm, "asm: MAKE_CLOSURE requires 5 operands");
                free(bytecode); free(const_arr);
                return VALUE_NIL;
            }
            uint32_t co = (uint32_t)untag_fixnum(vector_get(instr, 1));
            uint16_t nl = (uint16_t)untag_fixnum(vector_get(instr, 2));
            uint16_t nc = (uint16_t)untag_fixnum(vector_get(instr, 3));
            uint16_t ar = (uint16_t)(int16_t)untag_fixnum(vector_get(instr, 4));
            uint16_t ni = (uint16_t)untag_fixnum(vector_get(instr, 5));
            for (int b = 0; b < 4; b++) bytecode[pc+1+b] = (uint8_t)((co >> (b*8)) & 0xFF);
            for (int b = 0; b < 2; b++) bytecode[pc+5+b] = (uint8_t)((nl >> (b*8)) & 0xFF);
            for (int b = 0; b < 2; b++) bytecode[pc+7+b] = (uint8_t)((nc >> (b*8)) & 0xFF);
            for (int b = 0; b < 2; b++) bytecode[pc+9+b] = (uint8_t)((ar >> (b*8)) & 0xFF);
            for (int b = 0; b < 2; b++) bytecode[pc+11+b] = (uint8_t)((ni >> (b*8)) & 0xFF);
        } else if (info->opcode == OP_PUSH_INT) {
            if (vector_length(instr) < 2) {
                vm_error(vm, "asm: PUSH_INT requires an operand");
                free(bytecode); free(const_arr);
                return VALUE_NIL;
            }
            int64_t val = untag_fixnum(vector_get(instr, 1));
            for (int b = 0; b < 8; b++)
                bytecode[pc + 1 + b] = (uint8_t)((val >> (b * 8)) & 0xFF);
        } else if (info->total_size == 3) {
            /* uint16 operand */
            if (vector_length(instr) < 2) {
                char buf[256];
                snprintf(buf, sizeof(buf), "asm: :%s requires an operand", op_name);
                vm_error(vm, buf);
                free(bytecode); free(const_arr);
                return VALUE_NIL;
            }
            uint16_t operand = (uint16_t)untag_fixnum(vector_get(instr, 1));
            bytecode[pc + 1] = (uint8_t)(operand & 0xFF);
            bytecode[pc + 2] = (uint8_t)((operand >> 8) & 0xFF);
        } else if (info->total_size == 5) {
            /* uint32 operand (PUSH_CONST) */
            if (vector_length(instr) < 2) {
                char buf[256];
                snprintf(buf, sizeof(buf), "asm: :%s requires an operand", op_name);
                vm_error(vm, buf);
                free(bytecode); free(const_arr);
                return VALUE_NIL;
            }
            uint32_t operand = (uint32_t)untag_fixnum(vector_get(instr, 1));
            for (int b = 0; b < 4; b++)
                bytecode[pc + 1 + b] = (uint8_t)((operand >> (b * 8)) & 0xFF);
        }

        pc += (size_t)info->total_size;
    }


    /* The VM trusts verified code (no per-instruction bounds checks), so
     * hand-assembled code must pass the verifier before it can run */
    char verr[200];
    if (!bytecode_verify(bytecode, (int)total_size, const_arr, num_constants, verr, sizeof(verr))) {
        char buf[256];
        snprintf(buf, sizeof(buf), "asm: invalid bytecode: %s", verr);
        vm_error(vm, buf);
        for (int i = 0; i < num_constants; i++) {
            if (is_pointer(const_arr[i])) object_release(const_arr[i]);
        }
        free(bytecode); free(const_arr);
        return VALUE_NIL;
    }

    /* Create function object */
    Value fn = function_new(arity, 0, n_locals, "asm-fn");

    /* Set execution context — must keep bytecode+constants alive */
    function_set_code(fn, bytecode, (int)total_size, const_arr, num_constants);

    /* Set namespace */
    Namespace* cur_ns = namespace_registry_current(global_namespace_registry);
    if (cur_ns) function_set_ns_name(fn, cur_ns->name);

    /* Keep bytecode+constants alive for program lifetime */
    if (n_asm_units < MAX_ASM_UNITS) {
        asm_bytecodes[n_asm_units] = bytecode;
        asm_constants[n_asm_units] = const_arr;
        n_asm_units++;
    }

    return fn;
}

/* subs: (subs s start) or (subs s start end) => substring by char index */
static Value native_subs(VM* vm, int argc, Value* argv) {
    if (argc < 2 || argc > 3) {
        vm_error(vm, "subs: requires 2 or 3 arguments");
        return VALUE_NIL;
    }
    if (!is_string(argv[0])) {
        vm_error(vm, "subs: first argument must be a string");
        return VALUE_NIL;
    }
    if (!is_fixnum(argv[1])) {
        vm_error(vm, "subs: start must be an integer");
        return VALUE_NIL;
    }
    int64_t start = untag_fixnum(argv[1]);
    if (start < 0) {
        vm_error(vm, "subs: start must be non-negative");
        return VALUE_NIL;
    }
    size_t end;
    if (argc == 3) {
        if (!is_fixnum(argv[2])) {
            vm_error(vm, "subs: end must be an integer");
            return VALUE_NIL;
        }
        int64_t e = untag_fixnum(argv[2]);
        if (e < start) {
            vm_error(vm, "subs: end must be >= start");
            return VALUE_NIL;
        }
        end = (size_t)e;
    } else {
        end = string_char_length(argv[0]);
    }
    Value result = string_subs(argv[0], (size_t)start, end);
    if (is_nil(result)) {
        vm_error(vm, "subs: index out of bounds");
        return VALUE_NIL;
    }
    return result;
}

/* beer.string natives */
static Value native_str_upper(VM* vm, int argc, Value* argv) {
    if (argc != 1 || !is_string(argv[0])) {
        vm_error(vm, "upper-case: requires exactly 1 string argument");
        return VALUE_NIL;
    }
    return string_upper(argv[0]);
}

static Value native_str_lower(VM* vm, int argc, Value* argv) {
    if (argc != 1 || !is_string(argv[0])) {
        vm_error(vm, "lower-case: requires exactly 1 string argument");
        return VALUE_NIL;
    }
    return string_lower(argv[0]);
}

static Value native_str_trim(VM* vm, int argc, Value* argv) {
    if (argc != 1 || !is_string(argv[0])) {
        vm_error(vm, "trim: requires exactly 1 string argument");
        return VALUE_NIL;
    }
    return string_trim(argv[0]);
}

/* (join coll) or (join sep coll) */
static Value native_str_join(VM* vm, int argc, Value* argv) {
    if (argc == 1) {
        return string_join(VALUE_NIL, argv[0]);
    }
    if (argc == 2) {
        if (!is_string(argv[0])) {
            vm_error(vm, "join: separator must be a string");
            return VALUE_NIL;
        }
        return string_join(argv[0], argv[1]);
    }
    vm_error(vm, "join: requires 1 or 2 arguments");
    return VALUE_NIL;
}

/* (split s delim) */
static Value native_str_split(VM* vm, int argc, Value* argv) {
    if (argc != 2) {
        vm_error(vm, "split: requires exactly 2 arguments");
        return VALUE_NIL;
    }
    if (!is_string(argv[0]) || !is_string(argv[1])) {
        vm_error(vm, "split: arguments must be strings");
        return VALUE_NIL;
    }
    return string_split(argv[0], argv[1]);
}

/* Append each x to sb the way str renders it */
static void sb_append_values(Value sbv, int argc, Value* argv) {
    StringBuilder* sb = (StringBuilder*)untag_pointer(sbv);
    for (int i = 0; i < argc; i++) {
        Value x = argv[i];
        if (is_nil(x)) continue;
        if (is_string(x)) {
            strbuilder_append(sbv, string_cstr(x), string_byte_length(x));
        } else if (value_identical(x, sbv)) {
            /* value_sprint would read from the buffer it reallocates */
            char* copy = xmalloc(sb->len + 1);
            size_t n = sb->len;
            memcpy(copy, sb->data, n);
            strbuilder_append(sbv, copy, n);
            free(copy);
        } else {
            sb->len = is_collection(x)
                ? value_sprint_readable(x, &sb->data, &sb->cap, sb->len)
                : value_sprint(x, &sb->data, &sb->cap, sb->len);
            strbuilder_append(sbv, "", 0);   /* restore the NUL */
        }
    }
}

/* (str/builder & xs): new string builder, optionally seeded like (str xs...) */
static Value native_str_builder(VM* vm, int argc, Value* argv) {
    (void)vm;
    Value sb = strbuilder_new(64);
    sb_append_values(sb, argc, argv);
    return sb;
}

/* (str/append! sb & xs): append xs as str would, return sb */
static Value native_str_append(VM* vm, int argc, Value* argv) {
    if (argc < 1 || !is_strbuilder(argv[0])) {
        vm_error(vm, "append!: first argument must be a string builder");
        return VALUE_NIL;
    }
    sb_append_values(argv[0], argc - 1, argv + 1);
    object_retain(argv[0]);
    return argv[0];
}

/* byte-count: UTF-8 byte length of a string (count is characters) */
static Value native_str_byte_count(VM* vm, int argc, Value* argv) {
    if (argc != 1 || !is_string(argv[0])) {
        vm_error(vm, "byte-count: requires a string");
        return VALUE_NIL;
    }
    return make_fixnum((int64_t)string_byte_length(argv[0]));
}

static Value native_str_includes(VM* vm, int argc, Value* argv) {
    if (argc != 2 || !is_string(argv[0]) || !is_string(argv[1])) {
        vm_error(vm, "includes?: requires 2 string arguments");
        return VALUE_NIL;
    }
    return string_contains(argv[0], argv[1]) ? VALUE_TRUE : VALUE_FALSE;
}

static Value native_str_starts_with(VM* vm, int argc, Value* argv) {
    if (argc != 2 || !is_string(argv[0]) || !is_string(argv[1])) {
        vm_error(vm, "starts-with?: requires 2 string arguments");
        return VALUE_NIL;
    }
    return string_starts_with(argv[0], argv[1]) ? VALUE_TRUE : VALUE_FALSE;
}

static Value native_str_ends_with(VM* vm, int argc, Value* argv) {
    if (argc != 2 || !is_string(argv[0]) || !is_string(argv[1])) {
        vm_error(vm, "ends-with?: requires 2 string arguments");
        return VALUE_NIL;
    }
    return string_ends_with(argv[0], argv[1]) ? VALUE_TRUE : VALUE_FALSE;
}

static Value native_str_replace(VM* vm, int argc, Value* argv) {
    if (argc != 3 || !is_string(argv[0]) || !is_string(argv[1]) || !is_string(argv[2])) {
        vm_error(vm, "replace: requires 3 string arguments");
        return VALUE_NIL;
    }
    Value result = string_replace(argv[0], argv[1], argv[2]);
    if (is_nil(result)) vm_error(vm, "replace: out of memory");
    return result;
}

/* char?: (char? x) => true if x is a character */
static Value native_char_q(VM* vm, int argc, Value* argv) {
    if (argc != 1) { vm_error(vm, "char?: requires exactly 1 argument"); return VALUE_NIL; }
    return is_char(argv[0]) ? VALUE_TRUE : VALUE_FALSE;
}

/* =================================================================
 * Helper: register a single native function in user namespace
 * ================================================================= */

static void register_native(Namespace* ns, const char* name, NativeFn fn) {
    Value fn_val = native_function_new(-1, fn, name);
    Value sym = symbol_intern(name);
    namespace_define(ns, sym, fn_val);
    object_release(fn_val);
    /* Don't release sym — symbol_intern returns an unowned reference */
}

/* =================================================================
 * Core Function Registration
 * ================================================================= */

void core_register_arithmetic(void) {
    /* Get the 'user' namespace */
    Namespace* core_ns = namespace_registry_get_or_create(global_namespace_registry, "beer.core");
    if (!core_ns) {
        fprintf(stderr, "ERROR: Failed to get 'user' namespace\n");
        return;
    }

    /* Create and register native functions (variadic arity = -1) */
    Value add_fn = native_function_new(-1, native_add, "+");
    Value sub_fn = native_function_new(-1, native_sub, "-");
    Value mul_fn = native_function_new(-1, native_mul, "*");
    Value div_fn = native_function_new(-1, native_div, "/");

    /* Register in namespace */
    Value add_sym = symbol_intern("+");
    Value sub_sym = symbol_intern("-");
    Value mul_sym = symbol_intern("*");
    Value div_sym = symbol_intern("/");

    namespace_define(core_ns, add_sym, add_fn);
    namespace_define(core_ns, sub_sym, sub_fn);
    namespace_define(core_ns, mul_sym, mul_fn);
    namespace_define(core_ns, div_sym, div_fn);

    Value mod_fn = native_function_new(2, native_mod, "mod");
    Value rem_fn = native_function_new(2, native_rem, "rem");
    Value mod_sym = symbol_intern("mod");
    Value rem_sym = symbol_intern("rem");
    namespace_define(core_ns, mod_sym, mod_fn);
    namespace_define(core_ns, rem_sym, rem_fn);

    Value quot_fn = native_function_new(2, native_quot, "quot");
    Value quot_sym = symbol_intern("quot");
    namespace_define(core_ns, quot_sym, quot_fn);

    /* Release fn references (namespace owns them now via Vars) */
    object_release(add_fn);
    object_release(sub_fn);
    object_release(mul_fn);
    object_release(div_fn);
    object_release(mod_fn);
    object_release(rem_fn);
    object_release(quot_fn);
    /* Don't release symbols — symbol_intern returns unowned references */
}

void core_register_io(void) {
    /* Get the 'user' namespace */
    Namespace* core_ns = namespace_registry_get_or_create(global_namespace_registry, "beer.core");
    if (!core_ns) {
        fprintf(stderr, "ERROR: Failed to get 'user' namespace\n");
        return;
    }

    /* Create and register native functions (variadic arity = -1) */
    Value print_fn = native_function_new(-1, native_print, "print");
    Value println_fn = native_function_new(-1, native_println, "println");

    /* Register in namespace */
    Value print_sym = symbol_intern("print");
    Value println_sym = symbol_intern("println");

    namespace_define(core_ns, print_sym, print_fn);
    namespace_define(core_ns, println_sym, println_fn);

    /* Release fn references */
    object_release(print_fn);
    object_release(println_fn);
}

void core_register_comparison(void) {
    /* Get the 'user' namespace */
    Namespace* core_ns = namespace_registry_get_or_create(global_namespace_registry, "beer.core");
    if (!core_ns) {
        fprintf(stderr, "ERROR: Failed to get 'user' namespace\n");
        return;
    }

    /* Create and register native functions (variadic arity = -1) */
    Value eq_fn  = native_function_new(-1, native_eq,  "=");
    Value lt_fn  = native_function_new(-1, native_lt,  "<");
    Value gt_fn  = native_function_new(-1, native_gt,  ">");
    Value lte_fn = native_function_new(-1, native_lte, "<=");
    Value gte_fn = native_function_new(-1, native_gte, ">=");

    /* Register in namespace */
    Value eq_sym  = symbol_intern("=");
    Value lt_sym  = symbol_intern("<");
    Value gt_sym  = symbol_intern(">");
    Value lte_sym = symbol_intern("<=");
    Value gte_sym = symbol_intern(">=");

    namespace_define(core_ns, eq_sym, eq_fn);
    namespace_define(core_ns, lt_sym, lt_fn);
    namespace_define(core_ns, gt_sym, gt_fn);
    namespace_define(core_ns, lte_sym, lte_fn);
    namespace_define(core_ns, gte_sym, gte_fn);

    /* Release fn references */
    object_release(eq_fn);
    object_release(lt_fn);
    object_release(gt_fn);
    object_release(lte_fn);
    object_release(gte_fn);

    register_native(core_ns, "compare", native_compare);
    register_native(core_ns, "__sort-native", native_sort_native);
    register_native(core_ns, "__sort-pairs-native", native_sort_pairs_native);
}

void core_register_collections(void) {
    Namespace* core_ns = namespace_registry_get_or_create(global_namespace_registry, "beer.core");
    if (!core_ns) {
        fprintf(stderr, "ERROR: Failed to get 'user' namespace\n");
        return;
    }

    register_native(core_ns, "list", native_list);
    register_native(core_ns, "vector", native_vector);
    register_native(core_ns, "hash-map", native_hash_map);
    register_native(core_ns, "cons", native_cons);
    register_native(core_ns, "first", native_first);
    register_native(core_ns, "rest", native_rest);
    register_native(core_ns, "nth", native_nth);
    register_native(core_ns, "count", native_count);
    register_native(core_ns, "conj", native_conj);
    register_native(core_ns, "empty?", native_empty_q);
    register_native(core_ns, "get", native_get);
    register_native(core_ns, "assoc", native_assoc);
    register_native(core_ns, "dissoc", native_dissoc);
    register_native(core_ns, "__seq", native_seq_internal);
    register_native(core_ns, "seq", native_seq);
    register_native(core_ns, "hash-set", native_hash_set);
    register_native(core_ns, "set", native_set);
    register_native(core_ns, "disj", native_disj);
    register_native(core_ns, "set?", native_set_q);
    register_native(core_ns, "peek", native_peek);
    register_native(core_ns, "pop", native_pop);
    register_native(core_ns, "subvec", native_subvec);
    register_native(core_ns, "keys", native_keys);
    register_native(core_ns, "vals", native_vals);
    register_native(core_ns, "contains?", native_contains_q);
    register_native(core_ns, "concat", native_concat);
}

void core_register_predicates(void) {
    Namespace* core_ns = namespace_registry_get_or_create(global_namespace_registry, "beer.core");
    if (!core_ns) {
        fprintf(stderr, "ERROR: Failed to get 'user' namespace\n");
        return;
    }

    register_native(core_ns, "nil?", native_nil_q);
    register_native(core_ns, "number?", native_number_q);
    register_native(core_ns, "string?", native_string_q);
    register_native(core_ns, "symbol?", native_symbol_q);
    register_native(core_ns, "keyword?", native_keyword_q);
    register_native(core_ns, "list?", native_list_q);
    register_native(core_ns, "vector?", native_vector_q);
    register_native(core_ns, "map?", native_map_q);
    register_native(core_ns, "fn?", native_fn_q);
    register_native(core_ns, "char?", native_char_q);
    register_native(core_ns, "float?", native_float_q);
    register_native(core_ns, "int?", native_int_q);
}

/* Forward declaration — defined after streams section */
Value native_ns_publics(VM* vm, int argc, Value* argv);
static Value native_all_ns(VM* vm, int argc, Value* argv);
static Value native_find_ns(VM* vm, int argc, Value* argv);

void core_register_utility(void) {
    Namespace* core_ns = namespace_registry_get_or_create(global_namespace_registry, "beer.core");
    if (!core_ns) {
        fprintf(stderr, "ERROR: Failed to get 'user' namespace\n");
        return;
    }

    register_native(core_ns, "not", native_not);
    register_native(core_ns, "str", native_str);
    register_native(core_ns, "symbol", native_symbol);
    register_native(core_ns, "keyword", native_keyword);
    register_native(core_ns, "namespace", native_namespace);
    register_native(core_ns, "name", native_name);
    register_native(core_ns, "gensym", native_gensym);
    register_native(core_ns, "type", native_type);
    register_native(core_ns, "float", native_float);
    register_native(core_ns, "int", native_int);
    register_native(core_ns, "apply", native_apply);
    register_native(core_ns, "set-macro!", native_set_macro);
    register_native(core_ns, "macroexpand-1", native_macroexpand_1);
    register_native(core_ns, "macroexpand", native_macroexpand);
    register_native(core_ns, "in-ns", native_in_ns);
    register_native(core_ns, "__compile", native_compile);
    register_native(core_ns, "__read-next", native_read_next);
    register_native(core_ns, "__load", native_load);
    register_native(core_ns, "request-interrupt!", native_request_interrupt);
    register_native(core_ns, "interrupt!", native_interrupt_task);
    register_native(core_ns, "current-task", native_current_task);
    register_native(core_ns, "__file-read", native_file_read);
    register_native(core_ns, "__tar-read", native_tar_read);
    register_native(core_ns, "__tar-add!", native_tar_add);
    register_native(core_ns, "__current-ns", native_current_ns);
    register_native(core_ns, "__alias!", native_alias);
    register_native(core_ns, "__push-bindings", native_push_bindings);
    register_native(core_ns, "__pop-bindings", native_pop_bindings);
    register_native(core_ns, "__set!", native_set_bang);
    register_native(core_ns, "__def-meta!", native_def_meta);
    register_native(core_ns, "__refer!", native_refer);
    register_native(core_ns, "pr-str", native_pr_str);
    register_native(core_ns, "prn", native_prn);
    register_native(core_ns, "read-string", native_read_string);
    register_native(core_ns, "disasm", native_disasm);
    register_native(core_ns, "asm", native_asm);
    register_native(core_ns, "subs", native_subs);
    register_native(core_ns, "ns-publics", native_ns_publics);
    register_native(core_ns, "all-ns", native_all_ns);
    register_native(core_ns, "find-ns", native_find_ns);

    /* Initialize *loaded-libs* as empty map */
    Value loaded_sym = symbol_intern("*loaded-libs*");
    Value empty_map = hashmap_create_default();
    namespace_define(core_ns, loaded_sym, empty_map);
    object_release(empty_map);

    /* *beerlang-version*, shaped like Clojure's *clojure-version* */
    Value version_map = hashmap_create_default();
    hashmap_set(version_map, keyword_intern("major"), make_fixnum(BEERLANG_VERSION_MAJOR));
    hashmap_set(version_map, keyword_intern("minor"), make_fixnum(BEERLANG_VERSION_MINOR));
    hashmap_set(version_map, keyword_intern("incremental"), make_fixnum(BEERLANG_VERSION_PATCH));
    hashmap_set(version_map, keyword_intern("qualifier"), VALUE_NIL);
    namespace_define(core_ns, symbol_intern("*beerlang-version*"), version_map);
    object_release(version_map);

    /* Initialize *load-path* — BEERPATH (colon-separated) first,
       then BEER_LIB_PATH (single dir, legacy), then "lib/" */
    Value lp_sym = symbol_intern("*load-path*");
    Value lp_vec = vector_create(4);
    const char* beerpath_env = getenv("BEERPATH");
    const char* beer_lib_env = getenv("BEER_LIB_PATH");
    if (beerpath_env) {
        /* Split BEERPATH on ':' and add each directory */
        char beerpath_copy[4096];
        snprintf(beerpath_copy, sizeof(beerpath_copy), "%s", beerpath_env);
        char* saveptr = NULL;
        char* token = strtok_r(beerpath_copy, ":", &saveptr);
        while (token) {
            if (token[0] != '\0') {
                char buf[1024];
                size_t len = strlen(token);
                if (len > 0 && token[len-1] == '/') {
                    snprintf(buf, sizeof(buf), "%s", token);
                } else {
                    snprintf(buf, sizeof(buf), "%s/", token);
                }
                Value env_str = string_from_cstr(buf);
                vector_push(lp_vec, env_str);
                object_release(env_str);
            }
            token = strtok_r(NULL, ":", &saveptr);
        }
    } else if (beer_lib_env) {
        /* Legacy: single directory from BEER_LIB_PATH */
        char buf[1024];
        size_t len = strlen(beer_lib_env);
        if (len > 0 && beer_lib_env[len-1] == '/') {
            snprintf(buf, sizeof(buf), "%s", beer_lib_env);
        } else {
            snprintf(buf, sizeof(buf), "%s/", beer_lib_env);
        }
        Value env_str = string_from_cstr(buf);
        vector_push(lp_vec, env_str);
        object_release(env_str);
    }
    Value lib_str = string_from_cstr("lib/");
    vector_push(lp_vec, lib_str);
    object_release(lib_str);
    namespace_define(core_ns, lp_sym, lp_vec);
    object_release(lp_vec);

    /* Scan BEERPATH directories for .tar files */
    tar_index_init(&global_tar_index);
    {
        size_t n = vector_length(lp_vec);
        for (size_t i = 0; i < n; i++) {
            Value dir = vector_get(lp_vec, i);
            if (is_string(dir)) {
                tar_index_scan_dir(&global_tar_index, string_cstr(dir));
            }
        }
    }

    /* Initialize *ns* to 'user (the default current namespace) */
    Value ns_var_sym = symbol_intern("*ns*");
    Value user_sym = symbol_intern("user");
    namespace_define(core_ns, ns_var_sym, user_sym);
}

/* =================================================================
 * beer.string Namespace Registration
 * ================================================================= */

static const NativeDoc string_docs[] = {
    { "upper-case", "([s])", "s with ASCII letters upper-cased." },
    { "lower-case", "([s])", "s with ASCII letters lower-cased." },
    { "trim", "([s])", "s without leading and trailing whitespace." },
    { "join", "([coll] [sep coll])", "The elements of coll as by str, separated by sep (default none)." },
    { "split", "([s delim])", "A vector of the parts of s between occurrences of the string delim." },
    { "includes?", "([s sub])", "True if s contains sub." },
    { "starts-with?", "([s prefix])", "True if s starts with prefix." },
    { "ends-with?", "([s suffix])", "True if s ends with suffix." },
    { "replace", "([s target replacement])", "s with every occurrence of the string target replaced." },
    { "subs", "([s start] [s start end])", "The substring of s from start (inclusive) to end (exclusive, default the length), in characters." },
    { "byte-count", "([s])", "The UTF-8 length of s in bytes (count is characters)." },
    { "builder", "([& xs])", "A new mutable string builder, seeded with the xs as by str. (str b) gives its contents." },
    { "append!", "([b & xs])", "Appends the xs to builder b as str would and returns b. Use instead of (str acc x) in loops." },
};

void core_register_string(void) {
    docs_register("beer.string", string_docs, sizeof(string_docs) / sizeof(string_docs[0]));
    Namespace* str_ns = namespace_registry_get_or_create(global_namespace_registry, "beer.string");
    if (!str_ns) return;

    register_native(str_ns, "upper-case",   native_str_upper);
    register_native(str_ns, "lower-case",   native_str_lower);
    register_native(str_ns, "trim",         native_str_trim);
    register_native(str_ns, "join",         native_str_join);
    register_native(str_ns, "split",        native_str_split);
    register_native(str_ns, "includes?",    native_str_includes);
    register_native(str_ns, "starts-with?", native_str_starts_with);
    register_native(str_ns, "ends-with?",   native_str_ends_with);
    register_native(str_ns, "replace",      native_str_replace);
    register_native(str_ns, "subs",         native_subs);
    register_native(str_ns, "byte-count",   native_str_byte_count);
    register_native(str_ns, "builder",      native_str_builder);
    register_native(str_ns, "append!",      native_str_append);
}

/* =================================================================
 * Stream / I/O Functions
 * ================================================================= */

/* open: (open path mode) — mode is :read, :write, :append */
static Value native_open(VM* vm, int argc, Value* argv) {
    if (argc != 2) {
        vm_error(vm, "open: requires 2 arguments (path mode)");
        return VALUE_NIL;
    }
    if (!is_string(argv[0])) {
        vm_error(vm, "open: path must be a string");
        return VALUE_NIL;
    }
    if (object_type(argv[1]) != TYPE_KEYWORD) {
        vm_error(vm, "open: mode must be a keyword (:read :write :append)");
        return VALUE_NIL;
    }
    const char* path = string_cstr(argv[0]);
    const char* mode_name = keyword_name(argv[1]);
    const char* mode;
    if (strcmp(mode_name, "read") == 0) mode = "r";
    else if (strcmp(mode_name, "write") == 0) mode = "w";
    else if (strcmp(mode_name, "append") == 0) mode = "a";
    else {
        vm_error(vm, "open: mode must be :read, :write, or :append");
        return VALUE_NIL;
    }
    Value result = stream_open(path, mode);
    if (is_nil(result)) {
        char buf[512];
        snprintf(buf, sizeof(buf), "open: failed to open '%s': %s", path, strerror(errno));
        vm_throw_error(vm, buf);
        return VALUE_NIL;
    }
    return result;
}

/* close: (close stream) */
static Value native_close(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "close: requires exactly 1 argument");
        return VALUE_NIL;
    }
    if (!is_stream(argv[0])) {
        vm_error(vm, "close: argument must be a stream");
        return VALUE_NIL;
    }
    Stream* st = (Stream*)untag_pointer(argv[0]);
    if (st->closed) return VALUE_NIL;
    /* Drain buffered output first; this may park the task. On a write
     * error the stream is still closed and the error propagates. */
    if (st->writable && st->write_len > 0 &&
        !native_stream_write(vm, "close", argv[0], NULL, 0, true) &&
        vm->native_blocked) {
        return VALUE_NIL;
    }
    /* Wake tasks waiting on this fd before closing it, so they retry and
     * get a clean nil/EOF rather than hanging */
    if (vm->scheduler && vm->scheduler->io_reactor) {
        io_reactor_cancel_fd(vm->scheduler->io_reactor, vm->scheduler, st->fd);
    }
    stream_close(argv[0]);
    return VALUE_NIL;
}

static int64_t read_now_ns(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (int64_t)now.tv_sec * 1000000000LL + now.tv_nsec;
}

/* Retrying a timed read: the task may have been woken by the fd or by the
 * timer, so drop whichever wait is still registered. */
static void read_resume(VM* vm) {
    if (vm->read_deadline == 0) return;
    Task* task = vm->scheduler->current;
    io_reactor_forget(vm->scheduler->io_reactor, task);
    scheduler_cancel_timer(vm->scheduler, task);
}

/* A nonblocking read would block: park on the fd, with a timer when the
 * stream has a read timeout. Past the deadline, throw instead. */
static void read_wait(VM* vm, Stream* st, const char* who) {
    if (st->read_timeout_ms <= 0) {
        scheduler_park_native(vm, st->fd, false);
        return;
    }
    int64_t now = read_now_ns();
    if (vm->read_deadline == 0) {
        vm->read_deadline = now + (int64_t)st->read_timeout_ms * 1000000;
    } else if (now >= vm->read_deadline) {
        vm->read_deadline = 0;
        char buf[96];
        snprintf(buf, sizeof(buf), "%s: timed out after %d ms", who, st->read_timeout_ms);
        vm_throw_error(vm, buf);
        return;
    }
    scheduler_park_native(vm, st->fd, false);
    scheduler_add_timer(vm->scheduler, vm->scheduler->current, vm->read_deadline);
}

/* set-read-timeout!: (set-read-timeout! stream ms) — 0 or nil disables */
static Value native_set_read_timeout(VM* vm, int argc, Value* argv) {
    if (argc != 2 || !is_stream(argv[0]) || !(is_fixnum(argv[1]) || is_nil(argv[1]))) {
        vm_error(vm, "set-read-timeout!: requires a stream and a timeout in ms (or nil)");
        return VALUE_NIL;
    }
    int64_t ms = is_nil(argv[1]) ? 0 : untag_fixnum(argv[1]);
    if (ms < 0 || ms > INT32_MAX) {
        vm_error(vm, "set-read-timeout!: timeout out of range");
        return VALUE_NIL;
    }
    ((Stream*)untag_pointer(argv[0]))->read_timeout_ms = (int)ms;
    return VALUE_NIL;
}

/* read-line: (read-line) or (read-line stream) */
static Value native_read_line(VM* vm, int argc, Value* argv) {
    if (argc > 1) {
        vm_error(vm, "read-line: requires 0 or 1 arguments");
        return VALUE_NIL;
    }
    Value s;
    if (argc == 0) {
        /* Read from *in* — look up the var */
        Namespace* ns = namespace_registry_current(global_namespace_registry);
        Value in_sym = symbol_intern("*in*");
        Var* var = namespace_lookup(ns, in_sym);
        if (!var) {
            vm_error(vm, "read-line: *in* not defined");
            return VALUE_NIL;
        }
        s = var_get_value(var);
    } else {
        s = argv[0];
    }
    if (!is_stream(s)) {
        vm_error(vm, "read-line: argument must be a stream");
        return VALUE_NIL;
    }

    /* Non-blocking path for streams with O_NONBLOCK set */
    Stream* st = (Stream*)untag_pointer(s);
    if (st->nonblocking && scheduler_can_park(vm)) {
        read_resume(vm);
        bool would_block = false;
        Value result = stream_read_line_nb(s, &would_block);
        if (would_block) read_wait(vm, st, "read-line");
        else vm->read_deadline = 0;
        return result;
    }

    /* Blocking read (stdio or non-O_NONBLOCK streams) */
    return stream_read_line(s);
}

/* read-bytes: (read-bytes stream n) — read up to n bytes, return string */
static Value native_read_bytes(VM* vm, int argc, Value* argv) {
    if (argc != 2) {
        vm_error(vm, "read-bytes: requires 2 arguments (stream, n)");
        return VALUE_NIL;
    }
    if (!is_stream(argv[0])) {
        vm_error(vm, "read-bytes: first argument must be a stream");
        return VALUE_NIL;
    }
    if (!is_fixnum(argv[1])) {
        vm_error(vm, "read-bytes: second argument must be an integer");
        return VALUE_NIL;
    }
    int64_t n = untag_fixnum(argv[1]);
    if (n < 0) {
        vm_error(vm, "read-bytes: n must be non-negative");
        return VALUE_NIL;
    }
    Value s = argv[0];
    Stream* st = (Stream*)untag_pointer(s);

    /* Non-blocking path for streams with O_NONBLOCK set */
    if (st->nonblocking && scheduler_can_park(vm)) {
        read_resume(vm);
        bool would_block = false;
        Value result = stream_read_bytes_nb(s, (size_t)n, &would_block);
        if (would_block) read_wait(vm, st, "read-bytes");
        else vm->read_deadline = 0;
        return result;
    }

    /* Blocking read (stdio or non-O_NONBLOCK streams) */
    return stream_read_bytes(s, (size_t)n);
}

/* read-bytes!: (read-bytes! stream buf) — read up to (remaining buf) bytes into
 * buf at its position and advance the position (NIO-style, the counterpart of
 * write-bytes). Returns the count as soon as some bytes arrive (parks until
 * then), 0 if buf has no room, nil at end of input. */
static Value native_read_bytes_bang(VM* vm, int argc, Value* argv) {
    if (argc != 2 || !is_stream(argv[0]) || !is_bytebuffer(argv[1])) {
        vm_error(vm, "read-bytes!: requires a stream and a bytebuffer");
        return VALUE_NIL;
    }
    Value buf = argv[1];
    size_t pos = bytebuffer_position(buf), lim = bytebuffer_limit(buf);
    if (pos >= lim) return make_fixnum(0);
    Stream* st = (Stream*)untag_pointer(argv[0]);
    bool can_park = st->nonblocking && scheduler_can_park(vm);
    if (can_park) read_resume(vm);
    ssize_t n = stream_read_raw(argv[0], bytebuffer_data(buf) + pos, lim - pos);
    if (n == STREAM_WOULDBLOCK) {
        if (can_park) { read_wait(vm, st, "read-bytes!"); return VALUE_NIL; }
        n = 0;   /* can't park here: report end of input rather than spin */
    }
    vm->read_deadline = 0;
    if (n <= 0) return VALUE_NIL;
    bytebuffer_set_position(buf, pos + (size_t)n);
    return make_fixnum(n);
}

/* write: (write stream s) */
static Value native_write_stream(VM* vm, int argc, Value* argv) {
    if (argc != 2) {
        vm_error(vm, "write: requires exactly 2 arguments");
        return VALUE_NIL;
    }
    if (!is_stream(argv[0])) {
        vm_error(vm, "write: first argument must be a stream");
        return VALUE_NIL;
    }
    if (!is_string(argv[1])) {
        vm_error(vm, "write: second argument must be a string");
        return VALUE_NIL;
    }
    native_stream_write(vm, "write", argv[0], string_cstr(argv[1]),
                        string_byte_length(argv[1]), false);
    return VALUE_NIL;
}

/* write-bytes: (write-bytes stream buf) — write buf's bytes from position to
 * limit and advance position to limit (NIO-style). Returns the byte count. */
static Value native_write_bytes(VM* vm, int argc, Value* argv) {
    if (argc != 2) {
        vm_error(vm, "write-bytes: requires 2 arguments (stream, buffer)");
        return VALUE_NIL;
    }
    if (!is_stream(argv[0])) {
        vm_error(vm, "write-bytes: first argument must be a stream");
        return VALUE_NIL;
    }
    if (!is_bytebuffer(argv[1])) {
        vm_error(vm, "write-bytes: second argument must be a bytebuffer");
        return VALUE_NIL;
    }
    Value buf = argv[1];
    size_t pos = bytebuffer_position(buf);
    size_t n = bytebuffer_limit(buf) - pos;
    if (!native_stream_write(vm, "write-bytes", argv[0],
                             (const char*)bytebuffer_data(buf) + pos, n, false)) {
        return VALUE_NIL;
    }
    bytebuffer_set_position(buf, pos + n);
    return make_fixnum((int64_t)n);
}

/* flush: (flush stream) */
static Value native_flush(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "flush: requires exactly 1 argument");
        return VALUE_NIL;
    }
    if (!is_stream(argv[0])) {
        vm_error(vm, "flush: argument must be a stream");
        return VALUE_NIL;
    }
    native_stream_write(vm, "flush", argv[0], NULL, 0, true);
    return VALUE_NIL;
}

/* slurp: (slurp path) */
static Value native_slurp(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "slurp: requires exactly 1 argument");
        return VALUE_NIL;
    }
    if (!is_string(argv[0])) {
        vm_error(vm, "slurp: argument must be a string");
        return VALUE_NIL;
    }
    const char* slurp_path = string_cstr(argv[0]);
    Value result = stream_slurp(slurp_path);
    if (is_nil(result)) {
        char buf[512];
        snprintf(buf, sizeof(buf), "slurp: failed to read '%s': %s", slurp_path, strerror(errno));
        vm_throw_error(vm, buf);
        return VALUE_NIL;
    }
    return result;
}

/* spit: (spit path content) or (spit path content :append true) */
static Value native_spit(VM* vm, int argc, Value* argv) {
    if (argc < 2 || argc > 4) {
        vm_error(vm, "spit: requires 2 to 4 arguments");
        return VALUE_NIL;
    }
    if (!is_string(argv[0]) || !(is_string(argv[1]) || is_bytebuffer(argv[1]))) {
        vm_error(vm, "spit: path must be a string, content a string or ByteBuffer");
        return VALUE_NIL;
    }
    bool append = false;
    if (argc == 4) {
        /* Check for :append true */
        if (is_pointer(argv[2]) && object_type(argv[2]) == TYPE_KEYWORD &&
            strcmp(keyword_name(argv[2]), "append") == 0 &&
            is_true(argv[3])) {
            append = true;
        }
    }
    int ret = is_bytebuffer(argv[1])
        ? stream_spit(string_cstr(argv[0]), (const char*)bytebuffer_data(argv[1]),
                      bytebuffer_capacity(argv[1]), append)
        : stream_spit(string_cstr(argv[0]), string_cstr(argv[1]),
                      string_byte_length(argv[1]), append);
    if (ret != 0) {
        char buf[512];
        snprintf(buf, sizeof(buf), "spit: failed to write '%s': %s", string_cstr(argv[0]), strerror(errno));
        vm_throw_error(vm, buf);
        return VALUE_NIL;
    }
    return VALUE_NIL;
}

/* (__string-stream) => a write-only stream that keeps what is written */
static Value native_string_stream(VM* vm, int argc, Value* argv) {
    (void)argv;
    if (argc != 0) { vm_error(vm, "__string-stream: takes no arguments"); return VALUE_NIL; }
    return stream_string_new();
}

/* (__string-stream-contents s) => what was written to s so far */
static Value native_string_stream_contents(VM* vm, int argc, Value* argv) {
    if (argc != 1 || !is_stream(argv[0]) ||
        ((Stream*)untag_pointer(argv[0]))->kind != STREAM_STRING) {
        vm_error(vm, "__string-stream-contents: requires a string stream");
        return VALUE_NIL;
    }
    return stream_string_contents(argv[0]);
}

/* stream?: (stream? x) */
static Value native_stream_q(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "stream?: requires exactly 1 argument");
        return VALUE_NIL;
    }
    return is_stream(argv[0]) ? VALUE_TRUE : VALUE_FALSE;
}

void core_register_streams(void) {
    Namespace* core_ns = namespace_registry_get_or_create(global_namespace_registry, "beer.core");
    if (!core_ns) return;

    register_native(core_ns, "open", native_open);
    register_native(core_ns, "close", native_close);
    register_native(core_ns, "read-line", native_read_line);
    register_native(core_ns, "read-bytes", native_read_bytes);
    register_native(core_ns, "read-bytes!", native_read_bytes_bang);
    register_native(core_ns, "set-read-timeout!", native_set_read_timeout);
    register_native(core_ns, "write", native_write_stream);
    register_native(core_ns, "write-bytes", native_write_bytes);
    register_native(core_ns, "flush", native_flush);
    register_native(core_ns, "__slurp", native_slurp);
    register_native(core_ns, "__spit", native_spit);
    register_native(core_ns, "stream?", native_stream_q);
    register_native(core_ns, "__string-stream", native_string_stream);
    register_native(core_ns, "__string-stream-contents", native_string_stream_contents);
}

/* =================================================================
 * Concurrency: Channels and Task predicates
 * ================================================================= */

/* chan: (chan) or (chan n) — create unbuffered or buffered channel */
static Value native_chan(VM* vm, int argc, Value* argv) {
    if (argc > 1) {
        vm_error(vm, "chan: requires 0 or 1 arguments");
        return VALUE_NIL;
    }
    int capacity = 0;
    if (argc == 1) {
        if (!is_fixnum(argv[0])) {
            vm_error(vm, "chan: capacity must be an integer");
            return VALUE_NIL;
        }
        capacity = (int)untag_fixnum(argv[0]);
        if (capacity < 0) {
            vm_error(vm, "chan: capacity must be non-negative");
            return VALUE_NIL;
        }
    }
    return channel_new(capacity);
}

/* >! and <! are now special forms (OP_CHAN_SEND/OP_CHAN_RECV) */

/* close!: (close! ch) — close channel */
/* (offer! ch v) — put v only if it can go in now (a waiting taker, or room
 * in the buffer); never blocks. true if put, false otherwise (also when
 * the channel is closed) */
static Value native_offer(VM* vm, int argc, Value* argv) {
    if (argc != 2 || !is_channel(argv[0])) {
        vm_error(vm, "offer!: requires a channel and a value");
        return VALUE_NIL;
    }
    if (channel_get(argv[0])->closed) return VALUE_FALSE;
    Scheduler* sched = vm->scheduler ? vm->scheduler : global_scheduler;
    /* No task: channel_send never blocks, it just reports whether it sent */
    return channel_send(argv[0], argv[1], sched, NULL) ? VALUE_TRUE : VALUE_FALSE;
}

/* (poll! ch) — a value if one can be taken now, else nil; never blocks */
static Value native_poll(VM* vm, int argc, Value* argv) {
    if (argc != 1 || !is_channel(argv[0])) {
        vm_error(vm, "poll!: requires a channel");
        return VALUE_NIL;
    }
    Scheduler* sched = vm->scheduler ? vm->scheduler : global_scheduler;
    Value out = VALUE_NIL;
    if (!channel_recv(argv[0], sched, NULL, &out)) return VALUE_NIL;
    return out;  /* channel_recv hands over its reference */
}

static Value native_chan_close(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "close!: requires 1 argument (channel)");
        return VALUE_NIL;
    }
    if (!is_channel(argv[0])) {
        vm_error(vm, "close!: argument must be a channel");
        return VALUE_NIL;
    }
    Scheduler* sched = vm->scheduler ? vm->scheduler : global_scheduler;
    if (sched) {
        channel_close(argv[0], sched);
    } else {
        Channel* ch = channel_get(argv[0]);
        ch->closed = true;
    }
    return VALUE_NIL;
}

/* channel?: (channel? x) */
static Value native_channel_q(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "channel?: requires 1 argument");
        return VALUE_NIL;
    }
    return is_channel(argv[0]) ? VALUE_TRUE : VALUE_FALSE;
}

/* task?: (task? x) */
static Value native_task_q(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "task?: requires 1 argument");
        return VALUE_NIL;
    }
    return is_task(argv[0]) ? VALUE_TRUE : VALUE_FALSE;
}

/* =================================================================
 * beer.tar namespace — tar archive operations
 * ================================================================= */

/* (tar/list path) => vector of maps [{:name "foo" :size 123 :offset 512} ...] */
static Value native_tar_list(VM* vm, int argc, Value* argv) {
    if (argc != 1 || !is_string(argv[0])) {
        vm_error(vm, "tar/list: requires 1 string argument (path)");
        return VALUE_NIL;
    }
    TarEntry* entries = NULL;
    int count = tar_list_entries(string_cstr(argv[0]), &entries);
    Value result = vector_create((size_t)(count > 0 ? count : 0));
    for (int i = 0; i < count; i++) {
        Value m = hashmap_create_default();
        Value k_name = keyword_intern("name");
        Value k_size = keyword_intern("size");
        Value k_offset = keyword_intern("offset");
        Value v_name = string_from_cstr(entries[i].ns_path);
        Value v_size = make_fixnum((int64_t)entries[i].file_size);
        Value v_offset = make_fixnum((int64_t)entries[i].data_offset);
        hashmap_set(m, k_name, v_name);
        hashmap_set(m, k_size, v_size);
        hashmap_set(m, k_offset, v_offset);
        object_release(v_name);
        vector_push(result, m);
        object_release(m);
    }
    free(entries);
    return result;
}

/* (tar/read-entry path name) => string; (tar/read-entry-bytes path name) => ByteBuffer */
static Value tar_read_entry(VM* vm, int argc, Value* argv, bool as_bytes) {
    const char* who = as_bytes ? "tar/read-entry-bytes" : "tar/read-entry";
    char msg[160];
    if (argc != 2 || !is_string(argv[0]) || !is_string(argv[1])) {
        snprintf(msg, sizeof(msg), "%s: requires 2 string arguments (path name)", who);
        vm_error(vm, msg);
        return VALUE_NIL;
    }
    size_t len = 0;
    char* contents = tar_read_file(string_cstr(argv[0]), string_cstr(argv[1]), &len);
    if (!contents) {
        snprintf(msg, sizeof(msg), "%s: entry not found in tar", who);
        vm_error(vm, msg);
        return VALUE_NIL;
    }
    Value result = as_bytes ? bytebuffer_from_buffer(contents, len)
                            : string_from_buffer(contents, len);
    free(contents);
    if (is_nil(result)) {
        vm_error(vm, "tar/read-entry: entry is not UTF-8 text (use tar/read-entry-bytes)");
        return VALUE_NIL;
    }
    return result;
}

static Value native_tar_read_entry(VM* vm, int argc, Value* argv) {
    return tar_read_entry(vm, argc, argv, false);
}

static Value native_tar_read_entry_bytes(VM* vm, int argc, Value* argv) {
    return tar_read_entry(vm, argc, argv, true);
}

/* (tar/bytes file-map) => the archive as a ByteBuffer
   file-map: {"rel/path" contents ...}, contents a string or ByteBuffer */
static Value native_tar_bytes(VM* vm, int argc, Value* argv) {
    if (argc != 1 || !is_pointer(argv[0]) || object_type(argv[0]) != TYPE_HASHMAP) {
        vm_error(vm, "tar/bytes: requires a map of entry name to contents");
        return VALUE_NIL;
    }
    Value keys = hashmap_keys(argv[0]);
    size_t n = vector_length(keys);
    const char** names = xmalloc((n ? n : 1) * sizeof(char*));
    const char** contents = xmalloc((n ? n : 1) * sizeof(char*));
    size_t* lens = xmalloc((n ? n : 1) * sizeof(size_t));

    for (size_t i = 0; i < n; i++) {
        Value k = vector_get(keys, i);
        Value v = hashmap_get(argv[0], k);   /* borrowed: the map holds it */
        if (!is_string(k) || !(is_string(v) || is_bytebuffer(v))) {
            free(names); free(contents); free(lens);
            object_release(keys);
            vm_error(vm, "tar/bytes: names must be strings, contents strings or ByteBuffers");
            return VALUE_NIL;
        }
        names[i] = string_cstr(k);
        if (is_bytebuffer(v)) {
            contents[i] = (const char*)bytebuffer_data(v);
            lens[i] = bytebuffer_capacity(v);
        } else {
            contents[i] = string_cstr(v);
            lens[i] = string_byte_length(v);
        }
    }

    size_t len = 0;
    char* archive = tar_build(names, contents, lens, (int)n, &len);
    free(names); free(contents); free(lens);
    object_release(keys);
    if (!archive) {
        vm_error(vm, "tar/bytes: an entry name is too long for ustar");
        return VALUE_NIL;
    }
    Value result = bytebuffer_from_buffer(archive, len);
    free(archive);
    return result;
}

static const NativeDoc tar_docs[] = {
    { "tar-list", "([path])", "The entries of the tar file at path: a vector of {:name :size :offset} maps." },
    { "tar-read-entry", "([path name])", "The contents of entry name in the tar file at path, as a string. Throws if there is no such entry or it isn't UTF-8 text." },
    { "tar-read-entry-bytes", "([path name])", "The contents of entry name in the tar file at path, as a ByteBuffer. Throws if there is no such entry." },
    { "tar-bytes", "([files])", "A tar archive, as a ByteBuffer, from a map of entry name to contents (a string, or a ByteBuffer: all of it)." },
};

void core_register_tar(void) {
    docs_register("beer.tar", tar_docs, sizeof(tar_docs) / sizeof(tar_docs[0]));
    Namespace* tar_ns = namespace_registry_get_or_create(global_namespace_registry, "beer.tar");
    if (!tar_ns) return;
    register_native(tar_ns, "tar-list", native_tar_list);
    register_native(tar_ns, "tar-read-entry", native_tar_read_entry);
    register_native(tar_ns, "tar-read-entry-bytes", native_tar_read_entry_bytes);
    register_native(tar_ns, "tar-bytes", native_tar_bytes);
}

/* (sleep ms) — suspend current task for ms milliseconds */
/* nano-time: monotonic nanoseconds, for measuring intervals (like
 * System/nanoTime: the origin is arbitrary) */
static Value native_nano_time(VM* vm, int argc, Value* argv) {
    (void)argv;
    if (argc != 0) { vm_error(vm, "nano-time: takes no arguments"); return VALUE_NIL; }
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return make_fixnum((int64_t)now.tv_sec * 1000000000LL + now.tv_nsec);
}

/* current-time-millis: wall-clock milliseconds since the Unix epoch */
static Value native_current_time_millis(VM* vm, int argc, Value* argv) {
    (void)argv;
    if (argc != 0) { vm_error(vm, "current-time-millis: takes no arguments"); return VALUE_NIL; }
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    return make_fixnum((int64_t)now.tv_sec * 1000LL + now.tv_nsec / 1000000);
}

static Value native_sleep(VM* vm, int argc, Value* argv) {
    /* Retry path: deadline was already set; check if it has passed */
    if (vm->sleep_wake_at != 0) {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        int64_t now_ns = (int64_t)now.tv_sec * 1000000000LL + now.tv_nsec;
        if (now_ns >= vm->sleep_wake_at) {
            vm->sleep_wake_at = 0;
            return VALUE_NIL;  /* Done sleeping */
        }
        /* Not yet — re-add to sleep list and block again */
        scheduler_sleep(vm->scheduler, vm->scheduler->current, vm->sleep_wake_at);
        vm->native_blocked = true;
        vm->yielded        = true;
        return VALUE_NIL;
    }

    if (argc < 1) {
        vm_error(vm, "sleep: requires 1 argument (milliseconds)");
        return VALUE_NIL;
    }
    int64_t ms = 0;
    if (is_fixnum(argv[0])) {
        ms = untag_fixnum(argv[0]);
    } else if (is_float(argv[0])) {
        ms = (int64_t)untag_float(argv[0]);
    } else {
        vm_error(vm, "sleep: argument must be a number");
        return VALUE_NIL;
    }
    if (ms <= 0) return VALUE_NIL;

    if (vm->scheduler && vm->scheduler->current) {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        int64_t wake_ns = (int64_t)now.tv_sec * 1000000000LL
                        + (int64_t)now.tv_nsec
                        + ms * 1000000LL;
        vm->sleep_wake_at = wake_ns;
        scheduler_sleep(vm->scheduler, vm->scheduler->current, wake_ns);
        vm->native_blocked = true;
        vm->yielded        = true;
    } else {
        /* No scheduler — blocking sleep */
        struct timespec ts;
        ts.tv_sec  = ms / 1000;
        ts.tv_nsec = (ms % 1000) * 1000000L;
        nanosleep(&ts, NULL);
    }
    return VALUE_NIL;
}

/* task-watch: register a callback for task completion */
static Value native_task_watch(VM* vm, int argc, Value* argv) {
    if (argc != 2) {
        vm_error(vm, "task-watch: expected 2 arguments (task, callback)");
        return VALUE_NIL;
    }
    if (!is_task(argv[0])) {
        vm_error(vm, "task-watch: first argument must be a task");
        return VALUE_NIL;
    }
    if (!is_function(argv[1]) && !is_native_function(argv[1]) && !is_var(argv[1])) {
        vm_error(vm, "task-watch: second argument must be a function or a var");
        return VALUE_NIL;
    }

    Task* task = task_get(argv[0]);

    if (task->state == TASK_DONE) {
        /* Task already done — add watcher and fire immediately */
        if (vm->scheduler) {
            task_add_watcher(task, argv[1]);
            scheduler_fire_watchers(vm->scheduler, task);
        }
    } else {
        task_add_watcher(task, argv[1]);
    }

    /* Return owned ref — VM expects native to return an owned reference */
    if (is_pointer(argv[0])) object_retain(argv[0]);
    return argv[0];
}

void core_register_concurrency(void) {
    Namespace* core_ns = namespace_registry_get_or_create(global_namespace_registry, "beer.core");
    if (!core_ns) return;

    register_native(core_ns, "chan", native_chan);
    /* >! and <! are now special forms (OP_CHAN_SEND/OP_CHAN_RECV) */
    register_native(core_ns, "close!", native_chan_close);
    register_native(core_ns, "offer!", native_offer);
    register_native(core_ns, "poll!", native_poll);
    register_native(core_ns, "channel?", native_channel_q);
    register_native(core_ns, "task?", native_task_q);
    register_native(core_ns, "task-watch", native_task_watch);
    register_native(core_ns, "sleep", native_sleep);
    register_native(core_ns, "nano-time", native_nano_time);
    register_native(core_ns, "current-time-millis", native_current_time_millis);
}

/* =================================================================
 * Atoms
 * ================================================================= */

#include "atom.h"

/* (atom val) */
static Value native_atom(VM* vm, int argc, Value* argv) {
    (void)vm;
    if (argc != 1) {
        vm_error(vm, "atom expects 1 argument");
        return VALUE_NIL;
    }
    return atom_new(argv[0]);
}

/* (deref ref) */
static Value native_deref(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "deref expects 1 argument");
        return VALUE_NIL;
    }
    if (is_var(argv[0])) {
        Value v = var_get_value((Var*)untag_pointer(argv[0]));
        if (is_pointer(v)) object_retain(v);
        return v;
    }
    if (!is_atom(argv[0])) {
        vm_error(vm, "deref expects an atom or a var");
        return VALUE_NIL;
    }
    Value val = atom_deref(argv[0]);
    /* Return owned ref */
    if (is_pointer(val)) object_retain(val);
    return val;
}

/* (reset! atom val) */
static Value native_reset(VM* vm, int argc, Value* argv) {
    if (argc != 2) {
        vm_error(vm, "reset! expects 2 arguments");
        return VALUE_NIL;
    }
    if (!is_atom(argv[0])) {
        vm_error(vm, "reset! expects an atom as first argument");
        return VALUE_NIL;
    }
    Value result = atom_reset(argv[0], argv[1]);
    /* Return owned ref */
    if (is_pointer(result)) object_retain(result);
    return result;
}


/* (compare-and-set! atom old new) */
static Value native_compare_and_set(VM* vm, int argc, Value* argv) {
    if (argc != 3) {
        vm_error(vm, "compare-and-set! expects 3 arguments");
        return VALUE_NIL;
    }
    if (!is_atom(argv[0])) {
        vm_error(vm, "compare-and-set! expects an atom as first argument");
        return VALUE_NIL;
    }
    return atom_compare_and_set(argv[0], argv[1], argv[2]) ? VALUE_TRUE : VALUE_FALSE;
}

/* (var? x) */
static Value native_var_q(VM* vm, int argc, Value* argv) {
    if (argc != 1) { vm_error(vm, "var?: requires exactly 1 argument"); return VALUE_NIL; }
    return is_var(argv[0]) ? VALUE_TRUE : VALUE_FALSE;
}

static Var* resolve_symbol_to_var(VM* vm, Value sym);

/* (resolve sym) — the var sym names, as meta resolves it, or nil */
static Value native_resolve(VM* vm, int argc, Value* argv) {
    if (argc != 1) { vm_error(vm, "resolve: requires exactly 1 argument"); return VALUE_NIL; }
    if (!is_pointer(argv[0]) || object_type(argv[0]) != TYPE_SYMBOL) {
        vm_error(vm, "resolve: argument must be a symbol");
        return VALUE_NIL;
    }
    Var* var = resolve_symbol_to_var(vm, argv[0]);
    if (!var) return VALUE_NIL;
    Value v = tag_pointer(var);
    object_retain(v);
    return v;
}

/* (bound? & vars) — a def always gives a var a value, so every var is */
static Value native_bound_q(VM* vm, int argc, Value* argv) {
    for (int i = 0; i < argc; i++) {
        if (!is_var(argv[i])) { vm_error(vm, "bound?: arguments must be vars"); return VALUE_NIL; }
    }
    return VALUE_TRUE;
}

/* (atom? x) */
static Value native_atom_q(VM* vm, int argc, Value* argv) {
    (void)vm;
    if (argc != 1) return VALUE_FALSE;
    return is_atom(argv[0]) ? VALUE_TRUE : VALUE_FALSE;
}

void core_register_atoms(void) {
    Namespace* core_ns = namespace_registry_get_or_create(global_namespace_registry, "beer.core");
    if (!core_ns) return;

    register_native(core_ns, "atom", native_atom);
    register_native(core_ns, "deref", native_deref);
    register_native(core_ns, "reset!", native_reset);
    register_native(core_ns, "compare-and-set!", native_compare_and_set);
    register_native(core_ns, "atom?", native_atom_q);
    register_native(core_ns, "var?", native_var_q);
    register_native(core_ns, "resolve", native_resolve);
    register_native(core_ns, "bound?", native_bound_q);
}

/* =================================================================
 * Metadata: meta, with-meta, alter-meta!, __print-doc
 * ================================================================= */

/* Helper: resolve a symbol to its Var. Unqualified: current ns, then
 * beer.core. Qualified: the current ns's aliases, then the namespace. */
static Var* resolve_symbol_to_var(VM* vm __attribute__((unused)), Value sym) {
    return namespace_resolve_var(namespace_registry_current(global_namespace_registry), sym);
}

/* A var's metadata (owned). Natives get theirs from the doc tables on
 * first use; (def alias native) in the native's namespace finds the
 * native's entry. */
static Value var_meta(Var* var) {
    if (is_nil(var->meta) && !is_nil(var->ns)) {
        const char* ns_name = symbol_str(var->ns);
        var->meta = docs_lookup(ns_name, symbol_str(var->name));
        if (is_nil(var->meta) && is_native_function(var->value)) {
            var->meta = docs_lookup(ns_name, native_function_name(var->value));
        }
    }
    Value m = var->meta;
    if (is_pointer(m)) object_retain(m);
    return m;
}

/* (meta x) — if x is symbol, resolve to Var and return its meta;
 *            if x is function, return function meta;
 *            otherwise nil */
/* (__set-meta! sym m) — set var sym's metadata; returns m (alter-meta! in
 * lib/core.beer) */
static Value native_set_meta(VM* vm, int argc, Value* argv) {
    bool sym = is_pointer(argv[0]) && object_type(argv[0]) == TYPE_SYMBOL;
    if (argc != 2 || !(sym || is_var(argv[0]))) {
        vm_error(vm, "alter-meta!: first argument must be a symbol or a var");
        return VALUE_NIL;
    }
    Var* var = sym ? resolve_symbol_to_var(vm, argv[0]) : (Var*)untag_pointer(argv[0]);
    if (!var) {
        char buf[256];
        snprintf(buf, sizeof(buf), "alter-meta!: var not found: %s", symbol_str(argv[0]));
        vm_throw_error(vm, buf);
        return VALUE_NIL;
    }
    Value old = var->meta;
    var->meta = argv[1];
    if (is_pointer(argv[1])) object_retain(argv[1]);
    if (is_pointer(old)) object_release(old);
    if (is_pointer(argv[1])) object_retain(argv[1]);
    return argv[1];
}

static Value native_meta(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "meta: requires exactly 1 argument");
        return VALUE_NIL;
    }
    Value x = argv[0];

    if (is_pointer(x) && object_type(x) == TYPE_SYMBOL) {
        Var* var = resolve_symbol_to_var(vm, x);
        return var ? var_meta(var) : VALUE_NIL;
    }

    if (is_var(x)) return var_meta((Var*)untag_pointer(x));

    if (is_function(x)) {
        Value m = function_get_meta(x);
        if (is_pointer(m)) object_retain(m);
        return m;
    }

    return VALUE_NIL;
}

/* (with-meta x m) — set metadata on a function, return x */
static Value native_with_meta(VM* vm, int argc, Value* argv) {
    if (argc != 2) {
        vm_error(vm, "with-meta: requires exactly 2 arguments");
        return VALUE_NIL;
    }
    Value x = argv[0];
    Value m = argv[1];

    if (is_function(x)) {
        function_set_meta(x, m);
        object_retain(x);
        return x;
    }

    vm_error(vm, "with-meta: first argument must be a function");
    return VALUE_NIL;
}


/* (__print-doc name-str meta-map) — print documentation */
static Value native___print_doc(VM* vm, int argc, Value* argv) {
    (void)vm;
    if (argc != 2) return VALUE_NIL;

    Value name_str = argv[0];
    Value meta_map = argv[1];
    Value out = current_out();

    stream_write_string(out, "-------------------------\n", 26);

    if (is_string(name_str)) {
        stream_write_string(out, string_cstr(name_str), (int)string_byte_length(name_str));
    }
    stream_write_string(out, "\n", 1);

    if (is_pointer(meta_map) && object_type(meta_map) == TYPE_HASHMAP) {
        Value arglists = hashmap_get(meta_map, keyword_intern("arglists"));
        if (!is_nil(arglists)) {
            size_t cap = 64;
            char* buf = xmalloc(cap);
            size_t len = value_sprint_readable(arglists, &buf, &cap, 0);
            stream_write_string(out, buf, len);
            stream_write_string(out, "\n", 1);
            free(buf);
        }
        Value doc_key = keyword_intern("doc");
        Value doc_val = hashmap_get(meta_map, doc_key);
        if (!is_nil(doc_val) && is_string(doc_val)) {
            stream_write_string(out, "  ", 2);
            stream_write_string(out, string_cstr(doc_val), (int)string_byte_length(doc_val));
            stream_write_string(out, "\n", 1);
        } else {
            stream_write_string(out, "  No documentation found.\n", 26);
        }
    } else {
        stream_write_string(out, "  No documentation found.\n", 26);
    }

    stream_write_string(out, "-------------------------\n", 26);
    stream_flush(out);
    return VALUE_NIL;
}

void core_register_metadata(void) {
    Namespace* core_ns = namespace_registry_get_or_create(global_namespace_registry, "beer.core");
    if (!core_ns) return;

    register_native(core_ns, "meta", native_meta);
    register_native(core_ns, "with-meta", native_with_meta);
    register_native(core_ns, "__set-meta!", native_set_meta);
    register_native(core_ns, "__print-doc", native___print_doc);
}

/* =================================================================
 * macroexpand-1 / macroexpand
 * ================================================================= */

/* Helper: if form is (macro-name args...), expand once; else return form unchanged.
 * Returns an OWNED reference (caller must release if heap object). */
static Value do_macroexpand_1(VM* vm, Value form) {
    if (!is_cons(form)) goto return_form;

    Value head = car(form);
    if (!is_pointer(head) || object_type(head) != TYPE_SYMBOL) goto return_form;

    if (!global_namespace_registry) goto return_form;
    Namespace* ns = namespace_registry_current(global_namespace_registry);
    if (!ns) goto return_form;

    Var* var = namespace_lookup(ns, head);
    if (!var) {
        Namespace* core_ns = namespace_registry_get_core(global_namespace_registry);
        if (core_ns && core_ns != ns) {
            var = namespace_lookup(core_ns, head);
        }
    }
    if (!var || !var->is_macro) goto return_form;

    Value macro_fn = var_get_value(var);

    /* Collect unevaluated arg forms */
    Value arg_forms = cdr(form);
    int n_args = 0;
    Value cur = arg_forms;
    while (is_cons(cur)) { n_args++; cur = cdr(cur); }

    /* Build mini constant pool: [arg0, arg1, ..., macro_fn] */
    int n_consts = n_args + 1;
    Value* consts = xmalloc(sizeof(Value) * (size_t)n_consts);
    cur = arg_forms;
    for (int i = 0; i < n_args; i++) {
        consts[i] = car(cur);
        cur = cdr(cur);
    }
    consts[n_args] = macro_fn;

    /* Build mini bytecode */
    size_t code_size = (size_t)(n_consts * 5 + 3 + 1);
    uint8_t* code = xmalloc(code_size);
    size_t pc = 0;

    for (int i = 0; i < n_args; i++) {
        code[pc++] = OP_PUSH_CONST;
        code[pc++] = (uint8_t)(i & 0xFF);
        code[pc++] = (uint8_t)((i >> 8) & 0xFF);
        code[pc++] = (uint8_t)((i >> 16) & 0xFF);
        code[pc++] = (uint8_t)((i >> 24) & 0xFF);
    }
    code[pc++] = OP_PUSH_CONST;
    code[pc++] = (uint8_t)(n_args & 0xFF);
    code[pc++] = (uint8_t)((n_args >> 8) & 0xFF);
    code[pc++] = (uint8_t)((n_args >> 16) & 0xFF);
    code[pc++] = (uint8_t)((n_args >> 24) & 0xFF);
    code[pc++] = OP_CALL;
    code[pc++] = (uint8_t)(n_args & 0xFF);
    code[pc++] = (uint8_t)((n_args >> 8) & 0xFF);
    code[pc++] = OP_HALT;

    VM* tmp_vm = vm_new(256);
    tmp_vm->scheduler = vm->scheduler;
    vm_load_code(tmp_vm, code, (int)pc);
    vm_load_constants(tmp_vm, consts, n_consts);
    vm_trust_loaded_code(tmp_vm);  /* generated call stub */

    Value result = VALUE_NIL;
    if (!scheduler_run_nested(vm, tmp_vm)) {
        /* interrupted: rethrown in vm */
    } else if (tmp_vm->error) {
        char buf[256];
        snprintf(buf, sizeof(buf), "macroexpand failed: %s", tmp_vm->error_msg);
        vm_error(vm, buf);
    } else if (tmp_vm->stack_pointer > 0) {
        result = tmp_vm->stack[tmp_vm->stack_pointer - 1];
        if (is_pointer(result)) object_retain(result);
    }

    vm_free(tmp_vm);
    free(code);
    free(consts);
    return result;

return_form:
    if (is_pointer(form)) object_retain(form);
    return form;
}

static Value native_macroexpand_1(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "macroexpand-1: requires exactly 1 argument");
        return VALUE_NIL;
    }
    return do_macroexpand_1(vm, argv[0]);
}

static Value native_macroexpand(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "macroexpand: requires exactly 1 argument");
        return VALUE_NIL;
    }
    Value form = argv[0];
    if (is_pointer(form)) object_retain(form);  /* own our working copy */
    for (;;) {
        Value expanded = do_macroexpand_1(vm, form);  /* returns owned ref */
        if (vm->error) {
            if (is_pointer(form)) object_release(form);
            return VALUE_NIL;
        }
        if (value_equal(expanded, form)) {
            if (is_pointer(expanded)) object_release(expanded);
            return form;  /* already owned */
        }
        if (is_pointer(form)) object_release(form);
        form = expanded;
    }
}

/* =================================================================
 * load: Read, compile, and execute all forms from a file
 * ================================================================= */

/* Compiled units stay alive for the whole run: function templates point
 * into their bytecode and constants, so freeing one leaves dangling code. */
static CompiledCode** load_units = NULL;
static Value** load_constants = NULL;
static int n_load_units = 0;
static int cap_load_units = 0;

/* Also called by beer.c (embeddable API) */
void core_retain_unit(CompiledCode* code, Value* constants) {
    if (n_load_units == cap_load_units) {
        cap_load_units = cap_load_units ? cap_load_units * 2 : 256;
        load_units = xrealloc(load_units, sizeof(*load_units) * (size_t)cap_load_units);
        load_constants = xrealloc(load_constants, sizeof(*load_constants) * (size_t)cap_load_units);
    }
    load_units[n_load_units] = code;
    load_constants[n_load_units] = constants;
    n_load_units++;
}

/* Load and execute beerlang source from a buffer (used by tar require) */
/* (__compile form) / (__compile form name) => a 0-arg fn whose body is form,
 * compiled in the current namespace. eval and load-string (lib/core.beer)
 * call it in the caller's own VM: no child task, no nested scheduler loop. */
static Value native_compile(VM* caller_vm, int argc, Value* argv) {
    if (argc < 1 || argc > 2 || (argc == 2 && !is_string(argv[1]))) {
        vm_error(caller_vm, "__compile: usage (__compile form) or (__compile form name)");
        return VALUE_NIL;
    }
    const char* name = argc == 2 ? string_cstr(argv[1]) : "<eval>";

    /* (fn [] form) */
    Value params = vector_create(0);
    Value items[3] = { symbol_intern("fn"), params, argv[0] };
    Value fn_form = list_from_array(items, 3);
    object_release(params);

    Compiler* compiler = compiler_new(name);
    CompiledCode* code = compile(compiler, fn_form);
    object_release(fn_form);
    if (compiler_has_error(compiler)) {
        char buf[512];
        snprintf(buf, sizeof(buf), "compile error: %s", compiler_error_msg(compiler));
        compiled_code_free(code);
        compiler_free(compiler);
        vm_throw_error(caller_vm, buf);
        return VALUE_NIL;
    }
    compiler_free(compiler);

    int n_constants = (int)vector_length(code->constants);
    Value* constants = xmalloc((size_t)n_constants * sizeof(Value));
    for (int j = 0; j < n_constants; j++) {
        constants[j] = vector_get(code->constants, (size_t)j);
        if (is_pointer(constants[j])) object_retain(constants[j]);
    }
    Namespace* cur_ns = namespace_registry_current(global_namespace_registry);
    const char* cur_ns_name = cur_ns ? cur_ns->name : NULL;
    for (int j = 0; j < n_constants; j++) {
        if (is_function(constants[j])) {
            function_set_code(constants[j],
                              code->bytecode, (int)code->code_size,
                              constants, n_constants);
            function_set_ns_name(constants[j], cur_ns_name);
            object_make_immortal(constants[j]);
        }
    }

    /* The unit's top-level code only pushes the fn; run it to get it */
    VM* tmp = vm_new(16);
    tmp->scheduler = caller_vm->scheduler;
    vm_load_code(tmp, code->bytecode, (int)code->code_size);
    vm_load_constants(tmp, constants, n_constants);
    vm_run(tmp);
    Value fn = VALUE_NIL;
    if (tmp->error) {
        char buf[512];
        snprintf(buf, sizeof(buf), "compile error: %s", tmp->error_msg);
        vm_throw_error(caller_vm, buf);
    } else if (tmp->stack_pointer > 0) {
        fn = tmp->stack[tmp->stack_pointer - 1];
        if (is_pointer(fn)) object_retain(fn);
    }
    vm_free(tmp);

    /* Functions point into the unit's code and constants: keep them */
    core_retain_unit(code, constants);
    return fn;
}

/* Read, compile and run every form of source in the current namespace.
 * Errors are thrown in caller_vm (catchable when it has a handler) and
 * name the source and the form. */
static Value load_forms(VM* caller_vm, const char* source, const char* name);

/* Like Clojure's load, the current namespace is restored afterwards, so a
 * file's (ns ...) doesn't stay in effect for the caller */
Value core_load_source(VM* caller_vm, const char* source, const char* name) {
    Namespace* saved = namespace_registry_current(global_namespace_registry);
    Value result = load_forms(caller_vm, source, name);
    if (saved && namespace_registry_current(global_namespace_registry) != saved)
        set_current_ns(saved);
    return result;
}

/* core_load_source in namespace ns (created if needed) */
Value core_load_source_ns(VM* caller_vm, const char* source, const char* name, const char* ns) {
    Namespace* saved = namespace_registry_current(global_namespace_registry);
    Namespace* target = namespace_registry_get_or_create(global_namespace_registry, ns);
    if (!target) {
        vm_error(caller_vm, "load: failed to create namespace");
        return VALUE_NIL;
    }
    set_current_ns(target);
    Value result = load_forms(caller_vm, source, name);
    if (saved) set_current_ns(saved);
    return result;
}

static Value load_forms(VM* caller_vm, const char* source, const char* name) {
    char buf[512];
    /* Form by form: each form is read after the previous one ran, so a
     * file's (ns ...) is in effect for ::kw in the forms after it */
    Reader* reader = reader_new(source, name);
    Value last_result = VALUE_NIL;

    for (size_t i = 0; !reader_at_end(reader); i++) {
        Value form = reader_read(reader);
        if (reader_has_error(reader)) {
            snprintf(buf, sizeof(buf), "load: read error in %s: %s", name, reader_error_msg(reader));
            reader_free(reader);
            if (is_pointer(form)) object_release(form);
            if (is_pointer(last_result)) object_release(last_result);
            vm_throw_error(caller_vm, buf);
            return VALUE_NIL;
        }

        Compiler* compiler = compiler_new(name);
        CompiledCode* code = compile(compiler, form);

        if (compiler_has_error(compiler)) {
            snprintf(buf, sizeof(buf), "load: compile error in %s (form %zu): %s",
                     name, i + 1, compiler_error_msg(compiler));
            compiled_code_free(code);
            compiler_free(compiler);
            if (is_pointer(form)) object_release(form);
            reader_free(reader);
            if (is_pointer(last_result)) object_release(last_result);
            vm_throw_error(caller_vm, buf);
            return VALUE_NIL;
        }
        compiler_free(compiler);

        int n_constants = (int)vector_length(code->constants);
        Value* constants = xmalloc((size_t)n_constants * sizeof(Value));
        for (int j = 0; j < n_constants; j++) {
            constants[j] = vector_get(code->constants, (size_t)j);
            if (is_pointer(constants[j])) object_retain(constants[j]);
        }

        Namespace* cur_ns = namespace_registry_current(global_namespace_registry);
        const char* cur_ns_name = cur_ns ? cur_ns->name : NULL;
        for (int j = 0; j < n_constants; j++) {
            if (is_function(constants[j])) {
                function_set_code(constants[j],
                                  code->bytecode, (int)code->code_size,
                                  constants, n_constants);
                function_set_ns_name(constants[j], cur_ns_name);
                /* Mark function templates as immortal — they live in the
                 * constants array forever and may be shared across tasks.
                 * See docs/design/05_GARBAGE_COLLECTION.md for rationale. */
                object_make_immortal(constants[j]);
            }
        }

        Value task_val = task_new_from_code(code->bytecode, (int)code->code_size,
                                             constants, n_constants, global_scheduler);
        Task* task = task_get(task_val);
        scheduler_run_task_to_completion(global_scheduler, task);

        if (task->vm->error) {
            bool interrupted = vm_is_interrupt(task->vm->thrown_exception);
            snprintf(buf, sizeof(buf), "load: error in %s (form %zu): %s",
                     name, i + 1, task->vm->error_msg);
            object_release(task_val);
            /* Functions from this unit may already be stored in vars */
            core_retain_unit(code, constants);
            if (is_pointer(form)) object_release(form);
            reader_free(reader);
            if (is_pointer(last_result)) object_release(last_result);
            /* An interrupt passes through unchanged so it keeps skipping catch */
            if (interrupted) vm_rethrow(caller_vm, vm_interrupt_exception());
            else vm_throw_error(caller_vm, buf);
            return VALUE_NIL;
        }

        if (is_pointer(last_result)) object_release(last_result);
        last_result = task->result;
        if (is_pointer(last_result)) object_retain(last_result);

        object_release(task_val);

        core_retain_unit(code, constants);
        if (is_pointer(form)) object_release(form);
    }

    reader_free(reader);
    return last_result;
}

/* (interrupt! task) — interrupt a given task like request-interrupt! does the
 * foreground one (skips catch, runs finally); wakes it if blocked. false if
 * it already finished */
static Value native_interrupt_task(VM* vm, int argc, Value* argv) {
    if (argc != 1 || !is_task(argv[0])) {
        vm_error(vm, "interrupt!: requires a task");
        return VALUE_NIL;
    }
    Scheduler* sched = vm->scheduler ? vm->scheduler : global_scheduler;
    return scheduler_interrupt_task(sched, task_get(argv[0])) ? VALUE_TRUE : VALUE_FALSE;
}

/* (current-task) — the running task, or nil outside one */
static Value native_current_task(VM* vm, int argc, Value* argv) {
    (void)argv;
    if (argc != 0) {
        vm_error(vm, "current-task: takes no arguments");
        return VALUE_NIL;
    }
    Task* t = global_scheduler ? global_scheduler->current : NULL;
    if (!t) return VALUE_NIL;
    Value v = tag_pointer(t);
    object_retain(v);
    return v;
}

/* (request-interrupt!) — stop the foreground task, like Ctrl-C at the REPL */
static Value native_request_interrupt(VM* vm, int argc, Value* argv) {
    (void)argv;
    if (argc != 0) {
        vm_error(vm, "request-interrupt!: takes no arguments");
        return VALUE_NIL;
    }
    vm_request_interrupt();
    return VALUE_NIL;
}

/* Host-filesystem load; beer.core/load and load-file go through *fs* */
Value native_load(VM* caller_vm, int argc, Value* argv) {
    if (argc != 1 || !is_string(argv[0])) {
        vm_error(caller_vm, "load: requires exactly 1 string argument (filename)");
        return VALUE_NIL;
    }
    const char* filename = string_cstr(argv[0]);
    Value source = stream_slurp(filename);
    if (is_nil(source)) {
        char buf[512];
        snprintf(buf, sizeof(buf), "load: cannot open '%s': %s", filename, strerror(errno));
        vm_throw_error(caller_vm, buf);
        return VALUE_NIL;
    }
    Value result = core_load_source(caller_vm, string_cstr(source), filename);
    object_release(source);
    return result;
}

/* ns-publics: (ns-publics 'some-ns) => list of symbols defined in namespace */
Value native_ns_publics(VM* vm, int argc, Value* argv) {
    if (argc != 1) {
        vm_error(vm, "ns-publics: requires exactly 1 argument (a symbol)");
        return VALUE_NIL;
    }
    if (!(is_pointer(argv[0]) && object_type(argv[0]) == TYPE_SYMBOL)) {
        vm_error(vm, "ns-publics: argument must be a symbol");
        return VALUE_NIL;
    }
    const char* ns_name = symbol_name(argv[0]);
    Namespace* ns = namespace_registry_get(global_namespace_registry, ns_name);
    if (!ns) {
        char buf[256];
        snprintf(buf, sizeof(buf), "ns-publics: namespace '%s' not found", ns_name);
        vm_error(vm, buf);
        return VALUE_NIL;
    }
    Value keys_vec = hashmap_keys(ns->vars);
    Value result = vector_to_list(keys_vec);
    object_release(keys_vec);
    return result;
}

static int cmp_cstr(const void* a, const void* b) {
    return strcmp(*(const char* const*)a, *(const char* const*)b);
}

/* (all-ns) => sorted list of the names (symbols) of all namespaces */
static Value native_all_ns(VM* vm, int argc, Value* argv) {
    (void)argv;
    if (argc != 0) {
        vm_error(vm, "all-ns: takes no arguments");
        return VALUE_NIL;
    }
    Value names = hashmap_keys(global_namespace_registry->namespaces);
    size_t n = vector_length(names);
    const char** strs = xmalloc((n ? n : 1) * sizeof(char*));
    for (size_t i = 0; i < n; i++) strs[i] = string_cstr(vector_get(names, i));
    qsort(strs, n, sizeof(char*), cmp_cstr);
    Value result = VALUE_NIL;
    for (size_t i = n; i > 0; i--) {
        Value next = cons(symbol_intern(strs[i - 1]), result);
        if (is_pointer(result)) object_release(result);
        result = next;
    }
    free(strs);
    object_release(names);
    return result;
}

/* (find-ns 'foo) => 'foo if that namespace exists, else nil */
static Value native_find_ns(VM* vm, int argc, Value* argv) {
    if (argc != 1 || !is_pointer(argv[0]) || object_type(argv[0]) != TYPE_SYMBOL) {
        vm_error(vm, "find-ns: requires a symbol");
        return VALUE_NIL;
    }
    if (!namespace_registry_get(global_namespace_registry, symbol_str(argv[0])))
        return VALUE_NIL;
    return argv[0];
}

/* =================================================================
 * Core Macros Registration (load lib/core.beer)
 * ================================================================= */

void core_register_macros(void) {
    /* Build candidate paths for core.beer */
    /* Each BEERPATH entry in order (a CLI install appends its bundled lib) */
    enum { MAX_ENV_PATHS = 16 };
    char env_paths[MAX_ENV_PATHS][1024];
    const char* paths[MAX_ENV_PATHS + 3];
    int n = 0;
    const char* beerpath = getenv("BEERPATH");
    const char* beer_lib = getenv("BEER_LIB_PATH");
    if (beerpath) {
        char tmp[4096];
        snprintf(tmp, sizeof(tmp), "%s", beerpath);
        char* save = NULL;
        for (char* tok = strtok_r(tmp, ":", &save); tok && n < MAX_ENV_PATHS;
             tok = strtok_r(NULL, ":", &save)) {
            snprintf(env_paths[n], sizeof(env_paths[n]), "%s/core.beer", tok);
            paths[n] = env_paths[n];
            n++;
        }
    } else if (beer_lib) {
        snprintf(env_paths[0], sizeof(env_paths[0]), "%s/core.beer", beer_lib);
        paths[n++] = env_paths[0];
    }
    paths[n++] = "lib/core.beer";       /* running from project root */
    paths[n++] = "../lib/core.beer";    /* running from bin/ */
    paths[n] = NULL;

    for (int i = 0; paths[i]; i++) {
        FILE* f = fopen(paths[i], "r");
        if (f) {
            fclose(f);

            /* Temporarily switch to beer.core so defs go there */
            Namespace* saved_ns = namespace_registry_current(global_namespace_registry);
            Namespace* core_ns = namespace_registry_get_core(global_namespace_registry);
            namespace_registry_set_current(global_namespace_registry, core_ns);

            /* Use the load machinery directly */
            Value path_str = string_from_cstr(paths[i]);
            Value argv[1] = { path_str };
            VM* vm = vm_new(16);  /* dummy VM for error reporting */
            native_load(vm, 1, argv);
            if (vm->error) {
                fprintf(stderr, "WARNING: Failed to load core macros: %s\n", vm->error_msg);
            }
            vm_free(vm);
            object_release(path_str);

            /* Restore original namespace */
            namespace_registry_set_current(global_namespace_registry, saved_ns);
            return;
        }
    }

    /* Not found - not fatal, just no core macros */
    fprintf(stderr, "NOTE: lib/core.beer not found, core macros not loaded\n");
}
