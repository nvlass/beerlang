/* Beerlang REPL - Main entry point
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <ctype.h>
#include <sys/stat.h>
#include <sys/select.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <limits.h>
#include <stdint.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#include "beerlang.h"
#include "memory.h"
#include "symbol.h"
#include "namespace.h"
#include "reader.h"
#include "compiler.h"
#include "vm.h"
#include "value.h"
#include "function.h"
#include "hashmap.h"
#include "vector.h"
#include "bstring.h"
#include "scheduler.h"
#include "core.h"
#include "log.h"
#include "task.h"

#define INPUT_BUFFER_SIZE   4096
#define ACCUM_BUFFER_SIZE  65536   /* max accumulated multi-line input */

/* ----------------------------------------------------------------
 * is_form_complete — check whether SRC contains at least one
 * syntactically complete top-level form (balanced delimiters).
 * Accounts for strings and ; line comments.  Returns true when
 * depth == 0 and there is at least one non-whitespace character.
 * ---------------------------------------------------------------- */
static bool is_form_complete(const char* src) {
    int depth = 0;
    bool in_string = false;
    bool has_content = false;

    for (const char* p = src; *p; p++) {
        if (in_string) {
            if (*p == '\\' && *(p + 1)) {
                p++;   /* skip escape */
            } else if (*p == '"') {
                in_string = false;
            }
        } else {
            switch (*p) {
            case '"':
                in_string = true;
                has_content = true;
                break;
            case ';':                      /* line comment — skip to newline */
                while (*p && *p != '\n') p++;
                if (*p) p--;
                break;
            case '(':  case '[':  case '{':
                depth++;
                has_content = true;
                break;
            case ')':  case ']':  case '}':
                depth--;
                break;
            default:
                if (!isspace((unsigned char)*p))
                    has_content = true;
                break;
            }
        }
    }
    return has_content && (depth <= 0);
}

/* ================================================================
 * Shutdown helper
 * ================================================================ */

static void shutdown_systems(void) {
    namespace_shutdown();
    symbol_shutdown();
    memory_shutdown();
}

#ifdef BEER_TRACK_ALLOCS
static bool dump_leaks_flag = false;
static void maybe_dump_leaks(void) {
    if (dump_leaks_flag) memory_dump_objects();
}
#endif

/* ================================================================
 * Eval helper — compile and run a source string in the current ns
 * Returns 0 on success, 1 on error.
 * ================================================================ */

/* Kept-alive compiled units so function pointers stay valid */
/* Every compiled unit stays alive until exit: functions point into it */
static CompiledCode** compiled_units = NULL;
static Value** constant_arrays = NULL;
static int n_compiled_units = 0;
static int cap_compiled_units = 0;

static void keep_unit(CompiledCode* code, Value* constants) {
    if (n_compiled_units == cap_compiled_units) {
        cap_compiled_units = cap_compiled_units ? cap_compiled_units * 2 : 64;
        compiled_units = xrealloc(compiled_units, sizeof(*compiled_units) * (size_t)cap_compiled_units);
        constant_arrays = xrealloc(constant_arrays, sizeof(*constant_arrays) * (size_t)cap_compiled_units);
    }
    compiled_units[n_compiled_units] = code;
    constant_arrays[n_compiled_units] = constants;
    n_compiled_units++;
}

/* Evaluate a single form string. Returns 0 on success, 1 on error. */
static int eval_form(const char* source, const char* filename) {
    Reader* reader = reader_new(source, filename);
    Value form = reader_read(reader);

    if (reader_has_error(reader)) {
        fprintf(stderr, "Read error: %s\n", reader_error_msg(reader));
        reader_free(reader);
        return 1;
    }
    reader_free(reader);

    Compiler* compiler = compiler_new(filename);
    CompiledCode* code = compile(compiler, form);

    if (compiler_has_error(compiler)) {
        fprintf(stderr, "Compile error: %s\n", compiler_error_msg(compiler));
        compiled_code_free(code);
        compiler_free(compiler);
        object_release(form);
        return 1;
    }
    compiler_free(compiler);
    object_release(form);

    int n_constants = (int)vector_length(code->constants);
    Value* constants = xmalloc(n_constants * sizeof(Value));
    for (int i = 0; i < n_constants; i++) {
        constants[i] = vector_get(code->constants, i);
    }
    for (int i = 0; i < n_constants; i++) {
        if (is_function(constants[i])) {
            function_set_code(constants[i],
                              code->bytecode, (int)code->code_size,
                              constants, n_constants);
            object_make_immortal(constants[i]);
            /* Home namespace, for resolving the function's free symbols */
            {
                Namespace* cur = namespace_registry_current(global_namespace_registry);
                if (cur) function_set_ns_name(constants[i], cur->name);
            }
        }
    }

    Value task_val = task_new_from_code(code->bytecode, (int)code->code_size,
                                         constants, n_constants, global_scheduler);
    Task* task = task_get(task_val);
    scheduler_run_task_to_completion(global_scheduler, task);

    if (global_scheduler) {
        scheduler_run_until_done(global_scheduler);
    }

    int had_error = task->vm->error ? 1 : 0;
    if (task->vm->error) {
        fprintf(stderr, "Error: %s\n", task->vm->error_msg);
    }

    object_release(task_val);

    keep_unit(code, constants);

    return had_error;
}

/* ================================================================
 * -e expression evaluation
 * ================================================================ */

/* Evaluate and print each expression from -e arguments, in order.
 * Uses the same pattern as the REPL: scheduler_run_task_to_completion
 * per form, then scheduler_run_until_done at the end. */
static int cmd_eval_exprs(const char** exprs, int n) {
    int result = 0;
    for (int ei = 0; ei < n; ei++) {
        Reader* reader = reader_new(exprs[ei], "-e");
        Value all_forms = reader_read_all(reader);
        if (reader_has_error(reader)) {
            fprintf(stderr, "beer -e: read error: %s\n", reader_error_msg(reader));
            reader_free(reader);
            object_release(all_forms);
            result = 1;
            break;
        }
        reader_free(reader);

        size_t n_forms = vector_length(all_forms);
        for (size_t fi = 0; fi < n_forms; fi++) {
            Value form = vector_get(all_forms, fi);
            Compiler* compiler = compiler_new("-e");
            CompiledCode* code = compile(compiler, form);
            if (compiler_has_error(compiler)) {
                fprintf(stderr, "beer -e: compile error: %s\n", compiler_error_msg(compiler));
                compiled_code_free(code);
                compiler_free(compiler);
                result = 1;
                break;
            }
            int n_constants = (int)vector_length(code->constants);
            Value* constants = xmalloc(n_constants * sizeof(Value));
            for (int i = 0; i < n_constants; i++) constants[i] = vector_get(code->constants, i);
            for (int i = 0; i < n_constants; i++) {
                if (is_function(constants[i])) {
                    function_set_code(constants[i], code->bytecode, (int)code->code_size,
                                      constants, n_constants);
                    object_make_immortal(constants[i]);
                    /* Home namespace, for resolving the function's free symbols */
                    {
                        Namespace* cur = namespace_registry_current(global_namespace_registry);
                        if (cur) function_set_ns_name(constants[i], cur->name);
                    }
                }
            }
            Value task_val = task_new_from_code(code->bytecode, (int)code->code_size,
                                                constants, n_constants, global_scheduler);
            Task* task = task_get(task_val);
            scheduler_run_task_to_completion(global_scheduler, task);
            if (task->vm->error) {
                fprintf(stderr, "beer -e: %s\n", task->vm->error_msg);
                result = 1;
            } else if (!vm_stack_empty(task->vm)) {
                Value res = task->vm->stack[task->vm->stack_pointer - 1];
                if (is_pointer(res)) object_retain(res);
                vm_pop(task->vm);
                value_print_readable(res);
                printf("\n");
                if (is_pointer(res)) object_release(res);
            }
            object_release(task_val);
            keep_unit(code, constants);
            compiler_free(compiler);
            if (result) break;
        }
        object_release(all_forms);
        if (result) break;
    }
    if (global_scheduler) scheduler_run_until_done(global_scheduler);
    return result;
}

/* ================================================================
 * beer.edn reading — used only for REPL startup path setup.
 * Subcommand implementations live in lib/tools/beer/tools.beer.
 * ================================================================ */

typedef struct {
    char paths[16][256];
    int n_paths;
} ProjectPaths;

static bool read_project_paths(ProjectPaths* out) {
    memset(out, 0, sizeof(ProjectPaths));

    FILE* f = fopen("beer.edn", "r");
    if (!f) return false;

    fseek(f, 0, SEEK_END);
    long fsize = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* source = malloc(fsize + 1);
    if (!source) { fclose(f); return false; }
    fread(source, 1, fsize, f);
    source[fsize] = '\0';
    fclose(f);

    Reader* reader = reader_new(source, "beer.edn");
    Value form = reader_read(reader);
    bool ok = !reader_has_error(reader);
    reader_free(reader);
    free(source);

    if (!ok || !is_pointer(form) || object_type(form) != TYPE_HASHMAP) {
        if (ok) object_release(form);
        return false;
    }

    Value k_paths = keyword_intern("paths");
    Value v_paths = hashmap_get(form, k_paths);
    if (is_pointer(v_paths) && object_type(v_paths) == TYPE_VECTOR) {
        size_t n = vector_length(v_paths);
        if (n > 16) n = 16;
        for (size_t i = 0; i < n; i++) {
            Value p = vector_get(v_paths, i);
            if (is_string(p)) {
                snprintf(out->paths[out->n_paths], 256, "%s", string_cstr(p));
                out->n_paths++;
            }
        }
    }

    object_release(form);
    return true;
}

static void prepend_load_paths(ProjectPaths* pp) {
    Namespace* core_ns = namespace_registry_get_core(global_namespace_registry);
    if (!core_ns) return;

    Value lp_sym = symbol_intern("*load-path*");
    Var* lp_var = namespace_lookup(core_ns, lp_sym);
    if (!lp_var) return;

    Value old_lp = var_get_value(lp_var);
    Value new_lp = vector_create(pp->n_paths + (int)vector_length(old_lp));

    for (int i = 0; i < pp->n_paths; i++) {
        char buf[512];
        size_t len = strlen(pp->paths[i]);
        snprintf(buf, sizeof(buf), "%s%s", pp->paths[i],
                 (len > 0 && pp->paths[i][len-1] == '/') ? "" : "/");
        Value s = string_from_cstr(buf);
        vector_push(new_lp, s);
        object_release(s);
    }
    size_t n = vector_length(old_lp);
    for (size_t i = 0; i < n; i++) vector_push(new_lp, vector_get(old_lp, i));

    var_set_value(lp_var, new_lp);
    object_release(new_lp);
}

/* ================================================================
 * Subcommands — all delegate to beer.tools (lib/tools/beer/tools.beer)
 * ================================================================ */

static int cmd_new(const char* dir) {
    char expr[1024];
    snprintf(expr, sizeof(expr),
             "(do (require 'beer.tools) (beer.tools/new-project \"%s\"))", dir);
    return eval_form(expr, "<beer new>");
}

static int cmd_run(const char* tar_path) {
    if (!tar_path) {
        return eval_form("(do (require 'beer.tools) (beer.tools/run))", "<beer run>");
    }
    Value path = string_from_cstr(tar_path);
    char* quoted = NULL;
    size_t cap = 0;
    size_t len = value_sprint_readable(path, &quoted, &cap, 0);
    object_release(path);
    char* expr = xmalloc(len + 64);
    snprintf(expr, len + 64, "(do (require 'beer.tools) (beer.tools/run %s))", quoted);
    int result = eval_form(expr, "<beer run>");
    free(expr);
    free(quoted);
    return result;
}

static int cmd_build(void) {
    return eval_form("(do (require 'beer.tools) (beer.tools/build))", "<beer build>");
}

static int cmd_ubertar(void) {
    return eval_form("(do (require 'beer.tools) (beer.tools/ubertar))", "<beer ubertar>");
}

/* ================================================================
 * Subcommand: beer compile / beer check
 * ================================================================ */

static int cmd_compile(const char* path) {
    /* Default to current directory if no path given */
    const char* target = (path && path[0]) ? path : ".";
    char expr[2048];
    snprintf(expr, sizeof(expr),
             "(do (require 'beer.build)"
             "    (let [res (beer.build/compile-stale! \"%s\")]"
             "      (println (str \"Compiled: \" (:compiled res) \" file(s)\"))"
             "      (doseq [err (:errors res)]"
             "        (println (str \"ERROR: \" (:file err) \": \" (:error err))))"
             "      (if (empty? (:errors res)) 0 1)))",
             target);
    return eval_form(expr, "<beer compile>");
}

static int cmd_check(const char* path) {
    const char* target = (path && path[0]) ? path : ".";
    char expr[2048];
    snprintf(expr, sizeof(expr),
             "(do (require 'beer.build)"
             "    (beer.build/check-report \"%s\"))",
             target);
    return eval_form(expr, "<beer check>");
}


/* ================================================================
 * REPL mode
 * ================================================================ */

/* Ctrl-C interrupts the running form. A second one before the first is
 * delivered means the task is stuck in a blocking native: exit. */
static void repl_sigint(int sig) {
    (void)sig;
    if (vm_interrupt_requested) _exit(130);
    vm_request_interrupt();
}

static int run_repl(void) {
    char input[INPUT_BUFFER_SIZE];
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = repl_sigint;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);  /* no SA_RESTART: wake the reactor wait */
    /* Unbuffered, so stdio never holds lines the fd-readiness wait below
     * can't see (pasted input), nor input meant for *in* */
    setvbuf(stdin, NULL, _IONBF, 0);
    char accum[ACCUM_BUFFER_SIZE];
    size_t accum_len = 0;
    accum[0] = '\0';

    printf("Beerlang v%d.%d.%d\n",
           BEERLANG_VERSION_MAJOR,
           BEERLANG_VERSION_MINOR,
           BEERLANG_VERSION_PATCH);
    printf("Type (exit) to quit\n\n");

    int line_number = 1;

    /* kqueue never reports a regular file at EOF as readable, so `beerlang
     * < file` would wait forever there; a file is always readable anyway */
    struct stat stdin_st;
    bool stdin_is_file = fstat(STDIN_FILENO, &stdin_st) == 0 && S_ISREG(stdin_st.st_mode);

    while (true) {
        Namespace* cur_ns = namespace_registry_current(global_namespace_registry);
        if (accum_len == 0) {
            printf("%s:%d> ", cur_ns ? cur_ns->name : "beerlang", line_number);
        } else {
            printf("...   ");
        }
        fflush(stdout);

        /* Background tasks (accept-loops, connection readers, actors) keep
         * running while we wait for input */
        if (global_scheduler) {
            if (stdin_is_file) {
                /* A batch, not until idle: a task that never blocks is
                 * always ready */
                for (int i = 0; i < IO_CHECK_EVERY && scheduler_has_ready(global_scheduler); i++)
                    scheduler_run_one_tick(global_scheduler);
            } else {
                scheduler_run_until_readable(global_scheduler, STDIN_FILENO);
            }
        }
        bool got_line = !vm_interrupt_requested && fgets(input, INPUT_BUFFER_SIZE, stdin);
        if (!got_line && (vm_interrupt_requested || (ferror(stdin) && errno == EINTR))) {
            /* Ctrl-C at the prompt: drop the partial form */
            vm_interrupt_requested = 0;
            clearerr(stdin);
            accum_len = 0;
            accum[0] = '\0';
            printf("\n");
            continue;
        }
        if (!got_line) {
            printf("\n");
            goto repl_exit;
        }

        /* When not mid-form, check for exit commands and skip blank lines */
        if (accum_len == 0) {
            char trimmed[INPUT_BUFFER_SIZE];
            strncpy(trimmed, input, INPUT_BUFFER_SIZE - 1);
            trimmed[INPUT_BUFFER_SIZE - 1] = '\0';
            size_t tlen = strlen(trimmed);
            while (tlen > 0 && (trimmed[tlen-1] == '\n' || trimmed[tlen-1] == '\r'
                                 || trimmed[tlen-1] == ' ' || trimmed[tlen-1] == '\t'))
                trimmed[--tlen] = '\0';
            if (strcmp(trimmed, "(exit)") == 0 || strcmp(trimmed, "exit") == 0) break;
            if (tlen == 0) continue;
        }

        /* Append this line to the accumulation buffer (keep the newline so the
         * reader sees correct line structure and is_form_complete works). */
        size_t input_len = strlen(input);
        if (accum_len + input_len >= ACCUM_BUFFER_SIZE) {
            printf("Error: input too long (max %d bytes)\n", ACCUM_BUFFER_SIZE);
            accum_len = 0;
            accum[0] = '\0';
            continue;
        }
        memcpy(accum + accum_len, input, input_len);
        accum_len += input_len;
        accum[accum_len] = '\0';

        /* Wait until we have a syntactically complete top-level form */
        if (!is_form_complete(accum)) {
            continue;
        }

        /* Process the accumulated complete form(s) */
        Reader* reader = reader_new(accum, "<repl>");
        Value all_forms = reader_read_all(reader);

        if (reader_has_error(reader)) {
            printf("Read error: %s\n", reader_error_msg(reader));
            reader_free(reader);
            object_release(all_forms);
            accum_len = 0;
            accum[0] = '\0';
            line_number++;
            continue;
        }
        reader_free(reader);

        size_t n_forms = vector_length(all_forms);
        for (size_t fi = 0; fi < n_forms; fi++) {
            Value form = vector_get(all_forms, fi);

            Compiler* compiler = compiler_new("<repl>");
            CompiledCode* code = compile(compiler, form);

            if (compiler_has_error(compiler)) {
                printf("Compile error: %s\n", compiler_error_msg(compiler));
                compiled_code_free(code);
                compiler_free(compiler);
                continue;
            }

            int n_constants = (int)vector_length(code->constants);
            Value* constants = xmalloc(n_constants * sizeof(Value));
            for (int i = 0; i < n_constants; i++) {
                constants[i] = vector_get(code->constants, i);
            }
            for (int i = 0; i < n_constants; i++) {
                if (is_function(constants[i])) {
                    function_set_code(constants[i],
                                      code->bytecode, (int)code->code_size,
                                      constants, n_constants);
                    object_make_immortal(constants[i]);
                    /* Home namespace, for resolving the function's free symbols */
                    {
                        Namespace* cur = namespace_registry_current(global_namespace_registry);
                        if (cur) function_set_ns_name(constants[i], cur->name);
                    }
                }
            }

            Value task_val = task_new_from_code(code->bytecode, (int)code->code_size,
                                                 constants, n_constants, global_scheduler);
            Task* repl_task = task_get(task_val);
            vm_interrupt_requested = 0;
            scheduler_run_task_to_completion(global_scheduler, repl_task);
            /* Do NOT call scheduler_run_until_done here — background tasks (server loops,
             * actors, etc.) should persist across REPL prompts and get CPU time during
             * scheduler_run_task_to_completion of the next evaluated form. */

            if (repl_task->vm->error) {
                printf("Runtime error: %s\n", repl_task->vm->error_msg);
            } else {
                if (!vm_stack_empty(repl_task->vm)) {
                    Value result = repl_task->vm->stack[repl_task->vm->stack_pointer - 1];
                    if (is_pointer(result)) object_retain(result);
                    vm_pop(repl_task->vm);
                    value_print_readable(result);
                    printf("\n");
                    if (is_pointer(result)) object_release(result);
                }
            }

            object_release(task_val);

            keep_unit(code, constants);

            compiler_free(compiler);
        }

        object_release(all_forms);

        /* Reset accumulator and advance prompt counter */
        accum_len = 0;
        accum[0] = '\0';
        line_number++;
    }
    repl_exit:;
    return 0;
}

/* ================================================================
 * Main
 * ================================================================ */

static void print_usage(void) {
    printf("Usage: beer [command] [options]\n\n");
    printf("Commands:\n");
    printf("  new <name>     Create a new project\n");
    printf("  run [app.tar]  Run the project's (or a package's) -main function\n");
    printf("  build          Build project into a .tar archive\n");
    printf("  ubertar        Build standalone .tar with dependencies\n");
    printf("  compile [dir]  Compile stale .beer files to .beerc\n");
    printf("  check   [dir]  Report stale / missing .beerc files\n");
    printf("  repl           Start a REPL (default)\n");
    printf("  <file.beer>    Run a script file\n");
    printf("\nOptions:\n");
    printf("  -e <expr>      Evaluate expression and print result (repeatable)\n");
    printf("  --trace        Enable opcode tracing\n");
    printf("  --help, -h     Show this help\n");
    printf("  --version, -v  Show the version and built-in features\n");
}

/* The bundled library dir, found next to the executable so an install can
 * be moved: <exe>/../share/beerlang/lib (installed) or <exe>/../lib (bin/
 * in the source tree). It goes after any BEERPATH entries. */
static void add_bundled_lib_to_beerpath(const char* argv0) {
    char exe[PATH_MAX];
    char real[PATH_MAX];
    bool found = false;
#if defined(__APPLE__)
    uint32_t size = sizeof(exe);
    found = _NSGetExecutablePath(exe, &size) == 0;
#elif defined(__linux__)
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n > 0) { exe[n] = '\0'; found = true; }
#endif
    if (!found) {
        if (!strchr(argv0, '/')) return;
        snprintf(exe, sizeof(exe), "%s", argv0);
    }
    if (!realpath(exe, real)) return;
    char* slash = strrchr(real, '/');
    if (!slash) return;
    *slash = '\0';

    static const char* candidates[] = { "../share/beerlang/lib", "../lib", NULL };
    char lib[PATH_MAX];
    char probe[PATH_MAX + 16];
    bool have_lib = false;
    for (int i = 0; candidates[i] && !have_lib; i++) {
        char joined[PATH_MAX + 32];
        snprintf(joined, sizeof(joined), "%s/%s", real, candidates[i]);
        if (!realpath(joined, lib)) continue;
        snprintf(probe, sizeof(probe), "%s/core.beer", lib);
        have_lib = access(probe, R_OK) == 0;
    }
    if (!have_lib) return;

    const char* old = getenv("BEERPATH");
    if (!old || old[0] == '\0') {
        const char* legacy = getenv("BEER_LIB_PATH");
        if (legacy) return;
        setenv("BEERPATH", lib, 1);
        return;
    }
    /* Already listed (e.g. BEERPATH=lib from the source tree)? */
    char copy[4096];
    snprintf(copy, sizeof(copy), "%s", old);
    char* save = NULL;
    for (char* tok = strtok_r(copy, ":", &save); tok; tok = strtok_r(NULL, ":", &save)) {
        char tok_real[PATH_MAX];
        if (realpath(tok, tok_real) && strcmp(tok_real, lib) == 0) return;
    }
    char joined[4096 + PATH_MAX + 2];
    snprintf(joined, sizeof(joined), "%s:%s", old, lib);
    setenv("BEERPATH", joined, 1);
}

/* "beerlang 0.1.0 (darwin arm64; cffi net shell crypto aot)" */
static void print_version(void) {
#if defined(__APPLE__)
    const char* os = "darwin";
#elif defined(__linux__)
    const char* os = "linux";
#else
    const char* os = "unknown";
#endif
#if defined(__aarch64__) || defined(__arm64__)
    const char* arch = "arm64";
#elif defined(__x86_64__)
    const char* arch = "x86_64";
#elif defined(__riscv) && __riscv_xlen == 64
    const char* arch = "riscv64";
#else
    const char* arch = "unknown";
#endif
    printf("beerlang %d.%d.%d (%s %s;", BEERLANG_VERSION_MAJOR,
           BEERLANG_VERSION_MINOR, BEERLANG_VERSION_PATCH, os, arch);
#if defined(__linux__) && !defined(__GLIBC__)
    printf(" musl;");
#endif
#ifdef BEER_CFFI
    printf(" cffi");
#endif
#ifndef BEER_NO_NET
    printf(" net");
#endif
#ifndef BEER_NO_SHELL
    printf(" shell");
#endif
#ifndef BEER_NO_CRYPTO
    printf(" crypto");
#endif
#ifndef BEER_NO_AOT
    printf(" aot");
#endif
#ifdef DEBUG
    printf(" debug");
#endif
    printf(")\n");
}

int main(int argc, char** argv) {
    add_bundled_lib_to_beerpath(argv[0]);
    bool trace = false;
    const char* subcommand = NULL;
    const char* subcmd_arg = NULL;
    const char* script_file = NULL;
    /* -e expressions: up to 64 */
    const char* eval_exprs[64];
    int n_eval_exprs = 0;

#ifdef BEER_TRACK_ALLOCS
    dump_leaks_flag = false;
#endif

    /* Parse flags and find subcommand */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--trace") == 0) {
            trace = true;
#ifdef BEER_TRACK_ALLOCS
        } else if (strcmp(argv[i], "--dump-leaks") == 0) {
            dump_leaks_flag = true;
#endif
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage();
            return 0;
        } else if (strcmp(argv[i], "--version") == 0 || strcmp(argv[i], "-v") == 0) {
            print_version();
            return 0;
        } else if (strcmp(argv[i], "-e") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "beer: -e requires an expression argument\n");
                return 1;
            }
            if (n_eval_exprs < 64) {
                eval_exprs[n_eval_exprs++] = argv[++i];
            }
        } else if (argv[i][0] != '-' && !subcommand) {
            subcommand = argv[i];
            /* Grab next arg if available (for 'new <name>') */
            if (i + 1 < argc && argv[i+1][0] != '-') {
                subcmd_arg = argv[i + 1];
            }
        }
    }

    /* Check if subcommand is actually a .beer file */
    if (subcommand) {
        size_t slen = strlen(subcommand);
        if (slen > 5 && strcmp(subcommand + slen - 5, ".beer") == 0) {
            script_file = subcommand;
            subcommand = NULL;
        }
    }

    if (subcommand && strcmp(subcommand, "new") == 0 && !subcmd_arg) {
        fprintf(stderr, "Usage: beer new <project-name>\n");
        return 1;
    }

    /* Initialize systems */
    log_init();
    if (trace) {
        log_set_level(ULOG_LEVEL_TRACE);
#if !defined(DEBUG) && !defined(VM_TRACE)
        fprintf(stderr, "note: per-opcode tracing is only built into debug builds (make debug)\n");
#endif
    }
    memory_init();
    symbol_init();
    namespace_init();

    int result = 0;

    if (n_eval_exprs > 0) {
        result = cmd_eval_exprs(eval_exprs, n_eval_exprs);
    } else if (script_file) {
        /* Script mode */
        Value path_str = string_from_cstr(script_file);
        Value load_argv[1] = { path_str };
        VM* vm = vm_new(256);
        vm->scheduler = global_scheduler;
        native_load(vm, 1, load_argv);
        result = vm->error ? 1 : 0;
        if (vm->error) {
            fprintf(stderr, "Error: %s\n", vm->error_msg);
        }
        if (global_scheduler) {
            scheduler_run_until_done(global_scheduler);
        }
        vm_free(vm);
        object_release(path_str);
    } else if (subcommand) {
        if (strcmp(subcommand, "new") == 0) {
            result = cmd_new(subcmd_arg);
        } else if (strcmp(subcommand, "run") == 0) {
            result = cmd_run(subcmd_arg);
        } else if (strcmp(subcommand, "build") == 0) {
            result = cmd_build();
        } else if (strcmp(subcommand, "ubertar") == 0) {
            result = cmd_ubertar();
        } else if (strcmp(subcommand, "compile") == 0) {
            result = cmd_compile(subcmd_arg);
        } else if (strcmp(subcommand, "check") == 0) {
            result = cmd_check(subcmd_arg);
        } else if (strcmp(subcommand, "repl") == 0) {
            /* Project REPL — load paths from beer.edn if present */
            ProjectPaths config;
            if (read_project_paths(&config)) {
                prepend_load_paths(&config);
            }
            result = run_repl();
        } else {
            fprintf(stderr, "Unknown command: %s\n", subcommand);
            print_usage();
            result = 1;
        }
    } else {
        /* Default: REPL, optionally with project paths */
        ProjectPaths config;
        if (read_project_paths(&config)) {
            prepend_load_paths(&config);
        }
        result = run_repl();
    }

    /* Cleanup */
    for (int i = 0; i < n_compiled_units; i++) {
        compiled_code_free(compiled_units[i]);
        free(constant_arrays[i]);
    }
    free(compiled_units);
    free(constant_arrays);

#ifdef BEER_TRACK_ALLOCS
    maybe_dump_leaks();
#endif
    shutdown_systems();

    if (n_eval_exprs == 0 && !script_file && !subcommand) {
        printf("Goodbye!\n");
    } else if (subcommand && strcmp(subcommand, "repl") == 0) {
        printf("Goodbye!\n");
    }

    return result;
}
