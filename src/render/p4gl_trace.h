/* Count the sync calls made outside the render thread's command dispatcher. */
#ifndef P4GL_TRACE_H
#define P4GL_TRACE_H
#ifdef P3_GL_TRACE
/* Game-thread counters travel with the last chunk. Only the render thread
 * writes the sync counters below. */
typedef struct P4GlUploadCounts {
    unsigned skinned, clean, paletteWrites, paletteBytes, rasters, reused, avoidedBytes;
} P4GlUploadCounts;
extern P4GlUploadCounts p4gl_upload_counts;
#define P4GL_COUNT(field, value) (p4gl_upload_counts.field += (unsigned)(value))
enum { P4GL_FINISH, P4GL_FENCE, P4GL_WAIT, P4GL_DELETE_SYNC, P4GL_SYNC_COUNT };
extern unsigned p4gl_trace_sync[P4GL_SYNC_COUNT];
#define P4GL_SYNC(kind, call) (++p4gl_trace_sync[kind], (call))
#else
#define P4GL_COUNT(field, value) ((void)0)
#define P4GL_SYNC(kind, call) (call)
#endif
#endif
