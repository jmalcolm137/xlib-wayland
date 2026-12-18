/* clip_x.c — an X client used to test the X<->Wayland clipboard bridge.
 *
 *   clip_x own <text>              take the CLIPBOARD selection, serve <text>
 *   clip_x own-then-convert <text> take CLIPBOARD, then (after a Wayland client
 *                                  has taken the compositor clipboard) paste
 *   clip_x convert                 ask for CLIPBOARD as STRING, print GOT:<data>
 *
 * Deliberately plain Xlib: it exercises exactly the selection protocol Motif
 * uses, without pulling in the whole toolkit.
 */
#include "mw_safe.h"
#include "mw_parse.h"
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static Atom clipboard_atom(Display *d)
{
    return XInternAtom(d, "CLIPBOARD", False);
}

/* Wait up to `ms` for an event of `type` on `w`.  Selection events have no
 * event-mask bit, so they must be looked up by type, exactly as Xt does with
 * XNextEvent. */
static int wait_typed(Display *d, Window w, int type, XEvent *ev, int ms)
{
    for (int i = 0; i < ms / 20; i++) {
        if (XCheckTypedWindowEvent(d, w, type, ev)) return 1;
        XFlush(d);
        usleep(20 * 1000);
    }
    return XCheckTypedWindowEvent(d, w, type, ev);
}

/* The MIME target this client advertises/serves (own-mime); None for text. */
static Atom serve_target_atom;

/* Answer one SelectionRequest exactly the way an application would. */
static void serve(Display *d, XSelectionRequestEvent *r, const char *text)
{
    Atom prop = r->property == None ? r->target : r->property;
    Atom targets = XInternAtom(d, "TARGETS", False);
    if (r->target == targets) {
        Atom list[3];
        int n = 0;
        *MW_AT(Atom, list, (size_t)n++) = targets;
        *MW_AT(Atom, list, (size_t)n++) = XA_STRING;
        if (serve_target_atom) *MW_AT(Atom, list, (size_t)n++) = serve_target_atom;
        XChangeProperty(d, r->requestor, prop, XA_ATOM, 32, PropModeReplace,
                        (const unsigned char *)list, n);
    } else {
        /* Write with the requested target as the property type; a non-text
         * target (image/png, text/uri-list, ...) arrives the same way. */
        XChangeProperty(d, r->requestor, prop, r->target, 8, PropModeReplace,
                        (const unsigned char *)__null_terminated_to_indexable(text),
                        (int)strlen(text));
    }
    XSelectionEvent se;
    memset(&se, 0, sizeof se);
    se.type = SelectionNotify;
    se.display = d;
    se.requestor = r->requestor;
    se.selection = r->selection;
    se.target = r->target;
    se.property = prop;
    se.time = r->time;
    XSendEvent(d, r->requestor, False, 0, MW_FORGE_PTR(XEvent *, &se));
    XFlush(d);
}

/* Pump events and serve our selection for up to `ms` milliseconds. */
static void pump_serving(Display *d, Window w, const char *text, int ms)
{
    for (int i = 0; i < ms / 20; i++) {
        XEvent ev;
        while (wait_typed(d, w, SelectionRequest, &ev, 0))
            serve(d, MW_FORGE_PTR(XSelectionRequestEvent *, &ev), text);
        /* Also dispense anything else (the shim's Wayland translation happens
         * inside these calls) -- but serve a request that arrives meanwhile:
         * a Wayland peer's paste becomes a SelectionRequest during XPending,
         * and discarding it left the peer with an empty clipboard. */
        while (XPending(d)) {
            XNextEvent(d, &ev);
            XSelectionRequestEvent *r =
                MW_FORGE_PTR(XSelectionRequestEvent *, &ev);
            if (ev.type == SelectionRequest && r->owner == w)
                serve(d, r, text);
        }
        XFlush(d);
        usleep(20 * 1000);
    }
}

/* Ask for `target` and print GOT:<data>. */
static int do_convert_target(Display *d, Window w, Atom clip, Atom target)
{
    /* Let the shim receive the compositor's clipboard offer.  A real
     * application has been dispatching events for a long time before the user
     * pastes; this test converts immediately after opening. */
    for (int i = 0; i < 50; i++) { XPending(d); XFlush(d); usleep(20 * 1000); }

    Atom prop = XInternAtom(d, "CLIP_DATA", False);
    XConvertSelection(d, clip, target, prop, w, CurrentTime);
    XFlush(d);

    XEvent ev;
    if (!wait_typed(d, w, SelectionNotify, &ev, 4000)) {
        printf("GOT:<no-notify>\n");
        return 1;
    }
    XSelectionEvent *se = MW_FORGE_PTR(XSelectionEvent *, &ev);
    if (se->property == None) {
        printf("GOT:<none>\n");
        return 1;
    }
    Atom type; int format; unsigned long n, ba;
    unsigned char *__single _Nullable data = NULL;
    XGetWindowProperty(d, w, se->property, 0, 0x7fffffff, True,
                       AnyPropertyType, &type, &format, &n, &ba, &data);
    if (!data) { printf("GOT:<no-data>\n"); return 1; }
    printf("GOT:");
    for (unsigned long i = 0; i < n; i++)
        putchar(*MW_AT(const unsigned char, data, i));
    putchar('\n');
    XFree(data);
    return 0;
}

/* ICCCM INCR: announce the size with type INCR, then write a chunk each
 * time the requestor deletes the property, and end with a zero-length one. */
static int serve_incr(Display *d, Window w, long total)
{
    Atom incr = XInternAtom(d, "INCR", False);
    Atom targets = XInternAtom(d, "TARGETS", False);
    char *__single _Nullable data = malloc((size_t)total);
    if (!data) return 1;
    for (long i = 0; i < total; i++)
        *MW_AT(char, data, (size_t)i) = (char)('a' + i % 26);
    Window req = None;
    Atom prop = None;
    long sent = -1;                       /* -1: not started */
    for (int i = 0; i < 600; i++) {
        XEvent ev;
        while (XPending(d)) {
            XNextEvent(d, &ev);
            XSelectionRequestEvent *r =
                MW_FORGE_PTR(XSelectionRequestEvent *, &ev);
            if (ev.type == SelectionRequest && r->owner == w) {
                Atom p = r->property == None ? r->target : r->property;
                if (r->target == targets) {
                    Atom list[2] = { targets, XA_STRING };
                    XChangeProperty(d, r->requestor, p, XA_ATOM, 32,
                                    PropModeReplace, (unsigned char *)list, 2);
                } else {
                    req = r->requestor;
                    prop = p;
                    XSelectInput(d, req, PropertyChangeMask);
                    long size = total;
                    XChangeProperty(d, req, prop, incr, 32, PropModeReplace,
                                    (unsigned char *)&size, 1);
                    sent = 0;
                }
                XSelectionEvent se;
                memset(&se, 0, sizeof se);
                se.type = SelectionNotify;
                se.requestor = r->requestor; se.selection = r->selection;
                se.target = r->target; se.property = p; se.time = r->time;
                XSendEvent(d, r->requestor, False, 0,
                           MW_FORGE_PTR(XEvent *, &se));
            } else if (ev.type == PropertyNotify && sent >= 0) {
                XPropertyEvent *pe = MW_FORGE_PTR(XPropertyEvent *, &ev);
                if (pe->window == req && pe->atom == prop &&
                    pe->state == PropertyDelete) {
                    long n = total - sent > 65536 ? 65536 : total - sent;
                    XChangeProperty(d, req, prop, XA_STRING, 8, PropModeReplace,
                                    MW_FORGE_PTR(const unsigned char *,
                                        (uintptr_t)data + (size_t)sent), (int)n);
                    if (n == 0) {
                        printf("INCR-DONE\n");
                        fflush(stdout);
                        sent = -1;
                        req = None;
                    }
                    else sent += n;
                }
            }
        }
        XFlush(d);
        usleep(10 * 1000);
    }
    free(data);
    return 0;
}

static int do_convert(Display *d, Window w, Atom clip)
{
    return do_convert_target(d, w, clip, XA_STRING);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: clip_x own|own-then-convert <text>|convert\n");
        return 2;
    }

    Display *__single _Nullable d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "clip_x: cannot open display\n"); return 77;  /* skipped: no display */ }
    Window root = XDefaultRootWindow(d);
    Window win = XCreateSimpleWindow(d, root, 0, 0, 1, 1, 0, 0, 0);
    Atom clip = clipboard_atom(d);
    const char *__null_terminated mode =
        MW_FORGE_PTR(const char *__null_terminated, *MW_AT(char *, argv, 1));
    const char *__null_terminated text = argc > 2 ?
        MW_FORGE_PTR(const char *__null_terminated, *MW_AT(char *, argv, 2)) :
        "x-text";

    if (strcmp(mode, "own") == 0) {
        XSetSelectionOwner(d, clip, win, CurrentTime);
        XFlush(d);
        if (XGetSelectionOwner(d, clip) != win) {
            fprintf(stderr, "clip_x: could not take CLIPBOARD\n");
            return 1;
        }
        printf("OWNING\n");
        fflush(stdout);
        pump_serving(d, win, text, 6000);
        return 0;
    }

    if (strcmp(mode, "own-then-convert") == 0) {
        /* Reproduce the real sequence: an application takes CLIPBOARD (NEdit
         * after a cut), then a Wayland client copies, then the user pastes. */
        XSetSelectionOwner(d, clip, win, CurrentTime);
        XFlush(d);
        if (XGetSelectionOwner(d, clip) != win) {
            fprintf(stderr, "clip_x: could not take CLIPBOARD\n");
            return 1;
        }
        printf("OWNING\n");
        fflush(stdout);
        pump_serving(d, win, text, 2500);
        return do_convert(d, win, clip);
    }

    if (strcmp(mode, "own-mime") == 0) {
        if (argc < 4) {
            fprintf(stderr, "usage: clip_x own-mime <mime> <payload>\n");
            return 2;
        }
        serve_target_atom = XInternAtom(d,
            MW_FORGE_PTR(const char *__null_terminated, *MW_AT(char *, argv, 2)), False);
        XSetSelectionOwner(d, clip, win, CurrentTime);
        XFlush(d);
        if (XGetSelectionOwner(d, clip) != win) {
            fprintf(stderr, "clip_x: could not take CLIPBOARD\n");
            return 1;
        }
        printf("OWNING\n");
        fflush(stdout);
        pump_serving(d, win,
            MW_FORGE_PTR(const char *__null_terminated, *MW_AT(char *, argv, 3)), 6000);
        return 0;
    }

    if (strcmp(mode, "own-incr") == 0) {
        /* Serve <bytes> of 'a'..'z' over ICCCM INCR, as clients do for a
         * selection larger than the maximum request. */
        long total = argc > 2 ?
            mw_parse_long(MW_FORGE_PTR(const char *__null_terminated, *MW_AT(char *, argv, 2))) :
            300000;
        XSetSelectionOwner(d, clip, win, CurrentTime);
        XFlush(d);
        printf("OWNING\n");
        fflush(stdout);
        return serve_incr(d, win, total);
    }

    if (strcmp(mode, "convert") == 0)
        return do_convert(d, win, clip);

    if (strcmp(mode, "convert-target") == 0) {
        if (argc < 3) return 2;
        return do_convert_target(d, win, clip,
            XInternAtom(d, MW_FORGE_PTR(const char *__null_terminated,
                                        *MW_AT(char *, argv, 2)), False));
    }

    if (strcmp(mode, "primary-own-mime") == 0) {
        if (argc < 4) {
            fprintf(stderr, "usage: clip_x primary-own-mime <mime> <payload>\n");
            return 2;
        }
        serve_target_atom = XInternAtom(d,
            MW_FORGE_PTR(const char *__null_terminated, *MW_AT(char *, argv, 2)), False);
        XSetSelectionOwner(d, XA_PRIMARY, win, CurrentTime);
        XFlush(d);
        if (XGetSelectionOwner(d, XA_PRIMARY) != win) {
            fprintf(stderr, "clip_x: could not take PRIMARY\n");
            return 1;
        }
        printf("OWNING\n");
        fflush(stdout);
        pump_serving(d, win,
            MW_FORGE_PTR(const char *__null_terminated, *MW_AT(char *, argv, 3)), 6000);
        return 0;
    }

    if (strcmp(mode, "primary-convert") == 0) {
        Atom t = argc > 2 ?
            XInternAtom(d, MW_FORGE_PTR(const char *__null_terminated,
                                        *MW_AT(char *, argv, 2)), False) :
            XA_STRING;
        return do_convert_target(d, win, XA_PRIMARY, t);
    }

    fprintf(stderr, "clip_x: unknown mode %s\n", mode);
    return 2;
}
