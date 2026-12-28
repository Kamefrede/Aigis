/* The arithmetic of sound-cmp.py, which builds and loads it. Sound is 16-bit stereo at 48 kHz, positions and lengths are in frames. */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define COARSE 8    /* the first search runs at 6 kHz */
#define NEAR 1000   /* frames: within this reach the first search is left out, as it misses a sound that is all treble */
#define WINDOW 4096 /* 85 ms */
#define BANDS 7

static const double band_edges[BANDS + 1] = {40, 150, 400, 1000, 2500, 5000, 9000, 16000};

static float mono(const int16_t *s, long frames, long at)
{
    return at < 0 || at >= frames ? 0.0f : ((float)s[2 * at] + (float)s[2 * at + 1]) / 2.0f;
}

static float *cut_mono(const int16_t *s, long frames, long from, long length, int step)
{
    float *out = malloc((size_t)length * sizeof *out);

    for (long i = 0; i < length; i++) {
        float sum = 0;

        for (int k = 0; k < step; k++) {
            sum += mono(s, frames, from + i * step + k);
        }
        out[i] = sum / (float)step;
    }
    return out;
}

/* The first difference: bass would otherwise make every lag look alike. */
static void differentiate(float *s, long length)
{
    for (long i = length - 1; i > 0; i--) {
        s[i] -= s[i - 1];
    }
    s[0] = 0;
}

static double search(const float *a, const float *b, long length, long reach, long *best)
{
    double aa = 1e-9, bb = 1e-9, top = -2;

    for (long i = 0; i < length; i++) {
        aa += (double)a[i] * a[i];
        bb += (double)b[i] * b[i];
    }
    for (long lag = 0; lag <= 2 * reach; lag++) {
        float ab = 0;

        if (lag > 0) {
            bb += (double)b[lag + length - 1] * b[lag + length - 1] - (double)b[lag - 1] * b[lag - 1];
        }
        for (long i = 0; i < length; i++) {
            ab += a[i] * b[lag + i];
        }
        if (ab / sqrt(aa * fmax(bb, 1e-9)) > top) {
            top = ab / sqrt(aa * fmax(bb, 1e-9));
            *best = lag - reach;
        }
    }
    return top;
}

/* Finds where `length` frames of `a` from `at_a` are heard in `b`, within `reach` frames of `at_b`. Returns the correlation, *at gets the frame of `b`. */
double sound_find(const int16_t *a, long frames_a, long at_a, const int16_t *b, long frames_b, long at_b, long length, long reach, long *at)
{
    const long n = length / COARSE, r = reach / COARSE, fine = reach > NEAR ? 2 * COARSE : reach;
    long coarse = 0, rest = 0;
    float *x, *y;
    double found;

    if (reach > NEAR) {
        x = cut_mono(a, frames_a, at_a, n, COARSE);
        y = cut_mono(b, frames_b, at_b - r * COARSE, n + 2 * r, COARSE);
        differentiate(x, n);
        differentiate(y, n + 2 * r);
        search(x, y, n, r, &coarse);
        free(x);
        free(y);
    }
    x = cut_mono(a, frames_a, at_a, length, 1);
    y = cut_mono(b, frames_b, at_b + coarse * COARSE - fine, length + 2 * fine, 1);
    differentiate(x, length);
    differentiate(y, length + 2 * fine);
    found = search(x, y, length, fine, &rest);
    free(x);
    free(y);
    *at = at_b + coarse * COARSE + rest;
    return found;
}

/* products[side of a][side of b] = the sum of a*b, squares[0..1] = a's, squares[2..3] = b's; of the differences between neighbouring samples. */
void sound_products(const int16_t *a, long frames_a, long at_a, const int16_t *b, long frames_b, long at_b, long length, double *products, double *squares)
{
    memset(products, 0, 4 * sizeof *products);
    memset(squares, 0, 4 * sizeof *squares);
    for (long i = 1; i < length; i++) {
        double v[4] = {0};

        if (at_a + i < 1 || at_a + i >= frames_a || at_b + i < 1 || at_b + i >= frames_b) {
            continue;
        }
        for (int c = 0; c < 2; c++) {
            v[c] = a[2 * (at_a + i) + c] - a[2 * (at_a + i - 1) + c];
            v[2 + c] = b[2 * (at_b + i) + c] - b[2 * (at_b + i - 1) + c];
        }
        for (int c = 0; c < 4; c++) {
            squares[c] += v[c] * v[c];
            products[c] += v[c / 2] * v[2 + c % 2];
        }
    }
}

static void fft(double *re, double *im)
{
    for (int i = 1, j = 0; i < WINDOW; i++) {
        int bit = WINDOW >> 1;

        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            double t = re[i];

            re[i] = re[j];
            re[j] = t;
            t = im[i];
            im[i] = im[j];
            im[j] = t;
        }
    }
    for (int size = 2; size <= WINDOW; size *= 2) {
        for (int k = 0; k < size / 2; k++) {
            const double c = cos(2 * M_PI * k / size), s = -sin(2 * M_PI * k / size);

            for (int i = k; i < WINDOW; i += size) {
                const int j = i + size / 2;
                const double x = re[j] * c - im[j] * s, y = re[j] * s + im[j] * c;

                re[j] = re[i] - x;
                im[j] = im[i] - y;
                re[i] += x;
                im[i] += y;
            }
        }
    }
}

int sound_bands(void) { return BANDS; }

int sound_window(void) { return WINDOW; }

/* The levels of the window at `at`, in dB below full scale: for the left, then the right side, the whole and each band. */
void sound_levels(const int16_t *s, long frames, long at, float *levels)
{
    double re[WINDOW], im[WINDOW];

    for (int c = 0; c < 2; c++) {
        double whole = 0;

        for (int i = 0; i < WINDOW; i++) {
            const double v = at + i < 0 || at + i >= frames ? 0 : s[2 * (at + i) + c] / 32768.0;

            whole += v * v;
            re[i] = v * (0.5 - 0.5 * cos(2 * M_PI * i / WINDOW));
            im[i] = 0;
        }
        *levels++ = (float)(10 * log10(whole / WINDOW + 1e-10));
        fft(re, im);
        for (int band = 0; band < BANDS; band++) {
            const int from = (int)(band_edges[band] * WINDOW / 48000), to = (int)(band_edges[band + 1] * WINDOW / 48000);
            double sum = 0;

            for (int i = from; i < to; i++) {
                sum += re[i] * re[i] + im[i] * im[i];
            }
            *levels++ = (float)(10 * log10(sum * 2 / 0.375 / WINDOW / WINDOW + 1e-10));
        }
    }
}

/* PCSX2 takes a constant offset out of its SPU2's output with a high-pass, y = x - x1 + 0x7f5c / 0x8000 * y1: 3 dB less at 38 Hz, 1 dB at 75 Hz. */
void sound_pcsx2_filter(int16_t *s, long frames)
{
    for (int c = 0; c < 2; c++) {
        double before = 0, out = 0;

        for (long i = 0; i < frames; i++) {
            const double in = s[2 * i + c];

            out = in - before + 0x7f5c / 32768.0 * out;
            before = in;
            s[2 * i + c] = (int16_t)lrint(fmax(-32768, fmin(32767, out)));
        }
    }
}

/* The louder side of the window at `at`, in dB below full scale. */
double sound_loudness(const int16_t *s, long frames, long at)
{
    double sums[2] = {0};

    for (long i = at < 0 ? -at : 0; i < WINDOW && at + i < frames; i++) {
        for (int c = 0; c < 2; c++) {
            sums[c] += (double)s[2 * (at + i) + c] * s[2 * (at + i) + c];
        }
    }
    return 10 * log10(fmax(sums[0], sums[1]) / (32768.0 * 32768.0) / WINDOW + 1e-10);
}

/* CRI ADX, 4 bits a sample: `blocks` of 18 bytes a channel from `data`, to 16-bit samples with the channels in turn. History starts at 0. */
void sound_adx(const uint8_t *data, long blocks, int channels, int rate, int cutoff, int16_t *out)
{
    const double a = sqrt(2) - cos(2 * M_PI * cutoff / rate), b = sqrt(2) - 1, c = (a - sqrt((a + b) * (a - b))) / b;
    const int first = (int)(c * 8192), second = (int)(c * c * -4096);
    int before[2][2] = {{0}};

    for (long block = 0; block < blocks; block++) {
        for (int ch = 0; ch < channels; ch++, data += 18) {
            const int scale = ((data[0] << 8 | data[1]) & 0x1fff) + 1;

            for (int i = 0; i < 32; i++) {
                const int nibble = i % 2 ? data[2 + i / 2] & 15 : data[2 + i / 2] >> 4;
                int v = (nibble ^ 8) - 8;

                v = v * scale + ((first * before[ch][0] + second * before[ch][1]) >> 12);
                v = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
                before[ch][1] = before[ch][0];
                before[ch][0] = v;
                out[(block * 32 + i) * channels + ch] = (int16_t)v;
            }
        }
    }
}

/* Samples at `rate` to `length` stereo frames at 48 kHz, through a cubic. */
void sound_resample(const int16_t *in, long frames, int channels, int rate, int16_t *out, long length)
{
    for (long i = 0; i < length; i++) {
        const double at = (double)i * rate / 48000;
        const long whole = (long)at;
        const double t = at - (double)whole;

        for (int c = 0; c < 2; c++) {
            double s[4];

            for (int k = 0; k < 4; k++) {
                const long j = whole - 1 + k;

                s[k] = j < 0 || j >= frames ? 0 : in[j * channels + (channels == 2 ? c : 0)];
            }
            const double v = s[1] + t * (s[2] - s[0] + t * (2 * s[0] - 5 * s[1] + 4 * s[2] - s[3] + t * (3 * (s[1] - s[2]) + s[3] - s[0]))) / 2;

            out[2 * i + c] = (int16_t)lrint(fmax(-32768, fmin(32767, v)));
        }
    }
}
