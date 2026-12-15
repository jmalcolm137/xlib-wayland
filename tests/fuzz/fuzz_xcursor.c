/* fuzz_xcursor.c — libFuzzer harness for the Xcursor binary parser. */
#include "mw_safe.h"
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "xcursor_io.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    FILE *f = fmemopen((void *)data, size, "rb");
    if (!f) return 0;
    int w = 0, h = 0, xhot = 0, yhot = 0;
    uint32_t *px = mw_xcur_read_best_image(f, 24, &w, &h, &xhot, &yhot);
    free(px);
    fclose(f);
    return 0;
}
