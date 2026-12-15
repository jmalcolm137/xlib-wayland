/* layout.c — compile-time check that XDisplayImpl mirrors libX11's private
 * struct _XDisplay.  Xlib.h macros (ConnectionNumber, QLength, ...) and
 * libraries built against Xlibint.h (libXrender, libXi, libXext) read these
 * fields at libX11's offsets, so a mismatch is silent memory corruption.
 * This file contains no code; it only fails the build if the layout drifts
 * from the installed headers. */
#include "mw_safe.h"
#include "internal.h"

#include <stddef.h>

/* Xlibint.h defines a struct _XGC of its own; ours is in internal.h. */
#define _XDisplay _XlibintDisplay
#define _XGC _XlibintGC
#include <X11/Xlibint.h>
#undef _XGC
#undef _XDisplay

#define SAME(ours, theirs)                                                  \
    _Static_assert(offsetof(XDisplayImpl, ours) ==                          \
                       offsetof(struct _XlibintDisplay, theirs) &&                \
                   sizeof(((XDisplayImpl *)0)->ours) ==                     \
                       sizeof(((struct _XlibintDisplay *)0)->theirs),             \
                   "XDisplayImpl." #ours " does not match _XlibintDisplay." #theirs)

SAME(ext_data, ext_data);
SAME(private1, free_funcs);
SAME(fd, fd);
SAME(private2, conn_checker);
SAME(proto_major_version, proto_major_version);
SAME(proto_minor_version, proto_minor_version);
SAME(vendor, vendor);
SAME(private3, resource_base);
SAME(private4, resource_mask);
SAME(private5, resource_id);
SAME(private6, resource_shift);
SAME(resource_alloc, resource_alloc);
SAME(byte_order, byte_order);
SAME(bitmap_unit, bitmap_unit);
SAME(bitmap_pad, bitmap_pad);
SAME(bitmap_bit_order, bitmap_bit_order);
SAME(nformats, nformats);
SAME(pixmap_format, pixmap_format);
SAME(private8, vnumber);
SAME(release, release);
SAME(private9, head);
SAME(private10, tail);
SAME(qlen, qlen);
SAME(last_request_read, last_request_read);
SAME(request, request);
SAME(last_req, last_req);
SAME(buffer, buffer);
SAME(bufptr, bufptr);
SAME(bufmax, bufmax);
SAME(max_request_size, max_request_size);
SAME(db, db);
SAME(synchandler, synchandler);
SAME(display_name, display_name);
SAME(default_screen, default_screen);
SAME(nscreens, nscreens);
SAME(screens, screens);
SAME(motion_buffer, motion_buffer);
SAME(private16, flags);
SAME(min_keycode, min_keycode);
SAME(max_keycode, max_keycode);
SAME(private17, keysyms);
SAME(private18, modifiermap);
SAME(private19, keysyms_per_keycode);
SAME(xdefaults, xdefaults);
SAME(scratch_buffer, scratch_buffer);
SAME(scratch_length, scratch_length);
SAME(ext_number, ext_number);
SAME(ext_procs, ext_procs);
SAME(event_vec, event_vec);
SAME(wire_vec, wire_vec);
SAME(lock_meaning, lock_meaning);
SAME(lock, lock);
SAME(async_handlers, async_handlers);
SAME(bigreq_size, bigreq_size);
SAME(lock_fns, lock_fns);
SAME(idlist_alloc, idlist_alloc);
