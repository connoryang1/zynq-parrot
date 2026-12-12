#define _POSIX_C_SOURCE 200809L
#include "font.h"
#include "shape.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static unsigned callbacks;
static const void *lookup(const void *cookie, unsigned tag, size_t *size)
{
    const font_file *file = cookie;
    uint32_t pos, len;
    callbacks++;
    if (!font_table(file, tag, &pos, &len)) return NULL;
    *size = len;
    return file->bytes + pos;
}

static void *read_file(const char *path, size_t *size)
{
    FILE *stream = fopen(path, "rb");
    if (!stream || fseek(stream, 0, SEEK_END)) exit(2);
    long len = ftell(stream);
    if (len < 1 || fseek(stream, 0, SEEK_SET)) exit(2);
    void *buffer = malloc(len);
    if (!buffer || fread(buffer, 1, len, stream) != (size_t)len) exit(2);
    fclose(stream);
    *size = len;
    return buffer;
}

static uint64_t ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts)) exit(2);
    return (uint64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

int main(int argc, char **argv)
{
    if (argc != 4) return 2;
    font_file font;
    font.bytes = read_file(argv[1], &font.size);
    size_t bytes;
    uint16_t *text = read_file(argv[2], &bytes);
    if (bytes % 2 || bytes > 65536) return 2;
    glyph out[2048];
    shaper s;
    uint64_t start = ns();
    if (!shaper_open(&s, &font, lookup, NULL)) return 3;
    printf("open,%llu,%u\n", (unsigned long long)(ns()-start), callbacks);
    for (unsigned i = 0; i < 21; i++) {
        callbacks = 0;
        start = ns();
        int n = shaper_run(&s, text, bytes / 2, out, 2048);
        uint64_t elapsed = ns()-start;
        if (n < 1) return 4;
        printf("shape,%llu,%u,%d\n", (unsigned long long)elapsed, callbacks, n);
        if (i == 0) {
            FILE *dst = fopen(argv[3], "wb");
            if (!dst || fwrite(out, sizeof(*out), n, dst) != (size_t)n || fclose(dst)) return 5;
        }
    }
    shaper_close(&s);
    free((void *)font.bytes);
    free(text);
    return 0;
}
