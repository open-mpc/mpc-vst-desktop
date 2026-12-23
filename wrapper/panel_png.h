/* panel_png.h: write a 0xAARRGGBB image as a PNG with no library, for the panel's previews and test shots. */
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* a PNG with stored (uncompressed) deflate blocks: no library needed */
static uint32_t png_crc(uint32_t c, const uint8_t *p, size_t n) {
    for (c = ~c; n--; p++) { c ^= *p; for (int k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0xedb88320u : c >> 1; }
    return ~c;
}
static void png_be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void png_chunk(FILE *f, const char *type, uint8_t *d, size_t n) {   /* d has 8 bytes free before it and 4 after */
    png_be32(d - 8, (uint32_t)n); memcpy(d - 4, type, 4); png_be32(d + n, png_crc(0, d - 4, n + 4));
    fwrite(d - 8, 1, n + 12, f);
}
static int write_png(const char *path, const uint32_t *px, int w, int h) {
    FILE *f = fopen(path, "wb");
    size_t row = 3 * (size_t)w + 1, raw = row * (size_t)h, blocks = raw / 65535 + 1, at = 0;
    uint8_t head[8 + 13 + 4], end[12], *buf = malloc(8 + raw + 5 * blocks + 6 + 4), *line = malloc(raw), *d = buf + 8, *o = d;
    uint32_t a = 1, b = 0;
    if (!f || !buf || !line) return 0;
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    png_be32(head + 8, (uint32_t)w); png_be32(head + 12, (uint32_t)h); memcpy(head + 16, "\x08\x02\0\0\0", 5);
    png_chunk(f, "IHDR", head + 8, 13);
    for (int y = 0; y < h; y++) {
        uint8_t *l = line + (size_t)y * row;
        *l++ = 0;
        for (int x = 0; x < w; x++) { uint32_t c = px[(size_t)y * (size_t)w + (size_t)x]; *l++ = (uint8_t)(c >> 16); *l++ = (uint8_t)(c >> 8); *l++ = (uint8_t)c; }
    }
    *o++ = 0x78; *o++ = 1;
    for (; at < raw || !at; ) {
        size_t n = raw - at > 65535 ? 65535 : raw - at;
        *o++ = at + n >= raw; *o++ = (uint8_t)n; *o++ = (uint8_t)(n >> 8); *o++ = (uint8_t)~n; *o++ = (uint8_t)(~n >> 8);
        memcpy(o, line + at, n); o += n; at += n;
    }
    for (size_t i = 0; i < raw; i++) { a = (a + line[i]) % 65521; b = (b + a) % 65521; }
    png_be32(o, b << 16 | a); o += 4;
    png_chunk(f, "IDAT", d, (size_t)(o - d));
    png_chunk(f, "IEND", end + 8, 0);
    free(buf); free(line);
    return !fclose(f);
}
