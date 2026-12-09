/* Image store tests (C2e, D-134): tests/test_store.c. */
#ifndef SW_TEST_STORE_H
#define SW_TEST_STORE_H

#include "codec_data.h"

void test_store(codec_check_fn check);
/* Store sizes and the host cost of a paint (printed). */
void store_measure(void);

#endif
