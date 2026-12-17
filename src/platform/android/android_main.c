/* Android entry: SDL's activity (org.libsdl.app.SDLActivity, subclassed by io.github.raikaru.orpheus.OrpheusActivity) loads libmain.so and calls SDL_main on its
 * own thread. The game runs on a thread of this process with a 16 MB stack (the Java thread's is 1 MB, the Linux build's main stack 8 MB), and this
 * thread waits for it. Android discards stderr, so the game's stderr goes through a pipe to logcat (tag "orpheus") and, when P4PC_LOG_FILE names a
 * file, to that file instead (P4PC_LOGCAT=1 for both): the run scripts read boot.log from the app's files directory.
 *
 * The Java side (android/app/src/main/java/io/github/raikaru/orpheus) sets the environment before this runs: P4PC_ISO and P4PC_ELF as `fd:N` descriptors from the
 * document picker (src/platform/os p4_os_fopen_rb), P4PC_SAVE_DIR in the app's storage, and any P4PC_* test variables from the launch intent. */
#define _FILE_OFFSET_BITS 64
#include <dirent.h>
#include "p4pc/game_profile.h"
#include <jni.h>
#include <stdint.h>
#include <time.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/resource.h>
#include <unistd.h>

#include <android/log.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_messagebox.h>
#include <SDL3/SDL_system.h>

#include "disc_check.h"
#include "iso9660.h"
#include "p4pc/guest.h"
#include "p4pc/os.h"
#include "../pad/pad_sdl.h"
#include "../config/p4cfg.h"
#include "../config/p4iso.h"
#include "../diag/p4diag.h"

/* Java's UI thread queues writes; p4cfg is owned by the game thread. */
static pthread_mutex_t pad_layout_mutex = PTHREAD_MUTEX_INITIALIZER;
static char pad_layout_pending[600];
static int pad_layout_dirty;

JNIEXPORT void JNICALL Java_io_github_raikaru_orpheus_OrpheusActivity_nativeSavePadLayout(JNIEnv *env, jclass cls, jstring value)
{
    (void)cls;
    const char *text = (*env)->GetStringUTFChars(env, value, NULL);
    if (!text) return;
    pthread_mutex_lock(&pad_layout_mutex);
    snprintf(pad_layout_pending, sizeof pad_layout_pending, "%s", text);
    pad_layout_dirty = 1;
    pthread_mutex_unlock(&pad_layout_mutex);
    (*env)->ReleaseStringUTFChars(env, value, text);
}

void p4_android_pad_layout_pump(void)
{
    static int loaded;
    char pending[600];
    int dirty;
    pthread_mutex_lock(&pad_layout_mutex);
    dirty = pad_layout_dirty;
    if (dirty) {
        memcpy(pending, pad_layout_pending, sizeof pending);
        pad_layout_dirty = 0;
    }
    pthread_mutex_unlock(&pad_layout_mutex);
    if (dirty && p4cfg_set_str("input.touch_layout", pending) != 0)
        fputs("orpheus: cannot save touch layout\n", stderr);
    if (loaded) return;
    JNIEnv *env = SDL_GetAndroidJNIEnv();
    if (!env || (*env)->PushLocalFrame(env, 4) < 0) return;
    jobject activity = SDL_GetAndroidActivity();
    jclass cls = activity ? (*env)->GetObjectClass(env, activity) : NULL;
    jmethodID method = cls ? (*env)->GetMethodID(env, cls, "loadPadLayout", "(Ljava/lang/String;)V") : NULL;
    const char *text = p4cfg_str("input.touch_layout", "");
    jstring value = method ? (*env)->NewStringUTF(env, text) : NULL;
    if (value) {
        (*env)->CallVoidMethod(env, activity, method, value);
        if (!(*env)->ExceptionCheck(env)) loaded = 1;
    }
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    (*env)->PopLocalFrame(env, NULL);
}

/* One line into the game's log: the touch pad's decisions (OrpheusActivity.padLog), which the Java side has no log file of its own for. */
JNIEXPORT void JNICALL Java_io_github_raikaru_orpheus_OrpheusActivity_nativeLog(JNIEnv *env, jclass cls, jstring line)
{
    (void)cls;
    const char *text = line ? (*env)->GetStringUTFChars(env, line, NULL) : NULL;
    if (!text) return;
    fprintf(stderr, "%s\n", text);
    (*env)->ReleaseStringUTFChars(env, line, text);
}

/* The in-game Config row "Touch controls" (input.touch_pad: auto, on, off): the pad shows or hides at once. */
void p4_android_set_touch_pad(const char *mode)
{
    JNIEnv *env = SDL_GetAndroidJNIEnv();
    if (!env || (*env)->PushLocalFrame(env, 4) < 0) return;
    jobject activity = SDL_GetAndroidActivity();
    jclass cls = activity ? (*env)->GetObjectClass(env, activity) : NULL;
    jmethodID method = cls ? (*env)->GetMethodID(env, cls, "setTouchPad", "(Ljava/lang/String;)V") : NULL;
    jstring value = method ? (*env)->NewStringUTF(env, mode) : NULL;
    if (value) (*env)->CallVoidMethod(env, activity, method, value);
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    (*env)->PopLocalFrame(env, NULL);
}

void p4_android_edit_pad_layout(void)
{
    JNIEnv *env = SDL_GetAndroidJNIEnv();
    if (!env || (*env)->PushLocalFrame(env, 3) < 0) return;
    jobject activity = SDL_GetAndroidActivity();
    jclass cls = activity ? (*env)->GetObjectClass(env, activity) : NULL;
    jmethodID method = cls ? (*env)->GetMethodID(env, cls, "editPadLayout", "()V") : NULL;
    if (method) (*env)->CallVoidMethod(env, activity, method);
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    (*env)->PopLocalFrame(env, NULL);
}

int p4pc_main(int argc, char **argv);

JNIEXPORT void JNICALL Java_io_github_raikaru_orpheus_OrpheusActivity_nativeSetEnv(JNIEnv *env, jclass cls, jstring name, jstring value) {
    const char *n = (*env)->GetStringUTFChars(env, name, NULL);
    const char *v = (*env)->GetStringUTFChars(env, value, NULL);

    (void)cls;
    if (n != NULL && v != NULL) {
        setenv(n, v, 1);
    }
    if (n != NULL) (*env)->ReleaseStringUTFChars(env, name, n);
    if (v != NULL) (*env)->ReleaseStringUTFChars(env, value, v);
}
/* The touch pad's analog stick: PadOverlay's thumb offset, read by pad_sdl.c on the game thread. */
JNIEXPORT void JNICALL Java_io_github_raikaru_orpheus_OrpheusActivity_nativeTouchStick(JNIEnv *env, jclass cls, jfloat x, jfloat y)
{
    (void)env;
    (void)cls;
    p4pc_pad_touch_stick(x, y);
}
int p4_android_prepare_restart(void)
{
    JNIEnv *env = SDL_GetAndroidJNIEnv();
    if (!env) return -1;
    if ((*env)->PushLocalFrame(env, 4) < 0) goto failed;
    jobject activity = SDL_GetAndroidActivity();
    if (!activity) goto pop_failed;
    jclass cls = (*env)->GetObjectClass(env, activity);
    if (!cls) goto pop_failed;
    jmethodID method = (*env)->GetMethodID(env, cls, "prepareRestart", "()Z");
    if (!method) goto pop_failed;
    jboolean accepted = (*env)->CallBooleanMethod(env, activity, method);
    if ((*env)->ExceptionCheck(env) || !accepted) goto pop_failed;
    (*env)->PopLocalFrame(env, NULL);
    return 0;
pop_failed:
    (*env)->PopLocalFrame(env, NULL);
failed:
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionDescribe(env);
        (*env)->ExceptionClear(env);
    }
    fputs("orpheus restart: Android helper handoff failed\n", stderr);
    return -1;
}

/* Every exit() of the process, the game's own (a gate's reference compare exits 0 or 1; the window close exits 0) included: libmain is linked with
 * -Wl,--wrap=exit, so the status reaches the log, where Izanagi's android_prog.py reads it (a process has no other way to report it to adb). */
extern void __real_exit(int status) __attribute__((noreturn));
extern void *__dso_handle; /* this library's own (crtbegin_so): what its atexit() calls were registered under */
extern void __cxa_finalize(void *dso_handle);

/* The end of the process runs this library's exit handlers (the renderer's, the logs', the audio hash) and then leaves with _exit: the static destructors of the other
 * libraries are not run. exit() runs them all, the system's and the GPU driver's included, while the Java UI thread, the driver's own threads and ours are still alive, and a
 * thread that calls into a library after its destructors ran gets "FORTIFY: pthread_mutex_lock called on a destroyed mutex" and an abort (Qualcomm's gralloc keeps a static
 * std::mutex in AdrenoMemInfo::GetInstance, which every buffer query takes): a clean exit became a SIGABRT inside a vendor library, with the reason for leaving lost in
 * the report (Raikaru/Orpheus#1, a Snapdragon 8 Gen 2). P4PC_ANDROID_EXIT=libc leaves through exit() as before. */
__attribute__((noreturn)) void __wrap_exit(int status) {
    const char *how = getenv("P4PC_ANDROID_EXIT");
    char note[96];

    snprintf(note, sizeof note, "exit(%d) was called by thread %ld: the process is leaving", status, (long)syscall(SYS_gettid));
    p4_os_crash_detail_set(P4_OS_CRASH_EXIT, note); /* a fault from here on is reported as one of the exit */
    p4diag_shutdown(); /* the summary and the clean-exit line: the logger thread has only a moment after the status line */
    fprintf(stderr, "orpheus: exited with status %d\n", status);
    fflush(NULL);
    usleep(300000); /* the logger thread copies the pipe: give it the last lines */
    if (how != NULL && strcmp(how, "libc") == 0) __real_exit(status);
    __cxa_finalize(&__dso_handle);
    fflush(NULL); /* a handler may have written */
    _exit(status);
}

static int sLogPipe[2] = {-1, -1};

static void *log_thread(void *arg) {
    char buf[8192], line[1024];
    size_t n = 0;
    ssize_t got;
    FILE *file = NULL;
    const char *path = getenv("P4PC_LOG_FILE");
    const char *lc = getenv("P4PC_LOGCAT");
    /* logcat is the log of a hand run; a test run (P4PC_LOG_FILE set) reads boot.log, and a game that prints thousands of lines a second must not
     * wait for logcat's daemon (it was most of a gate's time) */
    const int logcat = path == NULL || path[0] == '\0' || (lc != NULL && lc[0] != '\0' && lc[0] != '0');

    (void)arg;
    if (path != NULL && path[0] != '\0') {
        /* A player's boot.log keeps the previous run as boot.prev.log (boot.unclean.log when that run did not end by itself): the launcher exports them. */
        if (p4cfg_player_run()) (void)p4iso_rotate_log(path);
        file = fopen(path, "w");
    }
    while ((got = read(sLogPipe[0], buf, sizeof buf)) > 0) {
        if (file != NULL) {
            fwrite(buf, 1, (size_t)got, file);
            fflush(file);
        }
        for (ssize_t i = 0; logcat && i < got; i++) {
            if (buf[i] == '\n' || n == sizeof line - 1) {
                line[n] = '\0';
                __android_log_write(ANDROID_LOG_INFO, "orpheus", line);
                n = 0;
                if (buf[i] == '\n') continue;
            }
            line[n++] = buf[i];
        }
    }
    return NULL;
}

/* The game executable is on the disc (the retail executable at the root): copy it to the app's files directory so the loader can read it as a file. */
typedef struct {
    long long offset;
    long long size;
} ElfLoc;

static void find_elf(void *ctx, const char *path, long long offset, long long size) {
    if (strcmp(path, P4_GAME_ELF) == 0) {
        ElfLoc *loc = ctx;
        loc->offset = offset;
        loc->size = size;
    }
}

static int extract_elf_copy(const char *iso, const char *dest) {
    FILE *in = p4_os_fopen_rb(iso);
    FILE *out;
    ElfLoc loc = {-1, 0};
    char buf[65536];

    if (in == NULL) return -1;
    if (iso_walk(in, 0, find_elf, &loc) != 0 || loc.offset < 0 || loc.size <= 0 || loc.size > (64 << 20) ||
        fseeko(in, (off_t)loc.offset, SEEK_SET) != 0) {
        fclose(in);
        return -1;
    }
    out = fopen(dest, "wb");
    if (out == NULL) {
        fclose(in);
        return -1;
    }
    for (long long left = loc.size; left > 0;) {
        const size_t want = left < (long long)sizeof buf ? (size_t)left : sizeof buf;
        const size_t got = fread(buf, 1, want, in);

        if (got == 0 || fwrite(buf, 1, got, out) != got) {
            fclose(in);
            fclose(out);
            return -1;
        }
        left -= (long long)got;
    }
    fclose(in);
    return fclose(out);
}

/* The copy above is skipped when the app's cached executable came from this very disc image: `<dest>.id` holds the identity of the copy it made (the
 * image's size and modification time, its primary volume descriptor, the executable's place on the disc and a hash of 18 sampled blocks of it), and a start
 * that finds the same identity and a cached file of the recorded size reuses the file. Anything else (another disc image, an image edited in place, a
 * damaged or missing copy, P4PC_ELF_CACHE=0) copies again and rewrites the identity. */
#define ELF_ID_SAMPLES 16
#define ELF_ID_BLOCK 4096

static uint64_t elf_fnv(uint64_t h, const unsigned char *p, size_t n) {
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x100000001b3ull;
    return h;
}

/* The identity line of the disc image `in` whose executable is at `offset` (size bytes), or -1 when the image cannot be read. */
static int elf_identity(FILE *in, long long offset, long long size, char *out, size_t cap) {
    unsigned char block[ELF_ID_BLOCK];
    uint64_t pvd = 0xcbf29ce484222325ull, samples = 0xcbf29ce484222325ull;
    struct stat st;

    if (fstat(fileno(in), &st) != 0) return -1;
    if (iso_read_at(in, 16 * 2048LL, block, 2048) != 0) return -1;
    pvd = elf_fnv(pvd, block, 2048);
    for (int i = 0; i <= ELF_ID_SAMPLES + 1; i++) { /* the first block, 16 spread over the file, the last block */
        long long at = i == 0 ? 0 : i == ELF_ID_SAMPLES + 1 ? size - ELF_ID_BLOCK : size / (ELF_ID_SAMPLES + 1) * i;
        size_t n = ELF_ID_BLOCK;

        if (size < ELF_ID_BLOCK) {
            at = 0;
            n = (size_t)size;
        } else if (at > size - ELF_ID_BLOCK) {
            at = size - ELF_ID_BLOCK;
        }
        if (iso_read_at(in, offset + at, block, n) != 0) return -1;
        samples = elf_fnv(samples, block, n);
    }
    snprintf(out, cap, "P4ELF1 size=%lld mtime=%lld.%09ld disc=%016llx at=%lld len=%lld samples=%016llx\n", (long long)st.st_size, (long long)st.st_mtim.tv_sec,
             (long)st.st_mtim.tv_nsec, (unsigned long long)pvd, offset, size, (unsigned long long)samples);
    return 0;
}

/* The recorded executable place of an identity line: "at=<offset> len=<size>". */
static int elf_identity_place(const char *id, long long *offset, long long *size) {
    const char *at = strstr(id, " at="), *len = strstr(id, " len=");

    if (at == NULL || len == NULL) return -1;
    *offset = strtoll(at + 4, NULL, 10);
    *size = strtoll(len + 5, NULL, 10);
    return *offset > 0 && *size > 0 && *size <= (64 << 20) ? 0 : -1;
}

static long long file_size_of(const char *path) {
    struct stat st;

    return stat(path, &st) == 0 ? (long long)st.st_size : -1;
}

static int extract_elf(const char *iso, const char *dest) {
    char idpath[1100], saved[512], now[512];
    const char *mode = getenv("P4PC_ELF_CACHE");
    const int use = mode == NULL || strcmp(mode, "0") != 0;
    const uint64_t t0 = p4_os_now_ns();
    FILE *in = use ? p4_os_fopen_rb(iso) : NULL;
    long long offset = 0, size = 0;
    int rc;

    snprintf(idpath, sizeof idpath, "%s.id", dest);
    if (in != NULL) {
        FILE *f = fopen(idpath, "rb");
        size_t n = 0;

        if (f != NULL) {
            n = fread(saved, 1, sizeof saved - 1, f);
            fclose(f);
        }
        saved[n] = '\0';
        if (n > 0 && elf_identity_place(saved, &offset, &size) == 0 && file_size_of(dest) == size &&
            elf_identity(in, offset, size, now, sizeof now) == 0 && strcmp(now, saved) == 0) {
            fclose(in);
            fprintf(stderr, "orpheus: %s cached, same disc image (%llu us)\n", P4_GAME_ELF, (unsigned long long)((p4_os_now_ns() - t0) / 1000u));
            return 0;
        }
    }
    remove(idpath); /* a half-written copy must not pass for the disc's */
    rc = extract_elf_copy(iso, dest);
    if (in != NULL && rc == 0) {
        ElfLoc loc = {-1, 0};

        if (iso_walk(in, 0, find_elf, &loc) == 0 && loc.offset > 0 && loc.size > 0 && file_size_of(dest) == loc.size &&
            elf_identity(in, loc.offset, loc.size, now, sizeof now) == 0) {
            char tmp[1120];
            FILE *f;

            snprintf(tmp, sizeof tmp, "%s.tmp", idpath);
            f = fopen(tmp, "wb");
            if (f != NULL) {
                const int ok = fputs(now, f) >= 0;

                if (fclose(f) != 0 || !ok || rename(tmp, idpath) != 0) remove(tmp);
            }
        }
    }
    if (in != NULL) fclose(in);
    fprintf(stderr, "orpheus: %s %s (%llu us)\n", P4_GAME_ELF, rc == 0 ? "copied from the disc image" : "copy failed", (unsigned long long)((p4_os_now_ns() - t0) / 1000u));
    return rc;
}

#ifdef P4_GUEST64
/* The arena is this thread's stack (main below): its top holds bionic's thread block and the native frames of p4pc_main (the game itself runs on the
 * arena's guest stacks), and its bottom the region ART protects when it attaches the thread (SDL_GetAndroidJNIEnv, before this runs). Both are taken out of
 * the arena's allocator, so no game stack is placed on them: one block at the bottom, one at the top, the middle allocated and freed to push the top one up. */
static void reserve_native_stack(void) {
    const size_t low = 64u << 10, top = 512u << 10, page = 4096u;
    const size_t mid = P4_GUEST_STACKS_SIZE - (low + page) - 2 * page - (top + page);

    if (p4_guest_stack_alloc(low) == NULL) return;
    void *middle = p4_guest_stack_alloc(mid);

    (void)p4_guest_stack_alloc(top);
    p4_guest_stack_free(middle);
}
#else
static void reserve_native_stack(void) {}
#endif

/* ---- scheduling ----
 * The game thread asks for a higher priority (P4PC_GAME_NICE=<nice>|normal; default -4): the render thread asks for a high priority already, and the game thread is the
 * one that decides whether a frame takes one tick or two. Izanagi's frame-rate hint, performance hint session, thermal log and clock hold hang on a per-flip observer
 * (p4pc_flip_observer) that this port does not have; docs/platform/android.md lists them as not carried over. */
#include <sys/syscall.h>

static int perf_env_off(const char *name) {
    const char *e = getenv(name);

    return e != NULL && (e[0] == '0' || strcmp(e, "off") == 0 || strcmp(e, "normal") == 0);
}

static void perf_game_priority(void) {
    const char *e = getenv("P4PC_GAME_NICE");
    int nice = -4;

    if (perf_env_off("P4PC_GAME_NICE")) {
        fputs("orpheus android: game thread priority left at normal (P4PC_GAME_NICE)\n", stderr);
        return;
    }
    if (e != NULL && e[0] != '\0') nice = atoi(e);
    if (nice < -20 || nice > 0) nice = -4;
    if (setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), nice) == 0)
        fprintf(stderr, "orpheus android: game thread nice %d (was 0, now %d)\n", nice, getpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid)));
    else
        perror("orpheus android: cannot raise the game thread's priority");
}

/* The game cannot start: say why in the log and, for a player, in a box (a scripted run only logs: nobody is there to tap it). The caller then ends the run; image.c is never reached with a file that is not there. */
static void stop_with_message(const char *why, const char *text) {
    fprintf(stderr, "orpheus: cannot start (%s): %s\n", why, text);
    if (!p4cfg_player_run()) return;
    /* the box is Android's (SDL's video driver shows it): the video system is not up yet this early, and the game is not going to need it */
    if (!SDL_Init(SDL_INIT_VIDEO)) fprintf(stderr, "orpheus: SDL video could not start for the message box: %s\n", SDL_GetError());
    if (!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Orpheus", text, NULL))
        fprintf(stderr, "orpheus: the message box could not be shown: %s\n", SDL_GetError());
}

/* The launcher checked the disc image when it was picked (OrpheusLauncher); this is the same check again at the start, for a file that changed since, a start from an old
 * grant or an `am start`. 0: go on (a note for the log is written); -1: the reason was shown. */
static int disc_image_ready(const char *iso) {
    P4DiscReport report;
    FILE *in = p4_os_fopen_rb(iso);
    const int rc = p4_disc_check(in, &report);

    if (in != NULL) fclose(in);
    if (rc != 0) {
        stop_with_message(p4_disc_status_name(report.status), report.message);
        return -1;
    }
    fprintf(stderr, "orpheus: disc image check passed: %lld bytes, %s %lld bytes at %lld\n", report.file_size, P4_GAME_ELF, report.exe_size, report.exe_offset);
    if (report.warning[0] != '\0') fprintf(stderr, "orpheus: disc image note: %s\n", report.warning);
    return 0;
}

static void *game_thread(void *arg) {
    char *argv[2] = {(char *)"orpheus", NULL};
    int argc = 1;
    const char *elf = getenv("P4PC_ELF");
    const char *iso = getenv("P4PC_ISO");
    const char *log = getenv("P4PC_LOG_FILE");
    char dest[1024];
    int *rc = arg;
    p4_os_init(); /* Per-thread alternate signal stack, before extraction/JNI work. */
    perf_game_priority();

    /* Attach this thread to the JVM now, on its own stack. The 64-bit game runs on stacks in guest memory (the kernel model's threads), and ART's
     * first attach of a thread checks the stack pointer against the thread's own stack bounds (a native thread's SDL calls attach it lazily:
     * "Check failed: FindStackTop() > stack_end" and an abort). An attached thread is found by its TLS slot, whatever stack it runs on. */
    (void)SDL_GetAndroidJNIEnv();
    reserve_native_stack();
    if (elf == NULL || elf[0] == '\0') {
        char *slash;

        if (iso == NULL || iso[0] == '\0') {
            stop_with_message("no disc image", "No disc image was chosen. Open Orpheus and choose the .iso of your Persona 3 FES (USA) disc first.");
            *rc = 2;
            return NULL;
        }
        if (disc_image_ready(iso) != 0) {
            *rc = 2;
            return NULL;
        }
        snprintf(dest, sizeof dest, "%s", log != NULL ? log : "");
        slash = strrchr(dest, '/');
        if (slash != NULL && (size_t)(slash - dest) + 14 < sizeof dest) {
            strcpy(slash + 1, P4_GAME_ELF);
            if (extract_elf(iso, dest) == 0) {
                elf = dest;
            } else {
                stop_with_message("executable copy", "Orpheus could not copy the game's executable from the disc image into its own storage. Check that the device has free space, then try again.");
                *rc = 2;
                return NULL;
            }
        } else {
            stop_with_message("no storage folder", "Orpheus could not find its own storage folder, so it cannot start.");
            *rc = 2;
            return NULL;
        }
    }
    if (elf != NULL && elf[0] != '\0') {
        argv[1] = (char *)elf;
        argc = 2;
    }

    *rc = p4pc_main(argc, argv);
    return NULL;
}

/* P4PC_CPU_MASK=<hex>: a measurement switch that makes a phone behave like one with fewer or slower cores. Every thread of the process (the game,
 * the render thread, the audio threads, ART's and the driver's) is kept on the CPUs of the mask: a thread created by a pinned one inherits it, and
 * a watcher re-applies it to every thread of /proc/self/task every 200 ms for the ones the system or a library starts by other means. Without root
 * this is the only way to do it: an adb shell or run-as taskset is refused by SELinux. 0xf is the four little cores of a Snapdragon 865 (cpu0-3).
 * Unset or 0: nothing runs. */
static void *cpu_pin_thread(void *arg) {
    unsigned long long mask = (unsigned long long)(uintptr_t)arg;
    uint64_t set[16] = {0}; /* the kernel's CPU bit set, 1024 CPUs; the syscall because the NDK's sched.h hides cpu_set_t from a strict C mode */
    int first = 1;

    set[0] = mask;
    for (;;) {
        DIR *dir = opendir("/proc/self/task");
        int threads = 0, refused = 0;

        if (dir != NULL) {
            struct dirent *entry;

            while ((entry = readdir(dir)) != NULL) {
                int tid = atoi(entry->d_name);

                if (tid <= 0) continue;
                threads++;
                if (syscall(__NR_sched_setaffinity, tid, sizeof set, set) != 0) refused++;
            }
            closedir(dir);
        }
        if (first) {
            fprintf(stderr, "orpheus: P4PC_CPU_MASK=0x%llx: %d threads, %d refused\n", mask, threads, refused);
            first = 0;
        }
        nanosleep(&(struct timespec){0, 200 * 1000 * 1000}, NULL);
    }
    return NULL;
}

static void start_cpu_pin(void) {
    const char *text = getenv("P4PC_CPU_MASK");
    unsigned long long mask = text != NULL ? strtoull(text, NULL, 16) : 0;
    pthread_t watcher;

    if (mask == 0) return;
    if (pthread_create(&watcher, NULL, cpu_pin_thread, (void *)(uintptr_t)mask) == 0) pthread_detach(watcher);
}

int main(int argc, char **argv) {
    pthread_attr_t attr;
    pthread_t logger, game;
    int rc = 1;

    (void)argc;
    (void)argv;
    /* SDL reapplies its orientation policy when a paused surface returns. Keep
     * that policy consistent with OrpheusActivity's landscape manifest declaration. */
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    if (pipe(sLogPipe) == 0) {
        dup2(sLogPipe[1], 2);
        dup2(sLogPipe[1], 1);
        setvbuf(stderr, NULL, _IOLBF, 0);
        pthread_create(&logger, NULL, log_thread, NULL);
    }
    start_cpu_pin();
#ifdef P4_GUEST64
    /* The 64-bit model keeps the game's stacks in guest memory (the stack arena of the guest block), so the thread that runs the game is created
     * on that arena: ART judges every Java call and every JNI reference of a thread by the stack bounds the thread was attached with (a call
     * from a stack outside them fails with a StackOverflowError, and a reference to a string on it is "an invalid JNI transition frame
     * reference"), and SDL's Android calls are Java calls made from the game's stacks. docs/platform/android.md. */
    if (p4_guest_init() != 0) {
        __android_log_write(ANDROID_LOG_ERROR, "orpheus", "cannot reserve the guest block");
        return 1;
    }
    pthread_attr_init(&attr);
    if (pthread_attr_setstack(&attr, p4_guest_base + P4_GUEST_STACKS, P4_GUEST_STACKS_SIZE) != 0) {
        __android_log_write(ANDROID_LOG_ERROR, "orpheus", "cannot use the stack arena as a stack");
        return 1;
    }
#else
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 16u << 20);
#endif
    if (pthread_create(&game, &attr, game_thread, &rc) != 0) {
        __android_log_write(ANDROID_LOG_ERROR, "orpheus", "cannot start the game thread");
        return 1;
    }
    pthread_join(game, NULL);
    fflush(NULL);
    /* the game's end is the process's: leave through exit so the logger drains and the activity finishes */
    exit(rc);
}
