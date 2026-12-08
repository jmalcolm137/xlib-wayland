/* trace.h — debug trace flags, read from the environment once (util.c) so
 * hot paths never scan environ.  Included by internal.h, and directly by the
 * few libX11 sources that do not include it (region.c, raster_cairo.c).
 *
 *   MW_TRACE         general tracing
 *   MW_TRACE_RENDER  Render request decoding
 *   MW_TRACE_REGION  region operations
 *   MW_DND_TRACE     drag-and-drop and the selection broker (also on with MW_TRACE)
 *   MW_DUMP          dump frames as PNGs (ignored in setuid/setgid clients)
 *   MW_RENDER=0      disable the Render extension */
#ifndef MW_TRACE_H
#define MW_TRACE_H

#define MW_TF_TRACE     (1u << 0)
#define MW_TF_RENDER    (1u << 1)
#define MW_TF_DUMP      (1u << 2)
#define MW_TF_NO_RENDER (1u << 3)
#define MW_TF_REGION    (1u << 4)
#define MW_TF_DND       (1u << 5)

unsigned int mw_trace_flags(void);

#define MW_TRACE()        ((mw_trace_flags() & MW_TF_TRACE) != 0)
#define MW_TRACE_RENDER() ((mw_trace_flags() & MW_TF_RENDER) != 0)
#define MW_TRACE_DUMP()   ((mw_trace_flags() & MW_TF_DUMP) != 0)
#define MW_TRACE_REGION() ((mw_trace_flags() & MW_TF_REGION) != 0)
#define MW_TRACE_DND()    ((mw_trace_flags() & (MW_TF_TRACE | MW_TF_DND)) != 0)

#endif
