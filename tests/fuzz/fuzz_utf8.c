/* fuzz_utf8.c — libFuzzer harness for utf8.h codec. */
#include "mw_safe.h"
#include <stddef.h>
#include <stdint.h>

#include "utf8.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    const unsigned char *p = data;
    const unsigned char *end = data + size;
    unsigned char out[4];
    while (p < end) {
        uint32_t cp = mw_utf8_next(&p, end);
        (void)mw_utf8_put(out, cp);
    }
    return 0;
}
