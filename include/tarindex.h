/* Tar Index — index .tar files on BEERPATH for transparent require */

#ifndef BEERLANG_TARINDEX_H
#define BEERLANG_TARINDEX_H

#include <stddef.h>

typedef struct {
    char ns_path[256];      /* e.g. "mylib/utils.beer" */
    char tar_path[1024];    /* e.g. "/home/user/libs/mylib.tar" */
    size_t data_offset;     /* byte offset of file data in tar */
    size_t file_size;       /* from tar header */
} TarEntry;

typedef struct {
    TarEntry* entries;
    int count;
    int capacity;
} TarIndex;

void tar_index_init(TarIndex* idx);
void tar_index_free(TarIndex* idx);

/* Scan directory for *.tar files and index their .beer entries */
int tar_index_scan_dir(TarIndex* idx, const char* dir);

/* Index the .beer entries of one tar file; they replace entries with the
 * same path already indexed. Returns the number added, -1 if unreadable. */
int tar_index_add_file(TarIndex* idx, const char* tar_path);
/* Look up a relative path (e.g. "mylib/utils.beer") */
TarEntry* tar_index_lookup(TarIndex* idx, const char* rel_path);

/* Read entry contents into malloc'd NUL-terminated buffer. Caller frees. */
char* tar_index_read_entry(const TarEntry* entry);

/* List all .beer entries in a single tar file. Returns count, fills entries. */
int tar_list_entries(const char* tar_path, TarEntry** out_entries);

/* Read a named file from a tar. Returns a malloc'd buffer (NUL-terminated
 * for convenience; contents may hold zero bytes) and sets *out_len to its
 * size when out_len isn't NULL. NULL if there is no such entry. */
char* tar_read_file(const char* tar_path, const char* name, size_t* out_len);

/* Build a ustar archive in memory from name/content pairs (contents[i] is
 * lens[i] bytes, zero bytes allowed). Returns a malloc'd buffer and sets
 * *out_len, or NULL if a name doesn't fit the ustar name/prefix fields. */
char* tar_build(const char** names, const char** contents, const size_t* lens,
                int count, size_t* out_len);

/* Global tar index, initialized at startup */
extern TarIndex global_tar_index;

#endif /* BEERLANG_TARINDEX_H */
