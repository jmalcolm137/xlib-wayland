/* fuzz_xrm.c — libFuzzer harness for XrmGetStringDatabase & lookup. */
#include "mw_safe.h"
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <X11/Xlib.h>
#include <X11/Xresource.h>

int LLVMFuzzerTestOneInput(const uint8_t *__counted_by(size) data, size_t size)
{
    char *s = malloc(size + 1);
    if (!s) return 0;
    for (size_t i = 0; i < size; i++) s[i] = (char)data[i];
    s[size] = '\0';
    XrmInitialize();
    XrmDatabase db = XrmGetStringDatabase(s);
    if (db) {
        char *type = NULL;
        XrmValue val;
        (void)XrmGetResource(db, "app.widget.background", "App.Widget.Background",
                             &type, &val);
        XrmDestroyDatabase(db);
    }
    free(s);
    return 0;
}
