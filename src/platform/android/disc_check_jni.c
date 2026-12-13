/* libdisccheck.so: the launcher's side of the disc image check (src/platform/files/disc_check.h, docs/platform/android.md "Checking the disc image").
 *
 * OrpheusLauncher opens the picked document, hands the descriptor to nativeCheckDisc, and shows what comes back on the setup screen: the same rules and the same sentences as the
 * game's own start (android_main.c), because it is the same code. A library of its own, not libmain.so, so that the setup screen does not load the game (SDL, FFmpeg) to ask. */
#include <jni.h>
#include <stdio.h>
#include <unistd.h>

#include "disc_check.h"

/* String[3]{status name, message, warning} for the disc image behind descriptor `fd` (taken over: it is closed here, also when it cannot be read). The status is "ok" for a usable
 * image (message "" and, maybe, a warning); a negative descriptor is a file the launcher could not open ("unreadable"). */
JNIEXPORT jobjectArray JNICALL Java_io_github_raikaru_orpheus_OrpheusLauncher_nativeCheckDisc(JNIEnv *env, jclass cls, jint fd)
{
    P4DiscReport report;
    FILE *fp = fd >= 0 ? fdopen(fd, "rb") : NULL;
    jclass string_class = (*env)->FindClass(env, "java/lang/String");
    jobjectArray out;

    (void)cls;
    (void)p4_disc_check(fp, &report);
    if (fp != NULL) {
        fclose(fp);
    } else if (fd >= 0) {
        close(fd);
    }
    if (string_class == NULL) {
        return NULL;
    }
    out = (*env)->NewObjectArray(env, 3, string_class, NULL);
    if (out == NULL) {
        return NULL;
    }
    {
        const char *const parts[3] = {p4_disc_status_name(report.status), report.message, report.warning};

        for (jsize i = 0; i < 3; i++) {
            jstring text = (*env)->NewStringUTF(env, parts[i]);

            if (text == NULL) {
                return NULL;
            }
            (*env)->SetObjectArrayElement(env, out, i, text);
            (*env)->DeleteLocalRef(env, text);
        }
    }
    return out;
}
