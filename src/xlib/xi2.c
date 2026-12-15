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
#define MW_XI_QUERY_VERSION   47
#define MW_XI_QUERY_DEVICE    48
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
static void put16(unsigned char *p, int off, unsigned v)
{__unsafe {  unsigned short x = (unsigned short)v; mw_memcpy(((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)(p)) + (off)))), &x, 2);  }}
static void put32(unsigned char *p, int off, unsigned v)
{__unsafe {  unsigned int x = v; mw_memcpy(((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)(p)) + (off)))), &x, 4);  }}

/* A device in the synthetic set.  kind: 1 pointer, 2 keyboard, 3 touch. */
struct xi_dev {
    int id, use, attach, kind;
    const char *_Unchecked _Nullable name;
};

/* A growable wire buffer for one XIQueryDevice reply. */
struct xibuf { unsigned char *_Unchecked _Nullable p; size_t len, cap; bool oom; };

static void xb_reserve(struct xibuf *b, size_t n)
{__unsafe { 
    if (b->oom) return;
    if (n > SIZE_MAX - b->len || !MW_GROW(b->p, b->cap, b->len + n))
        b->oom = true;
 }}
static void xb_u8(struct xibuf *b, unsigned v)
{__unsafe {  xb_reserve(b, 1); if (!b->oom && b->p) ((unsigned char *__unsafe_indexable)(b->p))[b->len++] = (unsigned char)v;  }}
static void xb_u16(struct xibuf *b, unsigned v)
{__unsafe { 
    xb_reserve(b, 2);
    if (b->oom || !b->p) return;
    ((unsigned char *__unsafe_indexable)(b->p))[b->len++] = (unsigned char)v;
    ((unsigned char *__unsafe_indexable)(b->p))[b->len++] = (unsigned char)(v >> 8);
 }}
static void xb_u32(struct xibuf *b, unsigned v)
{__unsafe { 
    xb_reserve(b, 4);
    if (b->oom || !b->p) return;
    for (int i = 0; i < 4; i++) ((unsigned char *__unsafe_indexable)(b->p))[b->len++] = (unsigned char)(v >> (8 * i));
 }}
static void xb_bytes(struct xibuf *b, const void *d, size_t n)
{__unsafe {  xb_reserve(b, n); if (b->oom || !b->p) return; mw_memcpy(((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)(b->p)) + (b->len)))), d, n); b->len += n;  }}
/* FP3232: a 32.32 fixed-point value (integral int32, fractional uint32). */
static void xb_fp3232(struct xibuf *b, double v)
{__unsafe { 
    int32_t in = (int32_t)v;
    uint32_t fr = (uint32_t)((v - (double)in) * 4294967296.0);
    xb_u32(b, (unsigned)in);
    xb_u32(b, fr);
 }}

/* One class struct.  `length` fields are in 4-byte units. */
static void add_valuator(struct xibuf *b, int devid, int number,
                         double min, double max, int mode)
{__unsafe { 
    xb_u16(b, MW_XI_VALUATOR_CLASS); xb_u16(b, 11);
    xb_u16(b, devid); xb_u16(b, number);
    xb_u32(b, 0);                       /* label atom */
    xb_fp3232(b, min); xb_fp3232(b, max); xb_fp3232(b, 0.0);
    xb_u32(b, 0);                       /* resolution */
    xb_u16(b, mode); xb_u16(b, 0);      /* mode + pad */
 }}

static void add_buttons(struct xibuf *b, int devid, int nbuttons)
{__unsafe { 
    int maskbytes = ((nbuttons + 7) / 8 + 3) & ~3;
    xb_u16(b, MW_XI_BUTTON_CLASS); xb_u16(b, (unsigned)(8 + maskbytes + 4 * nbuttons) / 4);
    xb_u16(b, devid); xb_u16(b, nbuttons);
    for (int i = 0; i < maskbytes; i++) xb_u8(b, 0);   /* current button state */
    for (int i = 0; i < nbuttons; i++) xb_u32(b, 0);   /* labels */
 }}

static void add_keys(struct xibuf *b, int devid, int first, int last)
{__unsafe { 
    int n = last - first + 1;
    xb_u16(b, MW_XI_KEY_CLASS); xb_u16(b, (unsigned)(8 + 4 * n) / 4);
    xb_u16(b, devid); xb_u16(b, n);
    for (int k = first; k <= last; k++) xb_u32(b, (unsigned)k);
 }}

static void add_touch(struct xibuf *b, int devid, int ntouch)
{__unsafe { 
    xb_u16(b, MW_XI_TOUCH_CLASS); xb_u16(b, 2);
    xb_u16(b, devid); xb_u8(b, MW_XI_DIRECT_TOUCH); xb_u8(b, ntouch);
 }}

static void add_device(struct xibuf *b, int id, int use, int attach,
                       const char *name, int nclasses)
{__unsafe { 
    int nl = (int)strlen(name);
    xb_u16(b, id); xb_u16(b, use); xb_u16(b, attach);
    xb_u16(b, nclasses); xb_u16(b, nl); xb_u8(b, 1); xb_u8(b, 0);
    xb_bytes(b, (const void *)mw_cstr(name), (size_t)nl);
    for (int i = nl; (i & 3); i++) xb_u8(b, 0);
 }}

/* The device set reflects the Wayland seat: the pointer/keyboard pair is
 * always there, and a touch device appears only when the seat advertises the
 * touch capability.  Classes give clients the axes/buttons/keys they expect. */
static void build_device_info(Display *d, int filter, int *count, size_t *len)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    int have_touch = (dp->seat_caps & WL_SEAT_CAPABILITY_TOUCH) != 0;
    int sw = MWSCR(d)->width > 0 ? MWSCR(d)->width : 1024;
    int sh = MWSCR(d)->height > 0 ? MWSCR(d)->height : 768;

    struct xi_dev devs[6];
    int nd = 0;
    ((struct xi_dev *__unsafe_indexable)(devs))[nd++] = (struct xi_dev){2, MW_XI_MASTER_POINTER, 3, 1, "Virtual core pointer"};
    ((struct xi_dev *__unsafe_indexable)(devs))[nd++] = (struct xi_dev){3, MW_XI_MASTER_KEYBOARD, 2, 2, "Virtual core keyboard"};
    ((struct xi_dev *__unsafe_indexable)(devs))[nd++] = (struct xi_dev){4, MW_XI_SLAVE_POINTER, 2, 1, "Virtual core XTEST pointer"};
    ((struct xi_dev *__unsafe_indexable)(devs))[nd++] = (struct xi_dev){5, MW_XI_SLAVE_KEYBOARD, 3, 2, "Virtual core XTEST keyboard"};
    if (have_touch)
        ((struct xi_dev *__unsafe_indexable)(devs))[nd++] = (struct xi_dev){MW_XI_TOUCH_ID, MW_XI_SLAVE_POINTER, 2, 3, "Wayland touch"};

    struct xibuf b = {0};
    int n = 0;
    for (int i = 0; i < nd; i++) {
        if (filter && ((struct xi_dev *__unsafe_indexable)(devs))[i].id != filter) continue;
        int nclasses = ((struct xi_dev *__unsafe_indexable)(devs))[i].kind == 1 ? 5 : ((struct xi_dev *__unsafe_indexable)(devs))[i].kind == 2 ? 1 : 3;
        add_device(&b, ((struct xi_dev *__unsafe_indexable)(devs))[i].id, ((struct xi_dev *__unsafe_indexable)(devs))[i].use, ((struct xi_dev *__unsafe_indexable)(devs))[i].attach, ((struct xi_dev *__unsafe_indexable)(devs))[i].name, nclasses);
        switch (((struct xi_dev *__unsafe_indexable)(devs))[i].kind) {
        case 1:  /* pointer: two absolute axes, two scroll axes, three buttons */
            add_valuator(&b, ((struct xi_dev *__unsafe_indexable)(devs))[i].id, 0, 0, sw, MW_XI_MODE_ABSOLUTE);
            add_valuator(&b, ((struct xi_dev *__unsafe_indexable)(devs))[i].id, 1, 0, sh, MW_XI_MODE_ABSOLUTE);
            add_valuator(&b, ((struct xi_dev *__unsafe_indexable)(devs))[i].id, 2, -1, 1, MW_XI_MODE_RELATIVE);  /* hscroll */
            add_valuator(&b, ((struct xi_dev *__unsafe_indexable)(devs))[i].id, 3, -1, 1, MW_XI_MODE_RELATIVE);  /* vscroll */
            add_buttons(&b, ((struct xi_dev *__unsafe_indexable)(devs))[i].id, 3);
            break;
        case 2:  /* keyboard */
            add_keys(&b, ((struct xi_dev *__unsafe_indexable)(devs))[i].id, 8, 255);
            break;
        default: /* touch: direct mode, normalised x/y */
            add_touch(&b, ((struct xi_dev *__unsafe_indexable)(devs))[i].id, 10);
            add_valuator(&b, ((struct xi_dev *__unsafe_indexable)(devs))[i].id, 0, 0, 1, MW_XI_MODE_ABSOLUTE);
            add_valuator(&b, ((struct xi_dev *__unsafe_indexable)(devs))[i].id, 1, 0, 1, MW_XI_MODE_ABSOLUTE);
            break;
        }
        n++;
    }
    if (b.oom) {
        free(b.p);
        b.p = NULL;
        b.len = 0;
        n = 0;
    }
    *count = n;
    *len = b.len;
    free(dp->xi2_data);
    dp->xi2_data = b.p;
    dp->xi2_data_len = b.len;
    dp->xi2_data_off = 0;
 }}

static MwXiSelect *xi_select_find(Display *d, Window win, bool create);

int mw_xi2_reply(Display *d, void *repbuf)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    unsigned char *__single req = ((unsigned char *__single)(dp->xi2_req));
    if (!req || dp->xi2_req_len < 4 || ((unsigned char *__unsafe_indexable)(req))[0] != MW_XI_OPCODE) return False;
    int req_len = dp->xi2_req_len;
    unsigned char *__single rep = ((unsigned char *__single)(repbuf));
    mw_memset(rep, 0, 32);
    unsigned minor = ((unsigned char *__unsafe_indexable)(req))[1];
    ((unsigned char *__unsafe_indexable)(rep))[0] = 1;              /* X_Reply */
    ((unsigned char *__unsafe_indexable)(rep))[1] = (unsigned char)minor;
    dp->xi2_req = NULL;      /* answered */
    if (MW_TRACE())
        fprintf(stderr, "MW: XI2 request minor=%u -> reply\n", minor);

    switch (minor) {
    case MW_XI_GET_EXT_VERSION:      /* legacy XInput version query */
        put16(rep, 8, 2);            /* major_version */
        put16(rep, 10, 4);           /* minor_version */
        ((unsigned char *__unsafe_indexable)(rep))[12] = 1;                 /* present */
        return True;
    case MW_XI_QUERY_VERSION:
        put16(rep, 8, 2);
        put16(rep, 10, 4);
        return True;
    case MW_XI_QUERY_DEVICE: {
        /* xXIQueryDeviceReq: reqType, ReqType, length, then deviceid. */
        int filter = req_len >= 8 ? ((int)((unsigned char *__unsafe_indexable)(req))[4] | ((int)((unsigned char *__unsafe_indexable)(req))[5] << 8)) : 0;
        int count = 0; size_t len = 0;
        build_device_info(d, filter, &count, &len);
        if (MW_TRACE())
            fprintf(stderr, "MW: XIQueryDevice filter=%d -> %d devices, %zu bytes\n",
                    filter, count, len);
        put16(rep, 8, count);                 /* num_devices */
        put32(rep, 4, (unsigned)(len / 4));   /* reply length */
        return True;
    }
    case MW_XI_LIST_PROPERTIES:
        put16(rep, 8, 0);                     /* num_properties */
        put32(rep, 4, 0);
        return True;
    case MW_XI_GET_PROPERTY:
        put32(rep, 4, 0);                     /* no such property */
        return True;
    case MW_XI_GET_SELECTED_EVENTS: {
        uint32_t w32 = 0;
        if (req_len >= 8)
            mw_memcpy(&w32, ((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)(req)) + (4)))), 4);    /* a CARD32 on the wire; Window is 64-bit */
        Window win = w32;
        MwXiSelect *__single s = ((MwXiSelect *__single)(xi_select_find(d, win, false)));
        int any = 0;
        if (s) for (int i = 0; i < 4; i++) if (((uint32_t *__unsafe_indexable)(s->mask))[i]) any = 1;
        if (dp->xi2_data) { free(dp->xi2_data); dp->xi2_data = NULL; }
        if (!any) {
            put16(rep, 8, 0);
            put32(rep, 4, 0);
            return True;
        }
        /* One mask over all devices (deviceid 0), 128 bits = 16 bytes.  The
         * request layer merges XISelectEvents' per-device masks, so a single
         * union is all we can report back. */
        unsigned char buf[20];
        ((unsigned char *__unsafe_indexable)(buf))[0] = 0; ((unsigned char *__unsafe_indexable)(buf))[1] = 0;              /* deviceid = XIAllDevices */
        ((unsigned char *__unsafe_indexable)(buf))[2] = 4; ((unsigned char *__unsafe_indexable)(buf))[3] = 0;              /* mask_len, in 4-byte words (16 bytes) */
        mw_memcpy(((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)(buf)) + (4)))), s->mask, 16);
        dp->xi2_data = malloc(sizeof buf);
        if (dp->xi2_data) {
            mw_memcpy(dp->xi2_data, buf, sizeof buf);
            dp->xi2_data_len = sizeof buf;
            dp->xi2_data_off = 0;
        }
        put16(rep, 8, 1);                    /* num_masks */
        put32(rep, 4, (unsigned)(sizeof buf / 4));
        return True;
    }
    default:
        return True;                          /* empty reply, no data */
    }
 }}

/* Serve the variable-length payload of a synthesised reply.  Returns -1 when
 * the pending data is not ours, so the caller can fall back. */
int mw_xi2_read(Display *d, char *data, size_t size)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    if (!dp->xi2_data) return -1;
    size_t avail = dp->xi2_data_len - dp->xi2_data_off;
    size_t n = size < avail ? size : avail;
    if (n) mw_memcpy(data, ((unsigned char *)mw_forge((( (unsigned char *__unsafe_indexable)(dp->xi2_data)) + (dp->xi2_data_off)))), n);
    if (n < size) mw_memset(((char *)mw_forge((( (char *__unsafe_indexable)(data)) + (n)))), 0, size - n);
    dp->xi2_data_off += n;
    if (dp->xi2_data_off >= dp->xi2_data_len) {
        free(dp->xi2_data);
        dp->xi2_data = NULL;
        dp->xi2_data_len = dp->xi2_data_off = 0;
    }
    return (int)size;
 }}

void mw_xi2_forget_request(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    dp->xi2_req = NULL;
    if (dp->xi2_data) {
        free(dp->xi2_data);
        dp->xi2_data = NULL;
        dp->xi2_data_len = dp->xi2_data_off = 0;
    }
 }}

/* --------------------------------------------------- events / selection */

int mw_xi2_touch_device(Display *d)
{__unsafe { 
    return (MWD(d)->seat_caps & WL_SEAT_CAPABILITY_TOUCH) ? MW_XI_TOUCH_ID : 0;
 }}

void mw_xi2_window_gone(Display *d, Window w)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwXiSelect **__single pp = ((MwXiSelect **__single)(&dp->xi_selects));
    while (*pp) {
        if ((*pp)->win == w) {
            MwXiSelect *__single dead = ((MwXiSelect *__single)(*pp));
            *pp = dead->next;
            free(dead);
            return;
        }
        pp = &(*pp)->next;
    }
 }}

void mw_xi2_fini(Display *d)
{__unsafe { 
    XDisplayImpl *__single dp = ((XDisplayImpl *__single)(MWD(d)));
    MwXiSelect *__single s = ((MwXiSelect *__single)(dp->xi_selects));
    while (s) { MwXiSelect *__single n = ((MwXiSelect *__single)(s->next)); free(s); s = n; }
    dp->xi_selects = NULL;
 }}

static MwXiSelect *xi_select_find(Display *d, Window win, bool create)
{__unsafe { 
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
 }}

/* XISelectEvents (minor 46): store the union of the requested event masks.  We
 * do not distinguish devices; touch is what matters here. */
void mw_xi2_request(Display *d, const unsigned char *req, size_t len)
{__unsafe { 
    if (len < 4 || ((const unsigned char *__unsafe_indexable)(req))[0] != MW_XI_OPCODE) return;
    if (((const unsigned char *__unsafe_indexable)(req))[1] != 46 /* X_XISelectEvents */) return;
    if (len < 12) return;

    uint32_t w32;
    unsigned short num;
    mw_memcpy(&w32, ((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)(req)) + (4)))), 4);            /* a CARD32 on the wire; Window is 64-bit */
    mw_memcpy(&num, ((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)(req)) + (8)))), 2);
    Window win = w32;

    MwXiSelect *__single s = ((MwXiSelect *__single)(xi_select_find(d, win, true)));
    if (!s) return;
    mw_memset(s->mask, 0, sizeof s->mask);

    size_t off = 12;
    for (unsigned i = 0; i < num && off + 4 <= len; i++) {
        unsigned short mwords;
        mw_memcpy(&mwords, ((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)(((const unsigned char *)mw_forge((( (const unsigned char *__unsafe_indexable)(req)) + (off)))))) + (2)))), 2);
        off += 4;
        size_t bytes = (size_t)mwords * 4;
        if (off + bytes > len) break;
        for (size_t b = 0; b < bytes; b++) {
            for (int k = 0; k < 8; k++) {
                if (!(((const unsigned char *__unsafe_indexable)(req))[off + b] & (1 << k))) continue;
                unsigned ev = (unsigned)b * 8 + (unsigned)k;
                if (ev < 128) ((uint32_t *__unsafe_indexable)(s->mask))[ev / 32] |= 1u << (ev % 32);
            }
        }
        off += bytes;
    }
    if (MW_TRACE())
        fprintf(stderr, "MW: XISelectEvents win=0x%lx masks=%u now=%08x\n",
                (unsigned long)win, num, ((uint32_t *__unsafe_indexable)(s->mask))[0]);
 }}

static bool xi_mask_has(const MwXiSelect *s, int evtype)
{__unsafe { 
    if (!s || evtype < 0 || evtype >= 128) return false;
    return (((const uint32_t *__unsafe_indexable)(s->mask))[evtype / 32] >> (evtype % 32)) & 1u;
 }}

bool mw_xi2_selected(Display *d, Window win, int evtype)
{__unsafe { 
    return xi_mask_has(xi_select_find(d, win, false), evtype);
 }}

/* The window that selected `evtype`, searching from `win` up through its
 * ancestors (XI2 events propagate up the hierarchy). */
static Window xi_event_target(Display *d, Window win, int evtype)
{__unsafe { 
    for (MwWindow *__single w = ((MwWindow *__single)(mw_window(d, win))); w; w = w->parent)
        if (xi_mask_has(xi_select_find(d, w->id, false), evtype))
            return w->id;
    return None;
 }}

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
 * window-relative. */
void mw_xi2_event(Display *d, Window win, int evtype, int detail,
                  int deviceid, int sourceid, double x, double y, Time time)
{__unsafe { 
    Window target = xi_event_target(d, win, evtype);
    if (target == None) return;

    struct mw_xi_dev_event *__single e = ((struct mw_xi_dev_event *__single)(calloc(1, sizeof *e)));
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
    ((unsigned char *__unsafe_indexable)(e->valuator_mask))[0] = 0x3;            /* valuators 0 (x) and 1 (y) */
    ev->valuators.values = e->valuator_values;
    ((double *__unsafe_indexable)(e->valuator_values))[0] = x;
    ((double *__unsafe_indexable)(e->valuator_values))[1] = y;
    mw_memset(&ev->mods, 0, sizeof ev->mods);
    mw_memset(&ev->group, 0, sizeof ev->group);

    XEvent xev;
    mw_memset(&xev, 0, sizeof xev);
    XGenericEventCookie *__single c = ((XGenericEventCookie *__single)(&xev.xcookie));
    c->type = GenericEvent;
    c->extension = MW_XI_OPCODE;
    c->evtype = evtype;
    c->data = e;
    mw_put_event(d, &xev);

    if (MW_TRACE())
        fprintf(stderr, "MW: XI event evtype=%d detail=%d win=0x%lx (%.0f,%.0f)\n",
                evtype, detail, (unsigned long)target, x, y);
 }}

void mw_xi2_touch(Display *d, Window win, int evtype, int touchid, int deviceid,
                  int sourceid, double x, double y, Time time)
{__unsafe { 
    mw_xi2_event(d, win, evtype, touchid, deviceid, sourceid, x, y, time);
 }}

/* XI_Enter/Leave/FocusIn/FocusOut use xXIEnterEvent (an XIEnterEvent cookie),
 * not the device-event layout. */
void mw_xi2_crossing(Display *d, Window win, int evtype, int mode, int detail,
                     int deviceid, int sourceid, int focus, double x, double y,
                     Time time)
{__unsafe { 
    Window target = xi_event_target(d, win, evtype);
    if (target == None) return;

    struct { XIEnterEvent ev; unsigned char bm[4]; } *e = calloc(1, sizeof *e);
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
    mw_memset(&ev->mods, 0, sizeof ev->mods);
    mw_memset(&ev->group, 0, sizeof ev->group);

    XEvent xev;
    mw_memset(&xev, 0, sizeof xev);
    XGenericEventCookie *__single c = ((XGenericEventCookie *__single)(&xev.xcookie));
    c->type = GenericEvent;
    c->extension = MW_XI_OPCODE;
    c->evtype = evtype;
    c->data = e;
    mw_put_event(d, &xev);

    if (MW_TRACE())
        fprintf(stderr, "MW: XI crossing evtype=%d mode=%d detail=%d win=0x%lx\n",
                evtype, mode, detail, (unsigned long)target);
 }}
