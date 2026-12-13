/* Stream implementation - Buffered I/O over file descriptors */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include "stream.h"
#include "memory.h"
#include "bstring.h"
#include "symbol.h"
#include "namespace.h"

/* Destructor: flush, close fd if owned, free buffers */
static void stream_destructor(struct Object* obj) {
    Stream* s = (Stream*)obj;
    if (!s->closed) {
        /* Flush write buffer */
        if (s->write_buf && s->write_len > 0 && s->writable && s->kind != STREAM_STRING) {
            size_t written = 0;
            while (written < s->write_len) {
                ssize_t n = write(s->fd, s->write_buf + written, s->write_len - written);
                if (n <= 0) break;
                written += (size_t)n;
            }
        }
        if (s->owns_fd && s->fd >= 0) {
            close(s->fd);
        }
        s->closed = true;
    }
    free(s->read_buf);
    free(s->write_buf);
}

void stream_init(void) {
    object_register_destructor(TYPE_STREAM, stream_destructor);
    /* A write to a socket whose peer hung up must fail with EPIPE, not
     * kill the process */
    signal(SIGPIPE, SIG_IGN);
}

Value stream_from_fd(int fd, bool readable, bool writable, bool owns_fd, StreamKind kind) {
    Stream* s = (Stream*)object_alloc(TYPE_STREAM, sizeof(Stream));
    Value v = tag_pointer(s);
    s->kind = kind;
    s->fd = fd;
    s->readable = readable;
    s->writable = writable;
    s->closed = false;
    s->owns_fd = owns_fd;
    s->nonblocking = false;
    s->read_buf = readable ? xmalloc(STREAM_BUF_SIZE) : NULL;
    s->read_pos = 0;
    s->read_len = 0;
    s->read_cap = readable ? STREAM_BUF_SIZE : 0;
    s->read_timeout_ms = 0;
    s->write_buf = writable ? xmalloc(STREAM_BUF_SIZE) : NULL;
    s->write_len = 0;
    s->write_flush_pos = 0;
    s->write_cap = writable ? STREAM_BUF_SIZE : 0;
    s->line_buffered = (kind == STREAM_STDOUT || kind == STREAM_STDERR);
    return v;
}

Value stream_string_new(void) {
    return stream_from_fd(-1, false, true, false, STREAM_STRING);
}

Value stream_string_contents(Value stream) {
    Stream* s = (Stream*)untag_pointer(stream);
    return string_from_buffer((const char*)s->write_buf, s->write_len);
}

Value stream_open(const char* path, const char* mode) {
    int flags = 0;
    bool readable = false, writable = false;

    if (strcmp(mode, "r") == 0) {
        flags = O_RDONLY;
        readable = true;
    } else if (strcmp(mode, "w") == 0) {
        flags = O_WRONLY | O_CREAT | O_TRUNC;
        writable = true;
    } else if (strcmp(mode, "a") == 0) {
        flags = O_WRONLY | O_CREAT | O_APPEND;
        writable = true;
    } else {
        return VALUE_NIL;
    }

    int fd = open(path, flags, 0644);
    if (fd < 0) return VALUE_NIL;

    /* Set non-blocking for file fds (scheduler can retry on EAGAIN) */
    int fl = fcntl(fd, F_GETFL);
    if (fl >= 0) {
        fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    }

    Value v = stream_from_fd(fd, readable, writable, true, STREAM_FILE);
    Stream* s = (Stream*)untag_pointer(v);
    s->nonblocking = true;
    return v;
}

int stream_close(Value stream) {
    Stream* s = (Stream*)untag_pointer(stream);
    if (s->closed) return 0;

    /* Flush write buffer */
    if (s->write_buf && s->write_len > 0) {
        stream_flush(stream);
    }

    int ret = 0;
    if (s->owns_fd && s->fd >= 0) {
        ret = close(s->fd);
    }
    s->closed = true;
    return ret;
}

/* Put n bytes back in front of the unread input */
static void stream_unread(Stream* s, const char* data, size_t n) {
    size_t unread = s->read_len - s->read_pos;
    if (n + unread > s->read_cap) {
        size_t cap = s->read_cap;
        while (n + unread > cap) cap *= 2;
        uint8_t* nb = xmalloc(cap);
        memcpy(nb + n, s->read_buf + s->read_pos, unread);
        free(s->read_buf);
        s->read_buf = nb;
        s->read_cap = cap;
    } else {
        memmove(s->read_buf + n, s->read_buf + s->read_pos, unread);
    }
    memcpy(s->read_buf, data, n);
    s->read_pos = 0;
    s->read_len = n + unread;
}

/* Bytes at the end of buf[0..len) that start an incomplete UTF-8 sequence */
static size_t utf8_incomplete_tail(const char* buf, size_t len) {
    for (size_t k = 1; k <= 3 && k <= len; k++) {
        unsigned char c = (unsigned char)buf[len - k];
        if ((c & 0xC0) == 0x80) continue;           /* continuation byte */
        size_t need = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        return need > k ? k : 0;
    }
    return 0;
}

/* Refill read buffer from fd.
 * Returns bytes read, 0 on EOF, -1 on error, STREAM_WOULDBLOCK on EAGAIN. */
static ssize_t stream_refill(Stream* s) {
    s->read_pos = 0;
    ssize_t n = read(s->fd, s->read_buf, s->read_cap);
    if (n < 0) {
        s->read_len = 0;
        if (s->nonblocking && (errno == EAGAIN || errno == EWOULDBLOCK))
            return STREAM_WOULDBLOCK;
        return -1;
    }
    s->read_len = (size_t)n;
    return n;
}

Value stream_read_line(Value stream) {
    Stream* s = (Stream*)untag_pointer(stream);
    if (s->closed || !s->readable) return VALUE_NIL;

    /* Accumulate into a growable buffer */
    size_t cap = 128;
    char* buf = xmalloc(cap);
    size_t len = 0;

    for (;;) {
        /* If buffer exhausted, refill */
        if (s->read_pos >= s->read_len) {
            ssize_t n = stream_refill(s);
            if (n <= 0) {
                /* EOF or error */
                if (len == 0) {
                    free(buf);
                    return VALUE_NIL; /* EOF with no data */
                }
                break; /* Return what we have */
            }
        }

        /* Scan for newline in current buffer */
        while (s->read_pos < s->read_len) {
            uint8_t c = s->read_buf[s->read_pos++];
            if (c == '\n') {
                goto done;
            }
            if (len + 1 >= cap) {
                cap *= 2;
                buf = xrealloc(buf, cap);
            }
            buf[len++] = (char)c;
        }
    }

done:
    buf[len] = '\0';
    Value result = string_from_buffer(buf, len);
    free(buf);
    return result;
}

Value stream_read_line_nb(Value stream, bool* would_block) {
    *would_block = false;
    Stream* s = (Stream*)untag_pointer(stream);
    if (s->closed || !s->readable) return VALUE_NIL;

    size_t cap = 128;
    char* buf = xmalloc(cap);
    size_t len = 0;

    for (;;) {
        if (s->read_pos >= s->read_len) {
            ssize_t n = stream_refill(s);
            if (n == STREAM_WOULDBLOCK) {
                /* Never hand out part of a line: keep it for the retry */
                if (len > 0) stream_unread(s, buf, len);
                free(buf);
                *would_block = true;
                return VALUE_NIL;
            }
            if (n <= 0) {
                if (len == 0) { free(buf); return VALUE_NIL; }
                break;
            }
        }

        while (s->read_pos < s->read_len) {
            uint8_t c = s->read_buf[s->read_pos++];
            if (c == '\n') goto done;
            if (len + 1 >= cap) { cap *= 2; buf = xrealloc(buf, cap); }
            buf[len++] = (char)c;
        }
    }

done:
    buf[len] = '\0';
    Value result = string_from_buffer(buf, len);
    free(buf);
    return result;
}

Value stream_read_bytes(Value stream, size_t n) {
    Stream* s = (Stream*)untag_pointer(stream);
    if (s->closed || !s->readable || n == 0) return string_from_cstr("");

    char* buf = xmalloc(n);
    size_t total = 0;

    while (total < n) {
        /* Drain from read buffer first */
        if (s->read_pos < s->read_len) {
            size_t avail = s->read_len - s->read_pos;
            size_t want = n - total;
            size_t take = avail < want ? avail : want;
            memcpy(buf + total, s->read_buf + s->read_pos, take);
            s->read_pos += take;
            total += take;
            continue;
        }
        /* Buffer exhausted — refill */
        ssize_t rc = stream_refill(s);
        if (rc <= 0) break; /* EOF or error */
    }

    Value result = string_from_buffer(buf, total);
    free(buf);
    return total == 0 ? string_from_cstr("") : result;
}

ssize_t stream_read_raw(Value stream, uint8_t* dst, size_t n) {
    Stream* s = (Stream*)untag_pointer(stream);
    if (s->closed || !s->readable || n == 0) return 0;
    if (s->read_pos >= s->read_len) {
        ssize_t rc = stream_refill(s);
        if (rc == STREAM_WOULDBLOCK) return STREAM_WOULDBLOCK;
        if (rc <= 0) return 0;
    }
    size_t avail = s->read_len - s->read_pos;
    size_t take = avail < n ? avail : n;
    memcpy(dst, s->read_buf + s->read_pos, take);
    s->read_pos += take;
    return (ssize_t)take;
}

Value stream_read_bytes_nb(Value stream, size_t n, bool* would_block) {
    *would_block = false;
    Stream* s = (Stream*)untag_pointer(stream);
    if (s->closed || !s->readable || n == 0) return string_from_cstr("");

    char* buf = xmalloc(n);
    size_t total = 0;

    while (total < n) {
        if (s->read_pos < s->read_len) {
            size_t avail = s->read_len - s->read_pos;
            size_t want = n - total;
            size_t take = avail < want ? avail : want;
            memcpy(buf + total, s->read_buf + s->read_pos, take);
            s->read_pos += take;
            total += take;
            continue;
        }
        ssize_t rc = stream_refill(s);
        if (rc == STREAM_WOULDBLOCK) {
            /* Partial data is fine, a split UTF-8 character is not */
            size_t tail = utf8_incomplete_tail(buf, total);
            if (tail > 0) {
                stream_unread(s, buf + total - tail, tail);
                total -= tail;
            }
            if (total == 0) {
                free(buf);
                *would_block = true;
                return VALUE_NIL;
            }
            break;
        }
        if (rc <= 0) break;
    }

    Value result = string_from_buffer(buf, total);
    free(buf);
    return result;
}

int stream_append(Value stream, const char* data, size_t len) {
    Stream* s = (Stream*)untag_pointer(stream);
    if (s->closed || !s->writable) return -1;
    if (s->write_len + len > s->write_cap) {
        size_t cap = s->write_cap;
        while (cap < s->write_len + len) cap *= 2;
        uint8_t* grown = realloc(s->write_buf, cap);
        if (!grown) return -1;
        s->write_buf = grown;
        s->write_cap = cap;
    }
    memcpy(s->write_buf + s->write_len, data, len);
    s->write_len += len;
    return 0;
}

int stream_write_string(Value stream, const char* str, size_t len) {
    Stream* s = (Stream*)untag_pointer(stream);
    if (stream_append(stream, str, len) != 0) return -1;
    if (s->write_len >= STREAM_BUF_SIZE ||
        (s->line_buffered && memchr(str, '\n', len))) {
        return stream_flush(stream);
    }
    return 0;
}

/* Blocking flush: on a non-blocking fd, waits for writability in poll(),
 * stalling the thread. Natives running in a task use stream_flush_nb and
 * park the task instead. */
int stream_flush(Value stream) {
    Stream* s = (Stream*)untag_pointer(stream);
    for (;;) {
        int rc = stream_flush_nb(stream);
        if (rc != STREAM_WOULDBLOCK) return rc == STREAM_OK ? 0 : -1;
        struct pollfd pfd = { .fd = s->fd, .events = POLLOUT };
        if (poll(&pfd, 1, -1) < 0 && errno != EINTR) return -1;
    }
}

int stream_flush_nb(Value stream) {
    Stream* s = (Stream*)untag_pointer(stream);
    if (s->closed || !s->writable || s->write_len == 0) return STREAM_OK;
    if (s->kind == STREAM_STRING) return STREAM_OK;   /* the buffer is the output */

    while (s->write_flush_pos < s->write_len) {
        ssize_t n = write(s->fd, s->write_buf + s->write_flush_pos,
                          s->write_len - s->write_flush_pos);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                return STREAM_WOULDBLOCK;
            return STREAM_ERROR;
        }
        s->write_flush_pos += (size_t)n;
    }
    s->write_len = 0;
    s->write_flush_pos = 0;
    return STREAM_OK;
}

Value stream_slurp(const char* path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return VALUE_NIL;

    /* Read entire file */
    size_t cap = 4096;
    char* buf = xmalloc(cap);
    size_t len = 0;

    for (;;) {
        if (len + 4096 > cap) {
            cap *= 2;
            buf = xrealloc(buf, cap);
        }
        ssize_t n = read(fd, buf + len, cap - len);
        if (n < 0) {
            if (errno == EINTR) continue;
            free(buf);
            close(fd);
            return VALUE_NIL;
        }
        if (n == 0) break;
        len += (size_t)n;
    }
    close(fd);

    buf[len] = '\0';
    Value result = string_from_buffer(buf, len);
    free(buf);
    return result;
}

int stream_spit(const char* path, const char* content, size_t len, bool append) {
    int flags = O_WRONLY | O_CREAT;
    flags |= append ? O_APPEND : O_TRUNC;

    int fd = open(path, flags, 0644);
    if (fd < 0) return -1;

    size_t written = 0;
    while (written < len) {
        ssize_t n = write(fd, content + written, len - written);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return -1;
        }
        written += (size_t)n;
    }
    close(fd);
    return 0;
}

/* Enable non-blocking I/O on a stream that was created blocking.
 * Useful for promoting stdin or other fds to reactor-driven I/O. */
void stream_set_nonblocking(Value stream) {
    Stream* s = (Stream*)untag_pointer(stream);
    if (s->nonblocking) return;
    int fl = fcntl(s->fd, F_GETFL);
    if (fl >= 0) {
        fcntl(s->fd, F_SETFL, fl | O_NONBLOCK);
    }
    s->nonblocking = true;
}

/* Standard streams — global Values so print/println can find them */
static Value g_stdin_stream = { .tag = TAG_NIL };
static Value g_stdout_stream = { .tag = TAG_NIL };
static Value g_stderr_stream = { .tag = TAG_NIL };

Value stream_get_stdout(void) { return g_stdout_stream; }

void stream_init_standard(void) {
    g_stdin_stream  = stream_from_fd(0, true,  false, false, STREAM_STDIN);
    g_stdout_stream = stream_from_fd(1, false, true,  false, STREAM_STDOUT);
    g_stderr_stream = stream_from_fd(2, false, true,  false, STREAM_STDERR);

    /* Define *in*, *out*, *err* in beer.core namespace */
    Namespace* core_ns = namespace_registry_get_or_create(global_namespace_registry, "beer.core");
    if (!core_ns) return;

    Value in_sym  = symbol_intern("*in*");
    Value out_sym = symbol_intern("*out*");
    Value err_sym = symbol_intern("*err*");

    namespace_define(core_ns, in_sym,  g_stdin_stream);
    namespace_define(core_ns, out_sym, g_stdout_stream);
    namespace_define(core_ns, err_sym, g_stderr_stream);

    /* Don't release — these stay alive for the process lifetime.
     * The namespace retains them via Var. */
}
