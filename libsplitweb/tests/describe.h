/* Canonical description of a server-to-client stream through libsplitweb, in
 * the format of the .txt files in protocol/vectors (PROTOCOL.md section 11). Test tool:
 * uses stdio and malloc; not part of the library. */
#ifndef SW_DESCRIBE_H
#define SW_DESCRIBE_H

#include "splitweb.h"

/* Session parameters from a vector's "#!" metadata line. Keys used by the
 * deferred (milestone 2.5b) checks, such as faces, palette and image_cache,
 * are accepted and ignored. Returns 0 if the line is malformed or the
 * direction is not s2c. */
int sw_meta_parse(const char *line, sw_params *p);

/* How the stream is fed: whole, one byte at a time, or random chunks from a
 * seed (chunks of 1 to max_chunk bytes). */
#define SW_FEED_WHOLE  0
#define SW_FEED_BYTES  1
#define SW_FEED_RANDOM 2

typedef struct sw_feed_plan {
    int mode;
    unsigned long seed;
    unsigned max_chunk;
} sw_feed_plan;

/* Describes data[0..n). Returns a malloc'd string (caller frees), or NULL if
 * out of memory. *init_status gets sw_init's result. */
char *sw_describe(const unsigned char *data, unsigned long n, const sw_params *prm,
                  const sw_allocator *mem, const sw_feed_plan *plan, int *init_status);

/* Removes from an expected description the problem lines that need
 * resource or document tables (deferred to milestone 2.5b), and recomputes
 * the problem count on the last line. Returns a malloc'd string, and the
 * number of lines removed in *removed. */
char *sw_filter_deferred(const char *expected, int *removed);

/* Session parameters for a fuzz-format input, whose first two bytes select
 * them (layout in fuzz_decoder.c). Checker mode, max_message 4096. Returns
 * the chunking seed. Also used by sw_describe_main.c and differential.py. */
unsigned long sw_fuzz_params(const unsigned char hdr[2], sw_params *p);

/* A deterministic pseudo-random generator for the tests. */
unsigned long sw_test_rand(unsigned long *state);

#endif
