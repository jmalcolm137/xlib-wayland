/* xi2.c — a minimal XInput2 surface so libXi clients can run.
 *
 * The shim speaks no wire protocol, so an extension library cannot be answered
 * by the server.  libXi builds its requests through _XGetRequest and then waits
 * in _XReply, so we recognise its major opcode there and synthesise the reply
 * the library expects.  The query path is what a client such as xinput needs:
 * the extension version, XIQueryVersion, XIQueryDevice and the property
 * listings.  It reports one master pointer/keyboard pair plus an XTEST slave
 * pair -- the shape a client expects from a real server -- with no device
 * classes, which is all the query code reads.
 */
#include "mw_safe.h"
#include "internal.h"

#include <X11/extensions/XInput2.h>
#include <stdlib.h>
#include <string.h>

#define MW_XI_NAME        "XInputExtension"
#define MW_XI_OPCODE      131
#define MW_XI_FIRST_EVENT 70
#define MW_XI_FIRST_ERROR 137

/* Minor request codes (XInput2). */
#define MW_XI_GET_EXT_VERSION 1
#define MW_XI_QUERY_POINTER   40
#define MW_XI_GET_CLIENT_POINTER 45
#define MW_XI_QUERY_VERSION   47
#define MW_XI_QUERY_DEVICE    48
#define MW_XI_GET_FOCUS       50
#define MW_XI_LIST_PROPERTIES 56
#define MW_XI_GET_PROPERTY    59
#define MW_XI_GET_SELECTED_EVENTS 60

/* XInput2 device uses.  These are the values the protocol actually carries
 * (checked against a real server): XIMasterPointer is 1, not 0. */
#define MW_XI_MASTER_POINTER  1
#define MW_XI_MASTER_KEYBOARD 2
#define MW_XI_SLAVE_POINTER   3
#define MW_XI_SLAVE_KEYBOARD  4

/* ------------------------------------------------------------ device info */

/* XI2 class types and valuator modes (from XI2.h). */
#define MW_XI_KEY_CLASS      0
#define MW_XI_BUTTON_CLASS   1
#define MW_XI_VALUATOR_CLASS 2
#define MW_XI_TOUCH_CLASS    8
#define MW_XI_MODE_ABSOLUTE  1
#define MW_XI_MODE_RELATIVE  0
#define MW_XI_DIRECT_TOUCH   1
#define MW_XI_TOUCH_ID       6        /* the touch device, when present */

/* A reply is 32 bytes: type, subtype, sequence, length, then 24 bytes of
 * payload.  Writing at explicit offsets keeps the layout obvious. */
static void put16(unsigned char *__bidi_indexable r, int off, unsigned v)
{
    r[off] = (unsigned char)v;
    r[off + 1] = (unsigned char)(v >> 8);
}
static void put32(unsigned char *__bidi_indexable r, int off, unsigned v)
{
    r[off] = (unsigned char)v;
    r[off + 1] = (unsigned char)(v >> 8);
    r[off + 2] = (unsigned char)(v >> 16);
    r[off + 3] = (unsigned char)(v >> 24);
}

/* A device in the synthetic set.  kind: 1 pointer, 2 keyboard, 3 touch. */
struct xi_dev {
    int id, use, attach, kind;
    const char *name;
};

/* A growable wire buffer for one XIQueryDevice reply. */
struct xibuf { unsigned char *__counted_by_or_null(cap) _Nullable p; size_t len, cap; bool oom; };

/* Appending raw wire bytes with checked capacity growth. */
static void xb_append(struct xibuf *b, const unsigned char *__counted_by(n) src, size_t n)
{
    if (b->oom) return;
    if (n > SIZE_MAX - b->len) { b->oom = true; return; }
    size_t need = b->len + n;
    if (need > b->cap) {
        size_t c = b->cap ? b->cap : 64;
        while (c < need) c *= 2;
        unsigned char *__single np = ((unsigned char *__single)(realloc(b->p, c)));
        if (!np) { b->oom = true; return; }
        b->p = np;
        b->cap = c;
    }
    if (n) {
        if (!b->p) { b->oom = true; return; }
        memcpy(&b->p[b->len], src, n);
    }
    b->len += n;
}

/* String form of the growable-buffer append for null-terminated device names. */
static void xb_append_cstr(struct xibuf *b, const char *__null_terminated s, size_t n)
{
    if (b->oom) return;
    if (n > SIZE_MAX - b->len) { b->oom = true; return; }
    size_t need = b->len + n;
    if (need > b->cap) {
        size_t c = b->cap ? b->cap : 64;
        while (c < need) c *= 2;
        unsigned char *__single np = ((unsigned char *__single)(realloc(b->p, c)));
        if (!np) { b->oom = true; return; }
        b->p = np;
        b->cap = c;
    }
    if (n) {
        if (!b->p) { b->oom = true; return; }
        const char *__bidi_indexable si = __null_terminated_to_indexable(s);
        memcpy(&b->p[b->len], si, n);
    }
    b->len += n;
}

/* Releases a partially built growable wire payload. */
static void xb_discard(struct xibuf *b)
{
    free(b->p);
    b->p = NULL;
    b->len = b->cap = 0;
 }

/* Moves a completed wire payload into the display's raw reply slot. */
static void xi2_take_payload(XDisplayImpl *dp, struct xibuf *b)
{
    free(dp->xi2_data);
    dp->xi2_data = b->p;
    dp->xi2_data_len = b->len;
    dp->xi2_data_off = 0;
    b->p = NULL;
    b->len = b->cap = 0;
 }

/* Frees and forgets the display's pending raw reply payload. */
static void xi2_clear_payload(XDisplayImpl *dp)
{
    free(dp->xi2_data);
    dp->xi2_data = NULL;
    dp->xi2_data_len = dp->xi2_data_off = 0;
 }

/* Serves the next slice of the raw reply payload and zero-pads the tail. */
static void xi2_payload_copy(XDisplayImpl *dp, char *__sized_by(size) data,
                             size_t size, size_t n)
{
    if (n && dp->xi2_data && dp->xi2_data_off + n <= dp->xi2_data_len)
        memcpy(data, &dp->xi2_data[dp->xi2_data_off], n);
    if (n < size)
        memset(&data[n], 0, size - n);
}

/* Captured request bytes live in XDisplayImpl as an unannotated _Unchecked
 * pointer with a separate length; read through this bounds-checked accessor. */
static unsigned xi_req_u8(XDisplayImpl *dp, int off)
{
    if (!dp->xi2_req || off < 0 || off >= dp->xi2_req_len) return 0;
    return dp->xi2_req[off];
}

/* Wire request bytes arrive through the unannotated MwExtOps callback
 * signature; this accessor checks the explicit length before indexing. */
static unsigned xi_wire_u8(const unsigned char *__counted_by_or_null(len) req,
                           size_t len, size_t off)
{
    if (!req || off >= len) return 0;
    return req[off];
}

static void xb_u8(struct xibuf *b, unsigned v)
{
    unsigned char x = (unsigned char)v;
    xb_append(b, &x, 1);
}
static void xb_u16(struct xibuf *b, unsigned v)
{
    unsigned char x[2];
    x[0] = (unsigned char)v;
    x[1] = (unsigned char)(v >> 8);
    xb_append(b, x, sizeof x);
}
static void xb_u32(struct xibuf *b, unsigned v)
{
    unsigned char x[4];
    x[0] = (unsigned char)v;
    x[1] = (unsigned char)(v >> 8);
    x[2] = (unsigned char)(v >> 16);
    x[3] = (unsigned char)(v >> 24);
    xb_append(b, x, sizeof x);
}
/* FP3232: a 32.32 fixed-point value (integral int32, fractional uint32). */
static void xb_fp3232(struct xibuf *b, double v)
{
    int32_t in = (int32_t)v;
    uint32_t fr = (uint32_t)((v - (double)in) * 4294967296.0);
    xb_u32(b, (unsigned)in);
    xb_u32(b, fr);
}

/* One class struct.  `length` fields are in 4-byte units. */
static void add_valuator(struct xibuf *b, int devid, int number,
                         double min, double max, int mode)
{
    xb_u16(b, MW_XI_VALUATOR_CLASS); xb_u16(b, 11);
    xb_u16(b, devid); xb_u16(b, number);
    xb_u32(b, 0);                       /* label atom */
    xb_fp3232(b, min); xb_fp3232(b, max); xb_fp3232(b, 0.0);
    xb_u32(b, 0);                       /* resolution */
    xb_u16(b, mode); xb_u16(b, 0);      /* mode + pad */
}

static void add_buttons(struct xibuf *b, int devid, int nbuttons)
{
    int maskbytes = ((nbuttons + 7) / 8 + 3) & ~3;
    xb_u16(b, MW_XI_BUTTON_CLASS); xb_u16(b, (unsigned)(8 + maskbytes + 4 * nbuttons) / 4);
    xb_u16(b, devid); xb_u16(b, nbuttons);
    for (int i = 0; i < maskbytes; i++) xb_u8(b, 0);   /* current button state */
    for (int i = 0; i < nbuttons; i++) xb_u32(b, 0);   /* labels */
}

static void add_keys(struct xibuf *b, int devid, int first, int last)
{
    int n = last - first + 1;
    xb_u16(b, MW_XI_KEY_CLASS); xb_u16(b, (unsigned)(8 + 4 * n) / 4);
    xb_u16(b, devid); xb_u16(b, n);
    for (int k = first; k <= last; k++) xb_u32(b, (unsigned)k);
}

static void add_touch(struct xibuf *b, int devid, int ntouch)
{
    xb_u16(b, MW_XI_TOUCH_CLASS); xb_u16(b, 2);
    xb_u16(b, devid); xb_u8(b, MW_XI_DIRECT_TOUCH); xb_u8(b, ntouch);
}

/* XIDeviceInfo.classes is the public XInput2 pointer array paired with
 * num_classes in real <X11/extensions/XInput2.h>; the header cannot carry a
 * Safe C counted_by annotation.  This zero-cost view restores bounded indexing
 * for the public class check while preserving exact XInput2 ABI layout. */
bool mw_xi2_device_has_class(const XIDeviceInfo *device, int class_type)
{
    if (!device || !device->classes || device->num_classes <= 0) return false;
    for (int i = 0; i < device->num_classes; i++) {
        XIAnyClassInfo *ci = device->classes[i];
        if (ci && ci->type == class_type) return true;
    }
    return false;
}

static void add_device(struct xibuf *b, int id, int use, int attach,
                       const char *__null_terminated name, int nclasses)
{
    int nl = (int)strlen(name);
    xb_u16(b, id); xb_u16(b, use); xb_u16(b, attach);
    xb_u16(b, nclasses); xb_u16(b, nl); xb_u8(b, 1); xb_u8(b, 0);
    xb_append_cstr(b, name, (size_t)nl);
    for (int i = nl; (i & 3); i++) xb_u8(b, 0);
}

/* The device set reflects the Wayland seat: the pointer/keyboard pair is
 * always there, and a touch device appears only when the seat advertises the
 * touch capability.  Classes give clients the axes/buttons/keys they expect. */
static void build_device_info(Display *d, int filter, int *count, size_t *len)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    int have_touch = (dp->seat_caps & WL_SEAT_CAPABILITY_TOUCH) != 0;
    int sw = MWSCR(d)->width > 0 ? MWSCR(d)->width : 1024;
    int sh = MWSCR(d)->height > 0 ? MWSCR(d)->height : 768;

    struct xi_dev devs[6];
    int nd = 0;
    devs[nd++] = (struct xi_dev){2, MW_XI_MASTER_POINTER, 3, 1, "Virtual core pointer"};
    devs[nd++] = (struct xi_dev){3, MW_XI_MASTER_KEYBOARD, 2, 2, "Virtual core keyboard"};
    devs[nd++] = (struct xi_dev){4, MW_XI_SLAVE_POINTER, 2, 1, "Virtual core XTEST pointer"};
    devs[nd++] = (struct xi_dev){5, MW_XI_SLAVE_KEYBOARD, 3, 2, "Virtual core XTEST keyboard"};
    if (have_touch)
        devs[nd++] = (struct xi_dev){MW_XI_TOUCH_ID, MW_XI_SLAVE_POINTER, 2, 3, "Wayland touch"};

    struct xibuf b = {0};
    int n = 0;
    for (int i = 0; i < nd; i++) {
        const struct xi_dev *dev = &devs[i];
        if (filter && dev->id != filter) continue;
        int nclasses = dev->kind == 1 ? 5 : dev->kind == 2 ? 1 : 3;
        add_device(&b, dev->id, dev->use, dev->attach, dev->name, nclasses);
        switch (dev->kind) {
        case 1:  /* pointer: two absolute axes, two scroll axes, three buttons */
            add_valuator(&b, dev->id, 0, 0, sw, MW_XI_MODE_ABSOLUTE);
            add_valuator(&b, dev->id, 1, 0, sh, MW_XI_MODE_ABSOLUTE);
            add_valuator(&b, dev->id, 2, -1, 1, MW_XI_MODE_RELATIVE);  /* hscroll */
            add_valuator(&b, dev->id, 3, -1, 1, MW_XI_MODE_RELATIVE);  /* vscroll */
            add_buttons(&b, dev->id, 3);
            break;
        case 2:  /* keyboard */
            add_keys(&b, dev->id, 8, 255);
            break;
        default: /* touch: direct mode, normalised x/y */
            add_touch(&b, dev->id, 10);
            add_valuator(&b, dev->id, 0, 0, 1, MW_XI_MODE_ABSOLUTE);
            add_valuator(&b, dev->id, 1, 0, 1, MW_XI_MODE_ABSOLUTE);
            break;
        }
        n++;
    }
    if (b.oom) {
        xb_discard(&b);
        n = 0;
    }
    *count = n;
    *len = b.len;
    xi2_take_payload(dp, &b);
}

static MwXiSelect *_Nullable xi_select_find(Display *d, Window win, bool create);

int mw_xi2_reply(Display *d, void *__sized_by(32) repbuf)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->xi2_req || dp->xi2_req_len < 4 ||
        xi_req_u8(dp, 0) != MW_XI_OPCODE) return False;
    int req_len = dp->xi2_req_len;
    unsigned char rep_buf[32] = {0};
    unsigned char *__bidi_indexable rep = rep_buf;
    unsigned minor = xi_req_u8(dp, 1);
    unsigned query_minor = req_len >= 8
        ? (unsigned)(xi_req_u8(dp, 6) | (xi_req_u8(dp, 7) << 8)) : 0;
    int filter = req_len >= 8 ? (int)(xi_req_u8(dp, 4) |
                                      (xi_req_u8(dp, 5) << 8)) : 0;
    unsigned query_dev = req_len >= 10
        ? (unsigned)(xi_req_u8(dp, 8) | (xi_req_u8(dp, 9) << 8)) : 0;
    uint32_t sel_win = 0;
    if (req_len >= 8)
        sel_win = (uint32_t)xi_req_u8(dp, 4) |
                  ((uint32_t)xi_req_u8(dp, 5) << 8) |
                  ((uint32_t)xi_req_u8(dp, 6) << 16) |
                  ((uint32_t)xi_req_u8(dp, 7) << 24);
    rep[0] = 1;              /* X_Reply */
    rep[1] = (unsigned char)minor;
    dp->xi2_req_len = dp->xi2_req_len;
    dp->xi2_req = NULL;      /* answered */
    if (MW_TRACE())
        fprintf(stderr, "MW: XI2 request minor=%u -> reply\n", minor);

    switch (minor) {
    case MW_XI_GET_EXT_VERSION:      /* legacy XInput version query */
        put16(rep, 8, 2);            /* major_version */
        put16(rep, 10, 4);           /* minor_version */
        rep[12] = 1;                 /* present */
        break;
    case MW_XI_QUERY_VERSION:
        /* xXIQueryVersionReq: reqType, ReqType, length, major@4, minor@6.
         * The server negotiates the highest supported version not above the
         * client's requested minor (server supports 2.4). */
        put16(rep, 8, 2);
        put16(rep, 10, query_minor < 4 ? query_minor : 4);
        break;
    case MW_XI_QUERY_POINTER: {
        /* xXIQueryPointerReq: window@4, deviceid@8; the 56-byte reply has
         * 24 trailing bytes after the generic 32-byte header plus the
         * 32-byte (8-word) button state mask. */
        MwWindow *__single win = ((MwWindow *__single)(mw_window(d, sel_win)));
        MwWindow *__single ref_tl = ((MwWindow *__single)(dp->ptr_toplevel));
        int px = dp->ptr_x, py = dp->ptr_y;
        if (!ref_tl && dp->have_obs_pos && dp->obs_toplevel) {
            ref_tl = dp->obs_toplevel;
            px = dp->obs_x;
            py = dp->obs_y;
        }
        if (ref_tl) {
            int tx = 0, ty = 0;
            mw_window_origin(ref_tl, &tx, &ty);
            px += tx;
            py += ty;
        }
        int ox = 0, oy = 0;
        if (win) mw_window_origin(win, &ox, &oy);
        int wxp = px - ox;
        int wyp = py - oy;
        unsigned child = 0;
        if (win) {
            MwWindow *__single c = ((MwWindow *__single)(mw_child_at(win, wxp, wyp)));
            if (c) child = c->id;
        }
        unsigned char extra_buf[56];
        memset(extra_buf, 0, sizeof extra_buf);
        unsigned char *__bidi_indexable extra = extra_buf;
        extra[0] = 1;               /* same_screen */
        put16(extra, 2, 8);         /* buttons_len in 4-byte words */
        put32(extra, 4, 0);         /* mods.base_mods */
        put32(extra, 8, 0);         /* mods.latched_mods */
        put32(extra, 12, 0);        /* mods.locked_mods */
        put32(extra, 16, 0);        /* mods.effective_mods */
        put32(extra, 20, 0);        /* group state */
        struct xibuf b = {0};
        xb_append(&b, extra_buf, sizeof extra_buf);
        if (b.oom) {
            xb_discard(&b);
            break;
        }
        put32(rep, 4, 14);          /* 6 fixed tail words + 8 mask words */
        put32(rep, 8, (unsigned)MWSCR(d)->root);
        put32(rep, 12, child);
        put32(rep, 16, (unsigned)(int32_t)px * 65536u);
        put32(rep, 20, (unsigned)(int32_t)py * 65536u);
        put32(rep, 24, (unsigned)(int32_t)wxp * 65536u);
        put32(rep, 28, (unsigned)(int32_t)wyp * 65536u);
        (void)query_dev;
        xi2_take_payload(dp, &b);
        break;
    }
    case MW_XI_GET_CLIENT_POINTER:
        rep[8] = 1;                 /* set */
        put16(rep, 10, 2);          /* Virtual core pointer */
        break;
    case MW_XI_GET_FOCUS:
        /* Keyboard devices share the core input focus; pointer devices have
         * no keyboard focus and report None in this minimal reply. */
        if (filter == 3 || filter == 5)
            put32(rep, 8, dp->kbd_focus ? (unsigned)dp->kbd_focus->id : 0);
        else
            put32(rep, 8, 0);
        break;
    case MW_XI_QUERY_DEVICE: {
        /* xXIQueryDeviceReq: reqType, ReqType, length, then deviceid. */
        int count = 0; size_t len = 0;
        build_device_info(d, filter, &count, &len);
        if (MW_TRACE())
            fprintf(stderr, "MW: XIQueryDevice filter=%d -> %d devices, %zu bytes\n",
                    filter, count, len);
        put16(rep, 8, count);                 /* num_devices */
        put32(rep, 4, (unsigned)(len / 4));   /* reply length */
        break;
    }
    case MW_XI_LIST_PROPERTIES:
        put16(rep, 8, 0);                     /* num_properties */
        put32(rep, 4, 0);
        break;
    case MW_XI_GET_PROPERTY:
        put32(rep, 4, 0);                     /* no such property */
        break;
    case MW_XI_GET_SELECTED_EVENTS: {
        Window win = sel_win;
        MwXiSelect *_Nullable s = xi_select_find(d, win, false);
        int count = 0;
        struct xibuf b;
        memset(&b, 0, sizeof b);
        if (s) {
            for (MwXiSelectMask *__single e =
                     ((MwXiSelectMask *__single)(s->masks)); e;
                 e = ((MwXiSelectMask *__single)(e->next))) {
                if (e->mask_len == 0 || e->mask_len > 16) continue;
                size_t used = 0;
                for (size_t q = 0; q < e->mask_len; q++)
                    if (e->mask[q]) used = q + 1;
                if (used == 0) continue;
                size_t bytes = ((used + 3) / 4) * 4;
                if (bytes > 16) bytes = 16;
                size_t words = bytes / 4;
                unsigned char hdr[4];
                hdr[0] = (unsigned char)(e->deviceid & 0xff);
                hdr[1] = (unsigned char)((e->deviceid >> 8) & 0xff);
                hdr[2] = (unsigned char)(words & 0xff);
                hdr[3] = (unsigned char)((words >> 8) & 0xff);
                xb_append(&b, hdr, sizeof hdr);
                xb_append(&b, e->mask, bytes);
                count++;
                if (b.oom) break;
            }
        }
        xi2_clear_payload(dp);
        if (b.oom || count == 0 || b.len % 4 != 0) {
            xb_discard(&b);
            put16(rep, 8, 0);
            put32(rep, 4, 0);
            break;
        }
        size_t plen = b.len;
        xi2_take_payload(dp, &b);
        put16(rep, 8, (unsigned)count);
        put32(rep, 4, (unsigned)(plen / 4));
        break;
    }
    default:
        break;                                /* empty reply, no data */
    }
    memcpy(repbuf, rep_buf, sizeof rep_buf);
    return True;
}

/* Serve the variable-length payload of a synthesised reply.  Returns -1 when
 * the pending data is not ours, so the caller can fall back. */
int mw_xi2_read(Display *d, char *__sized_by_or_null(size) data, size_t size)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->xi2_data) return -1;
    size_t avail = dp->xi2_data_len - dp->xi2_data_off;
    size_t n = size < avail ? size : avail;
    if (data) xi2_payload_copy(dp, data, size, n);
    dp->xi2_data_off += n;
    if (dp->xi2_data_off >= dp->xi2_data_len)
        xi2_clear_payload(dp);
    return (int)size;
}

void mw_xi2_forget_request(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->xi2_req_len = dp->xi2_req_len;
    dp->xi2_req = NULL;
    xi2_clear_payload(dp);
}

/* --------------------------------------------------- events / selection */

int mw_xi2_touch_device(Display *d)
{
    return (MWD(d)->seat_caps & WL_SEAT_CAPABILITY_TOUCH) ? MW_XI_TOUCH_ID : 0;
}

void mw_xi2_window_gone(Display *d, Window w)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwXiSelect *__single prev = NULL;
    MwXiSelect *__single s = ((MwXiSelect *__single)(dp->xi_selects));
    while (s) {
        MwXiSelect *__single next = ((MwXiSelect *__single)(s->next));
        if (s->win == w) {
            if (prev) prev->next = next;
            else dp->xi_selects = next;
            MwXiSelectMask *__single m =
                ((MwXiSelectMask *__single)(s->masks));
            while (m) {
                MwXiSelectMask *__single mn =
                    ((MwXiSelectMask *__single)(m->next));
                free(m);
                m = mn;
            }
            free(s);
            return;
        }
        prev = s;
        s = next;
    }
}

void mw_xi2_fini(Display *d)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwXiSelect *__single s = ((MwXiSelect *__single)(dp->xi_selects));
    while (s) {
        MwXiSelect *__single n = ((MwXiSelect *__single)(s->next));
        MwXiSelectMask *__single m =
            ((MwXiSelectMask *__single)(s->masks));
        while (m) {
            MwXiSelectMask *__single mn =
                ((MwXiSelectMask *__single)(m->next));
            free(m);
            m = mn;
        }
        free(s);
        s = n;
    }
    dp->xi_selects = NULL;
}

static MwXiSelect *_Nullable xi_select_find(Display *d, Window win, bool create)
{
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    for (MwXiSelect *__single s = ((MwXiSelect *__single)(dp->xi_selects)); s; s = s->next)
        if (s->win == win) return s;
    if (!create) return NULL;
    MwXiSelect *__single s = ((MwXiSelect *__single)(calloc(1, sizeof *s)));
    if (!s) return NULL;
    s->win = win;
    s->next = dp->xi_selects;
    dp->xi_selects = s;
    return s;
}

/* XISelectEvents (minor 46): store per-device event masks and recompute the
 * per-window union used for event delivery. */
void mw_xi2_request(Display *d, const unsigned char *__counted_by(len) req, size_t len)
{
    if (len < 4 || xi_wire_u8(req, len, 0) != MW_XI_OPCODE) return;
    if (xi_wire_u8(req, len, 1) != 46 /* X_XISelectEvents */) return;
    if (len < 12) return;
    uint32_t w32 = 0;
    for (size_t i = 0; i < 4; i++)
        w32 |= (uint32_t)xi_wire_u8(req, len, 4 + i) << (8 * i);
    unsigned short num = (unsigned short)(xi_wire_u8(req, len, 8) |
        (xi_wire_u8(req, len, 9) << 8));
    Window win = w32;

    MwXiSelect *_Nullable s = xi_select_find(d, win, true);
    if (!s) return;
    size_t off = 12;
    for (unsigned i = 0; i < num && off + 4 <= len; i++) {
        unsigned devid = (unsigned)(xi_wire_u8(req, len, off) |
                                    (xi_wire_u8(req, len, off + 1) << 8));
        unsigned short mwords = (unsigned short)(
            xi_wire_u8(req, len, off + 2) |
            (xi_wire_u8(req, len, off + 3) << 8));
        off += 4;
        size_t bytes = (size_t)mwords * 4;
        if (off + bytes > len) break;
        MwXiSelectMask *__single e = NULL;
        for (MwXiSelectMask *__single q =
                 ((MwXiSelectMask *__single)(s->masks)); q;
             q = ((MwXiSelectMask *__single)(q->next)))
            if (q->deviceid == (int)devid) { e = q; break; }
        if (mwords == 0) {
            if (e) {
                /* Unselecting this device: drop its entry. */
                MwXiSelectMask *__single prev = NULL;
                for (MwXiSelectMask *__single q =
                         ((MwXiSelectMask *__single)(s->masks)); q;
                     q = ((MwXiSelectMask *__single)(q->next))) {
                    if (q == e) {
                        if (prev) prev->next = q->next;
                        else s->masks = q->next;
                        free(q);
                        break;
                    }
                    prev = q;
                }
            }
            off += bytes;
            continue;
        }
        if (!e) {
            e = calloc(1, sizeof *e);
            if (!e) break;
            e->deviceid = (int)devid;
            MwXiSelectMask *__single tail = NULL;
            for (MwXiSelectMask *__single q =
                     ((MwXiSelectMask *__single)(s->masks)); q;
                 q = ((MwXiSelectMask *__single)(q->next)))
                tail = q;
            if (tail) tail->next = e;
            else s->masks = e;
        }
        e->mask_len = bytes > 16 ? 16 : bytes;
        memset(e->mask, 0, sizeof e->mask);
        for (size_t b = 0; b < e->mask_len; b++)
            e->mask[b] = (unsigned char)xi_wire_u8(req, len, off + b);
        off += bytes;
    }
    memset(s->mask, 0, sizeof s->mask);
    for (MwXiSelectMask *__single e = ((MwXiSelectMask *__single)(s->masks));
         e; e = ((MwXiSelectMask *__single)(e->next))) {
        for (size_t b = 0; b < e->mask_len && b < 16; b++) {
            unsigned char byte = e->mask[b];
            for (int k = 0; k < 8; k++) {
                if (!(byte & (1 << k))) continue;
                unsigned ev = (unsigned)b * 8 + (unsigned)k;
                if (ev < 128) s->mask[ev / 32] |= 1u << (ev % 32);
            }
        }
    }
    if (MW_TRACE())
        fprintf(stderr, "MW: XISelectEvents win=0x%lx masks=%u now=%08x\n",
                (unsigned long)win, num, s->mask[0]);
}

static bool xi_mask_has(const MwXiSelect *_Nullable s, int evtype)
{
    if (!s || evtype < 0 || evtype >= 128) return false;
    return ((s->mask[evtype / 32] >> (evtype % 32)) & 1u) != 0;
}

bool mw_xi2_selected(Display *d, Window win, int evtype)
{
    return xi_mask_has(xi_select_find(d, win, false), evtype);
}

/* The window that selected `evtype`, searching from `win` up through its
 * ancestors (XI2 events propagate up the hierarchy). */
static Window xi_event_target(Display *d, Window win, int evtype)
{
    for (MwWindow *__single w = ((MwWindow *__single)(mw_window(d, win))); w; w = w->parent)
        if (xi_mask_has(xi_select_find(d, w->id, false), evtype))
            return w->id;
    return None;
}

/* A touch event is an XIDeviceEvent delivered as a GenericEvent cookie.  The
 * masks/values are packed with the struct so XFreeEventData's single free
 * releases everything. */
struct mw_xi_dev_event {
    XIDeviceEvent  ev;
    unsigned char  button_mask[4];
    unsigned char  valuator_mask[4];
    double         valuator_values[2];
};

/* A generic XI2 device event (motion, button, key, touch).  Coordinates are
 * window-relative.  XEvent is an untagged ABI union and XI2 events are
 * delivered as GenericEvent cookies, so event construction and union packing
 * stay in this audited event boundary. */
void mw_xi2_event(Display *d, Window win, int evtype, int detail,
                  int deviceid, int sourceid, double x, double y, Time time)
{
    Window target = xi_event_target(d, win, evtype);
    if (target == None) return;

    struct mw_xi_dev_event *__single e = calloc(1, sizeof *e);
    if (!e) return;
    XIDeviceEvent *__single ev = &e->ev;
    ev->type = GenericEvent;
    ev->display = d;
    ev->extension = MW_XI_OPCODE;
    ev->evtype = evtype;
    ev->time = time ? time : mw_now();
    ev->deviceid = deviceid;
    ev->sourceid = sourceid;
    ev->detail = detail;
    ev->root = MWSCR(d)->root;
    ev->event = target;
    ev->child = None;
    ev->root_x = x;
    ev->root_y = y;
    ev->event_x = x;
    ev->event_y = y;
    ev->flags = 0;
    ev->buttons.mask_len = 0;
    ev->buttons.mask = NULL;
    ev->valuators.mask_len = 1;
    ev->valuators.mask = e->valuator_mask;
    e->valuator_mask[0] = 0x3;
    ev->valuators.values = e->valuator_values;
    e->valuator_values[0] = x;
    e->valuator_values[1] = y;
    memset(&ev->mods, 0, sizeof ev->mods);
    memset(&ev->group, 0, sizeof ev->group);

    XEvent xev;
    memset(&xev, 0, sizeof xev);
    XGenericEventCookie *__single c = mw_event_cookie(&xev);
    c->type = GenericEvent;
    c->extension = MW_XI_OPCODE;
    c->evtype = evtype;
    c->data = mw_event_cookie_data(e);
    mw_put_event(d, &xev);

    if (MW_TRACE())
        fprintf(stderr, "MW: XI event evtype=%d detail=%d win=0x%lx (%.0f,%.0f)\n",
                evtype, detail, (unsigned long)target, x, y);
}

void mw_xi2_touch(Display *d, Window win, int evtype, int touchid, int deviceid,
                  int sourceid, double x, double y, Time time)
{
    mw_xi2_event(d, win, evtype, touchid, deviceid, sourceid, x, y, time);
}

/* XI_Enter/Leave/FocusIn/FocusOut use xXIEnterEvent (an XIEnterEvent cookie),
 * not the device-event layout.  Like mw_xi2_event this crosses the untagged
 * XEvent union and raw cookie allocation boundary. */
void mw_xi2_crossing(Display *d, Window win, int evtype, int mode, int detail,
                     int deviceid, int sourceid, int focus, double x, double y,
                     Time time)
{
    Window target = xi_event_target(d, win, evtype);
    if (target == None) return;

    struct { XIEnterEvent ev; unsigned char bm[4]; } *__single e =
        calloc(1, sizeof *e);
    if (!e) return;
    XIEnterEvent *__single ev = &e->ev;
    ev->type = GenericEvent;
    ev->display = d;
    ev->extension = MW_XI_OPCODE;
    ev->evtype = evtype;
    ev->time = time ? time : mw_now();
    ev->deviceid = deviceid;
    ev->sourceid = sourceid;
    ev->mode = mode;
    ev->detail = detail;
    ev->root = MWSCR(d)->root;
    ev->event = target;
    ev->child = None;
    ev->root_x = x;
    ev->root_y = y;
    ev->event_x = x;
    ev->event_y = y;
    ev->focus = focus ? True : False;
    ev->same_screen = True;
    ev->buttons.mask_len = 0;
    ev->buttons.mask = NULL;
    memset(&ev->mods, 0, sizeof ev->mods);
    memset(&ev->group, 0, sizeof ev->group);

    XEvent xev;
    memset(&xev, 0, sizeof xev);
    XGenericEventCookie *__single c = mw_event_cookie(&xev);
    c->type = GenericEvent;
    c->extension = MW_XI_OPCODE;
    c->evtype = evtype;
    c->data = mw_event_cookie_data(e);
    mw_put_event(d, &xev);

    if (MW_TRACE())
        fprintf(stderr, "MW: XI crossing evtype=%d mode=%d detail=%d win=0x%lx\n",
                evtype, mode, detail, (unsigned long)target);
}
