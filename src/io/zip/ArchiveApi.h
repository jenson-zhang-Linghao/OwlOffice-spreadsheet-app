#pragma once

#if !defined(SHEET_USE_APPLE_LIBARCHIVE)
#include <archive.h>
#include <archive_entry.h>
#else
#include <cstddef>
#include <cstdint>
#include <sys/types.h>

// Public libarchive ABI used by ZipPackage when the macOS SDK omits the headers.
extern "C" {
struct archive;
struct archive_entry;
using ArchiveReadCallback = ssize_t(archive *, void *, const void **);
using ArchiveWriteCallback = ssize_t(archive *, void *, const void *, size_t);

archive *archive_read_new();
int archive_read_support_format_zip(archive *);
int archive_read_support_format_zip_streamable(archive *);
int archive_read_open(archive *, void *, int (*)(archive *, void *),
                      ArchiveReadCallback *, int (*)(archive *, void *));
int archive_read_open_memory(archive *, const void *, size_t);
int archive_read_next_header(archive *, archive_entry **);
ssize_t archive_read_data(archive *, void *, size_t);
int archive_read_free(archive *);

archive *archive_write_new();
int archive_write_set_format_zip(archive *);
int archive_write_set_bytes_in_last_block(archive *, int);
int archive_write_open(archive *, void *, int (*)(archive *, void *),
                       ArchiveWriteCallback *, int (*)(archive *, void *));
int archive_write_header(archive *, archive_entry *);
ssize_t archive_write_data(archive *, const void *, size_t);
int archive_write_close(archive *);
int archive_write_free(archive *);
const char *archive_error_string(archive *);

archive_entry *archive_entry_new();
void archive_entry_free(archive_entry *);
const char *archive_entry_pathname(archive_entry *);
const char *archive_entry_pathname_utf8(archive_entry *);
mode_t archive_entry_filetype(archive_entry *);
void archive_entry_set_pathname_utf8(archive_entry *, const char *);
void archive_entry_set_mode(archive_entry *, mode_t);
void archive_entry_set_size(archive_entry *, int64_t);
}

inline constexpr int ARCHIVE_OK = 0;
inline constexpr int ARCHIVE_EOF = 1;
#endif
