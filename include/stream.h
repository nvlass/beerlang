/* Stream - File descriptor based I/O streams
 *
 * Buffered read/write over Unix file descriptors.
 * Supports files and standard streams (stdin/stdout/stderr).
 */

#ifndef BEERLANG_STREAM_H
#define BEERLANG_STREAM_H

#include "value.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    STREAM_FILE,
    STREAM_STDIN,
    STREAM_STDOUT,
    STREAM_STDERR,
    STREAM_SOCKET,
    STREAM_STRING,   /* no fd: writes collect in write_buf (with-out-str) */
} StreamKind;

/* Stream operation result codes */
#define STREAM_OK         0
#define STREAM_EOF       -1
#define STREAM_ERROR     -2
#define STREAM_WOULDBLOCK -3

#define STREAM_BUF_SIZE 8192

typedef struct {
    struct Object header;
    StreamKind kind;
    int fd;
    bool readable;
    bool writable;
    bool closed;
    bool owns_fd;          /* false for stdin/stdout/stderr */
    bool nonblocking;      /* O_NONBLOCK set on fd */
    /* Read buffer */
    uint8_t* read_buf;
    size_t read_pos;
    size_t read_len;       /* valid bytes in read_buf */
    size_t read_cap;       /* allocated size of read_buf (grows on unread) */
    int read_timeout_ms;   /* nonblocking reads give up after this; 0 = never */
    /* Write buffer */
    uint8_t* write_buf;
    size_t write_len;
    size_t write_flush_pos; /* partial flush progress */
    size_t write_cap;
    bool line_buffered;    /* flush on newline (stdout/stderr) */
} Stream;

/* Type check */
static inline bool is_stream(Value v) {
    return is_pointer(v) && object_type(v) == TYPE_STREAM;
}

/* A write-only stream with no fd that keeps everything written to it */
Value stream_string_new(void);
/* What a string stream holds so far, as a new string */
Value stream_string_contents(Value stream);

/* Create a stream from an existing fd */
Value stream_from_fd(int fd, bool readable, bool writable, bool owns_fd, StreamKind kind);

/* Open a file. mode: "r", "w", "a" */
Value stream_open(const char* path, const char* mode);

/* Close a stream (flush + close fd if owns_fd). Returns 0 on success. */
int stream_close(Value stream);

/* Read a line (up to newline or EOF). Returns string Value or nil at EOF. */
Value stream_read_line(Value stream);

/* Non-blocking read-line. Sets *would_block = true if EAGAIN encountered
 * with no data accumulated yet. Returns VALUE_NIL when would-block. */
Value stream_read_line_nb(Value stream, bool* would_block);

/* Read up to n bytes. Returns string Value (may be shorter than n at EOF). */
Value stream_read_bytes(Value stream, size_t n);

/* Non-blocking read up to n bytes. Sets *would_block = true on EAGAIN with
 * no data accumulated. */
Value stream_read_bytes_nb(Value stream, size_t n, bool* would_block);

/* Raw read of up to n bytes into dst (no UTF-8 handling). Returns as soon as
 * some bytes are available: the count (> 0), 0 at end of input (or on an
 * error), or STREAM_WOULDBLOCK for a nonblocking stream with nothing to read. */
ssize_t stream_read_raw(Value stream, uint8_t* dst, size_t n);

/* Append bytes to the write buffer without flushing (grows as needed). */
int stream_append(Value stream, const char* data, size_t len);

/* Write a string to the stream (buffered). */
int stream_write_string(Value stream, const char* s, size_t len);

/* Flush the write buffer. Returns 0 on success, -1 on error. */
int stream_flush(Value stream);

/* Non-blocking flush. Returns STREAM_OK, STREAM_ERROR, or STREAM_WOULDBLOCK. */
int stream_flush_nb(Value stream);

/* Read entire file into a string. */
Value stream_slurp(const char* path);

/* Write string to file. If append is true, appends. */
int stream_spit(const char* path, const char* content, size_t len, bool append);

/* Initialize standard streams and define *in*, *out*, *err* vars. */
void stream_init_standard(void);

/* Get the global stdout stream (for print/println/prn). */
Value stream_get_stdout(void);

/* Set O_NONBLOCK on a stream's fd. */
void stream_set_nonblocking(Value stream);

/* Initialize stream type (register destructor). */
void stream_init(void);

/* Register stream native functions in the user namespace. */
void core_register_streams(void);

#endif /* BEERLANG_STREAM_H */
