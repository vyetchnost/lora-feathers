/* meshtastic.c: see meshtastic.h. AES-128 here is encryption only (CTR
 * mode never runs the cipher backwards), table S-box, about 1.5 KB. */
#include <string.h>
#include <stdio.h>
#include "meshtastic.h"

/* the default key: "AQ==" expanded (base64 1PG7OiApB1nwvP+rz05pAQ==) */
static const uint8_t default_key[16] = {
    0xd4, 0xf1, 0xbb, 0x3a, 0x20, 0x29, 0x07, 0x59,
    0xf0, 0xbc, 0xff, 0xab, 0xcf, 0x4e, 0x69, 0x01 };

/* ---------------------------------------------------------------- AES-128 */

static const uint8_t sbox[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16 };

static uint8_t round_keys[176];
static uint8_t keyed;

static void key_expand(const uint8_t *key)
{
    uint8_t rcon = 1;
    memcpy(round_keys, key, 16);
    for (int i = 16; i < 176; i += 4) {
        uint8_t t[4];
        memcpy(t, &round_keys[i - 4], 4);
        if (i % 16 == 0) {                       /* RotWord, SubWord, Rcon */
            uint8_t u = t[0];
            t[0] = (uint8_t)(sbox[t[1]] ^ rcon);
            t[1] = sbox[t[2]];
            t[2] = sbox[t[3]];
            t[3] = sbox[u];
            rcon = (uint8_t)((rcon << 1) ^ ((rcon & 0x80) ? 0x1b : 0));
        }
        for (int j = 0; j < 4; j++) round_keys[i + j] = (uint8_t)(round_keys[i - 16 + j] ^ t[j]);
    }
}

static uint8_t xtime(uint8_t x) { return (uint8_t)((x << 1) ^ ((x & 0x80) ? 0x1b : 0)); }

static void aes_encrypt(uint8_t s[16])           /* state in column order */
{
    for (int i = 0; i < 16; i++) s[i] ^= round_keys[i];
    for (int r = 1; r <= 10; r++) {
        uint8_t t[16];
        for (int i = 0; i < 16; i++) s[i] = sbox[s[i]];                 /* SubBytes */
        for (int c = 0; c < 4; c++)                                     /* ShiftRows */
            for (int row = 0; row < 4; row++) t[4 * c + row] = s[4 * ((c + row) & 3) + row];
        if (r < 10) {                                                   /* MixColumns */
            for (int c = 0; c < 4; c++) {
                uint8_t *a = &t[4 * c], a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
                uint8_t e = (uint8_t)(a0 ^ a1 ^ a2 ^ a3);
                a[0] ^= (uint8_t)(e ^ xtime((uint8_t)(a0 ^ a1)));
                a[1] ^= (uint8_t)(e ^ xtime((uint8_t)(a1 ^ a2)));
                a[2] ^= (uint8_t)(e ^ xtime((uint8_t)(a2 ^ a3)));
                a[3] ^= (uint8_t)(e ^ xtime((uint8_t)(a3 ^ a0)));
            }
        }
        for (int i = 0; i < 16; i++) s[i] = (uint8_t)(t[i] ^ round_keys[16 * r + i]);
    }
}

void mt_crypt(uint8_t *p, uint8_t n, uint32_t id, uint32_t from)
{
    uint8_t ctr[16], ks[16];
    if (!keyed) { key_expand(default_key); keyed = 1; }
    memset(ctr, 0, sizeof ctr);
    for (int i = 0; i < 4; i++) { ctr[i] = (uint8_t)(id >> (8 * i)); ctr[8 + i] = (uint8_t)(from >> (8 * i)); }
    for (uint8_t off = 0; off < n; off = (uint8_t)(off + 16)) {
        memcpy(ks, ctr, 16);
        aes_encrypt(ks);
        for (int i = 0; i < 16 && off + i < n; i++) p[off + i] ^= ks[i];
        for (int i = 15; i >= 12 && ++ctr[i] == 0; i--) { }           /* big-endian count */
        if (n - off <= 16) break;
    }
}

uint8_t mt_channel_hash(const char *name)
{
    uint8_t h = 0;
    while (*name) h ^= (uint8_t)*name++;
    for (int i = 0; i < 16; i++) h ^= default_key[i];
    return h;
}

/* ---------------------------------------------------------------- protobuf */

typedef struct { const uint8_t *p, *end; } pb;
typedef struct { uint32_t field; uint8_t type; uint32_t v; const uint8_t *data; uint32_t len; } pbf;

static int pb_varint(pb *b, uint32_t *out)
{
    uint32_t v = 0;
    for (int s = 0; s < 35 && b->p < b->end; s += 7) {
        uint8_t c = *b->p++;
        if (s < 32) v |= (uint32_t)(c & 0x7F) << s;
        if (!(c & 0x80)) { *out = v; return 0; }
    }
    return -1;
}

/* Next field; 0 ok, 1 end, -1 malformed. */
static int pb_next(pb *b, pbf *f)
{
    uint32_t key;
    if (b->p >= b->end) return 1;
    if (pb_varint(b, &key)) return -1;
    f->field = key >> 3; f->type = (uint8_t)(key & 7); f->data = b->p; f->len = 0;
    switch (f->type) {
    case 0: return pb_varint(b, &f->v);
    case 1: if (b->end - b->p < 8) return -1; f->len = 8; b->p += 8; return 0;
    case 5: if (b->end - b->p < 4) return -1;
            f->v = b->p[0] | (b->p[1] << 8) | (b->p[2] << 16) | ((uint32_t)b->p[3] << 24);
            f->len = 4; b->p += 4; return 0;
    case 2: if (pb_varint(b, &f->len) || (uint32_t)(b->end - b->p) < f->len) return -1;
            f->data = b->p; b->p += f->len; return 0;
    default: return -1;
    }
}

static void ascii(char *out, size_t n, const uint8_t *s, uint32_t len)
{
    size_t j = 0;
    for (uint32_t i = 0; i < len && j + 1 < n; i++) {
        uint8_t c = s[i];
        if (c >= 0x80) { while (i + 1 < len && (s[i + 1] & 0xC0) == 0x80) i++; c = '?'; }  /* one '?' per UTF-8 char */
        else if (c < 32 || c == '"') c = ' ';
        out[j++] = (char)c;
    }
    out[j] = 0;
}

/* tenths, from an IEEE float's bits, without printf's float support */
static int tenths(uint32_t bits)
{
    union { uint32_t u; float f; } x;
    x.u = bits;
    float f = x.f * 10.0f;
    return (int)(f < 0 ? f - 0.5f : f + 0.5f);
}

int mt_describe(const uint8_t *p, uint8_t n, char *brief, size_t bn, char *detail, size_t dn, char short_name[5])
{
    pb b = { p, p + n };
    pbf f;
    uint32_t port = 0;
    const uint8_t *pay = 0;
    uint32_t paylen = 0;
    int r, have_port = 0;
    short_name[0] = 0;
    while ((r = pb_next(&b, &f)) == 0) {
        if (f.field == 1 && f.type == 0) { port = f.v; have_port = 1; }
        else if (f.field == 2 && f.type == 2) { pay = f.data; paylen = f.len; }
    }
    if (r < 0 || !have_port) return -1;
    pb in = { pay, pay + paylen };

    switch (port) {
    case 1: {                                                    /* TEXT_MESSAGE_APP */
        char t[200];
        ascii(t, sizeof t, pay, paylen);
        snprintf(brief, bn, "\"%s", t);
        snprintf(detail, dn, "port=TEXT text=\"%s\"", t);
        break;
    }
    case 3:                                                      /* POSITION_APP */
        snprintf(brief, bn, "position");
        snprintf(detail, dn, "port=POSITION");
        break;
    case 4: {                                                    /* NODEINFO_APP: User */
        char id[16] = "", ln[48] = "", sn[8] = "";
        uint32_t hw = 0;
        while (pb_next(&in, &f) == 0) {
            if (f.field == 1 && f.type == 2) ascii(id, sizeof id, f.data, f.len);
            else if (f.field == 2 && f.type == 2) ascii(ln, sizeof ln, f.data, f.len);
            else if (f.field == 3 && f.type == 2) ascii(sn, sizeof sn, f.data, f.len);
            else if (f.field == 5 && f.type == 0) hw = f.v;
        }
        strncpy(short_name, sn, 4); short_name[4] = 0;
        snprintf(brief, bn, "node %s", ln[0] ? ln : sn);
        snprintf(detail, dn, "port=NODEINFO id=%s long=\"%s\" short=\"%s\" hw=%lu", id, ln, sn, (unsigned long)hw);
        break;
    }
    case 67: {                                                   /* TELEMETRY_APP */
        int kind = 0;
        const uint8_t *m = 0; uint32_t mlen = 0;
        while (pb_next(&in, &f) == 0)
            if (f.type == 2 && f.field >= 2 && f.field <= 6) { kind = (int)f.field; m = f.data; mlen = f.len; }
        pb mm = { m, m + mlen };
        if (kind == 2) {                                         /* DeviceMetrics */
            uint32_t bat = 0, up = 0; int v10 = 0, have_v = 0;
            while (pb_next(&mm, &f) == 0) {
                if (f.field == 1 && f.type == 0) bat = f.v;
                else if (f.field == 2 && f.type == 5) { v10 = tenths(f.v); have_v = 1; }
                else if (f.field == 5 && f.type == 0) up = f.v;
            }
            if (bat > 100) snprintf(brief, bn, "tel powered");
            else snprintf(brief, bn, "tel bat %lu%%", (unsigned long)bat);
            snprintf(detail, dn, "port=TELEMETRY kind=device battery=%lu voltage=%s%d.%d uptime=%lu",
                     (unsigned long)bat, have_v ? "" : "?", v10 / 10, (v10 < 0 ? -v10 : v10) % 10, (unsigned long)up);
        } else if (kind == 3) {                                  /* EnvironmentMetrics */
            int t10 = 0, h10 = 0, have_t = 0, have_h = 0;
            while (pb_next(&mm, &f) == 0) {
                if (f.field == 1 && f.type == 5) { t10 = tenths(f.v); have_t = 1; }
                else if (f.field == 2 && f.type == 5) { h10 = tenths(f.v); have_h = 1; }
            }
            if (have_t) snprintf(brief, bn, "tel %s%d.%dC", t10 < 0 ? "-" : "", (t10 < 0 ? -t10 : t10) / 10, (t10 < 0 ? -t10 : t10) % 10);
            else snprintf(brief, bn, "tel env");
            snprintf(detail, dn, "port=TELEMETRY kind=environment temp_c=%s%d.%d humidity=%s%d.%d",
                     have_t ? (t10 < 0 ? "-" : "") : "?", (t10 < 0 ? -t10 : t10) / 10, (t10 < 0 ? -t10 : t10) % 10,
                     have_h ? "" : "?", h10 / 10, h10 % 10);
        } else {
            snprintf(brief, bn, "tel");
            snprintf(detail, dn, "port=TELEMETRY kind=%d", kind);
        }
        break;
    }
    default: {
        static const struct { uint16_t port; const char *name; } names[] = {
            { 5, "routing" }, { 6, "admin" }, { 8, "waypoint" }, { 32, "reply" },
            { 34, "paxcount" }, { 65, "store&fwd" }, { 66, "range test" }, { 70, "traceroute" },
            { 71, "neighbors" }, { 73, "map report" } };
        const char *nm = 0;
        for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) if (names[i].port == port) nm = names[i].name;
        if (nm) snprintf(brief, bn, "%s", nm); else snprintf(brief, bn, "port %lu", (unsigned long)port);
        snprintf(detail, dn, "port=%lu", (unsigned long)port);
    }
    }
    return (int)port;
}
