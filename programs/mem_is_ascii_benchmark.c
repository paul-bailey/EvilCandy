/*
 * Build: make programs/mem_is_ascii_benchmark
 * Run:   programs/mem_is_ascii_benchmark [-t milliseconds] [-r repeats]
 *
 * Compare the production function with its byte-at-a-time alternative.
 * Use an optimized build (e.g. CFLAGS='-O2 -g') for meaningful results.
 * These are repeated scans of one buffer, so this measures warm-cache
 * performance, not streaming memory bandwidth. Small cases also include
 * appreciable loop and indirect-call overhead, shared by both routines.
 * The scalar loop receives normal compiler optimizations.
 */
#include <lib/helpers.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_REPEATS 21

typedef bool (*ascii_fn)(const void *, size_t);

static bool
scalar_is_ascii(const void *p, size_t size)
{
        const unsigned char *u8 = p;
        size_t i;

        for (i = 0; i < size; i++) {
                if (u8[i] > 127)
                        return false;
        }
        return true;
}

static double
now(void)
{
        struct timespec ts;

        if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
                perror("clock_gettime");
                exit(EXIT_FAILURE);
        }
        return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static double
measure(ascii_fn fn, const void *p, size_t size, size_t calls, bool expected)
{
        /*
         * Reload the call target on every iteration, so even an LTO build
         * cannot replace repeated scans of an unchanged buffer by one scan.
         * Do not make the input volatile: that would penalize the scalar loop.
         */
        ascii_fn volatile call = fn;
        size_t i, hits = 0;
        double start = now();
        double elapsed;

        for (i = 0; i < calls; i++)
                hits += call(p, size);
        elapsed = now() - start;
        if (hits != (expected ? calls : 0)) {
                fprintf(stderr, "Incorrect result for size %zu\n", size);
                exit(EXIT_FAILURE);
        }
        return elapsed;
}

static size_t
calibrate(ascii_fn fn, const void *p, size_t size, bool expected, double target)
{
        size_t calls = 1;

        while (measure(fn, p, size, calls, expected) < target) {
                if (calls > SIZE_MAX / 2) {
                        fprintf(stderr, "Too many benchmark iterations\n");
                        exit(EXIT_FAILURE);
                }
                calls *= 2;
        }
        return calls;
}

static double
median(double *samples, int count)
{
        int i, j;

        for (i = 1; i < count; i++) {
                double value = samples[i];
                for (j = i; j > 0 && samples[j - 1] > value; j--)
                        samples[j] = samples[j - 1];
                samples[j] = value;
        }
        return samples[count / 2];
}

static int
parse_count(const char *text, int limit)
{
        char *end;
        long value;

        errno = 0;
        value = strtol(text, &end, 10);
        if (errno || end == text || *end || value < 1 || value > limit) {
                fprintf(stderr, "Expected an integer from 1 to %d: %s\n",
                        limit, text);
                exit(EXIT_FAILURE);
        }
        return (int)value;
}

static void
usage(FILE *fp)
{
        fprintf(fp,
                "Usage: mem_is_ascii_benchmark [-t milliseconds] [-r repeats]\n"
                "  -t  Minimum time per timing sample, 1..1000 ms (default 5)\n"
                "  -r  Odd number of samples, 1..21 (default 3)\n"
                "  -h  Show this help\n"
                "Speedup = scalar time / library time; above 1 favors library.\n");
}

static void
benchmark(unsigned char *p, size_t size, size_t offset, int kind,
          double target, int repeats)
{
        static const char *names[] = { "ASCII", "first", "middle", "last" };
        ascii_fn functions[] = { mem_is_ascii, scalar_is_ascii };
        double samples[2][MAX_REPEATS], result[2];
        size_t calls[2], bad = 0;
        bool expected = kind == 0;
        int i, j;

        if (kind) {
                if (kind == 2)
                        bad = size / 2;
                else if (kind == 3)
                        bad = size - 1;
                p[bad] = 0x80;
        }
        for (i = 0; i < 2; i++) {
                if (functions[i](p, size) != expected) {
                        fprintf(stderr, "Incorrect %s result: size=%zu offset=%zu\n",
                                names[kind], size, offset);
                        exit(EXIT_FAILURE);
                }
                calls[i] = calibrate(functions[i], p, size, expected, target);
        }
        for (i = 0; i < repeats; i++) {
                /* Alternate timing order to reduce systematic order bias. */
                for (j = 0; j < 2; j++) {
                        int which = (i + j) % 2;
                        samples[which][i] = measure(functions[which], p, size,
                                                   calls[which], expected)
                                            * 1e9 / calls[which];
                }
        }
        for (i = 0; i < 2; i++)
                result[i] = median(samples[i], repeats);
        printf("%9zu %6zu %-6s %12.2f %12.2f %8.3f\n",
               size, offset, names[kind], result[0], result[1],
               result[1] / result[0]);
        if (kind)
                p[bad] = 0x41;
}

int
main(int argc, char **argv)
{
        static const size_t sizes[] = {
                0, 1, 7, 8, 9, 64, 128, 255, 256, 257, 263, 264,
                512, 1024, 4096, 65536, 1048576
        };
        unsigned char *buffer;
        size_t i, offset, max_size = sizes[ARRAY_SIZE(sizes) - 1];
        int arg, kind, milliseconds = 5, repeats = 3;

        for (arg = 1; arg < argc; arg++) {
                if (!strcmp(argv[arg], "-h") || !strcmp(argv[arg], "--help")) {
                        usage(stdout);
                        return EXIT_SUCCESS;
                }
                if ((!strcmp(argv[arg], "-t") || !strcmp(argv[arg], "-r")) &&
                    arg + 1 < argc) {
                        bool timing = !strcmp(argv[arg], "-t");
                        int value = parse_count(argv[++arg], timing ? 1000 : MAX_REPEATS);
                        if (timing)
                                milliseconds = value;
                        else
                                repeats = value;
                } else {
                        usage(stderr);
                        return EXIT_FAILURE;
                }
        }
        if (!(repeats & 1)) {
                fprintf(stderr, "Repeat count must be odd\n");
                return EXIT_FAILURE;
        }
        /* malloc supplies alignment suitable for unsigned long. */
        buffer = malloc(max_size + sizeof(unsigned long));
        if (!buffer) {
                perror("malloc");
                return EXIT_FAILURE;
        }
        memset(buffer, 0x41, max_size + sizeof(unsigned long));
        printf("Warm-cache scans; %d samples, >=%d ms/sample; sizeof(long)=%zu\n",
               repeats, milliseconds, sizeof(unsigned long));
        puts("Non-ASCII case names give the position of one byte with bit 7 set.");
        puts("Times are median ns/call; speedup > 1 favors mem_is_ascii().");
        puts("    bytes offset case        library ns    scalar ns  speedup");
        for (i = 0; i < ARRAY_SIZE(sizes); i++) {
                for (offset = 0; offset < sizeof(unsigned long); offset++) {
                        for (kind = 0; kind < (sizes[i] ? 4 : 1); kind++) {
                                benchmark(buffer + offset, sizes[i], offset, kind,
                                          milliseconds / 1000.0, repeats);
                        }
                }
        }
        free(buffer);
        return EXIT_SUCCESS;
}
