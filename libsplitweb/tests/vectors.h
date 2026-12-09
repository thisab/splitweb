/* The conformance vectors, embedded by gen_vectors.py. */
#ifndef SW_VECTORS_H
#define SW_VECTORS_H

typedef struct sw_vector {
    const char *name;
    const char *meta;            /* the "#!" line of the .vec source */
    const unsigned char *bin;
    unsigned long bin_len;
    const char *txt;             /* expected description (gen_vectors.py) */
} sw_vector;

extern const sw_vector sw_vectors[];
extern const int sw_vector_count;

#endif
