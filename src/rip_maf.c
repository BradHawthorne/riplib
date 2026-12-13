/* RIPterm MicroANSI font bank. No file access, allocation or native structs.
 * Copyright (c) 2026 SimVU (Brad Hawthorne). MIT license, see LICENSE. */
#include "ripscrip.h"
#include <string.h>

static unsigned le16(const uint8_t *p) {
    return p[0] | ((unsigned)p[1] << 8);
}

static uint32_t le32(const uint8_t *p) {
    return le16(p) | ((uint32_t)le16(p + 2) << 16);
}

bool rip_set_maf(rip_state_t *s, const uint8_t *data, size_t size,
                 uint16_t screen_width, uint16_t screen_height) {
    static const char signature[] = "\004 RIPterm v2.0 MicroANSI Font File \004\n\r\0\032";
    if (!s) return false;
    if (!data && !size) {
        memset(s->maf, 0, sizeof(s->maf));
        return true;
    }
    if (!data || !screen_width || !screen_height || size < 60 ||
        memcmp(data, signature, sizeof(signature)-1)) return false;
    unsigned count = le16(data + 40);
    size_t dir = le32(data + 42);
    if (dir < 60 || dir > size || count > (size - dir) / 60) return false;
    size_t first = dir + (size_t)count * 60;
    for (unsigned i = 0; i < count; i++) {
        const uint8_t *entry = data + dir + (size_t)i * 60;
        if (le16(entry) != screen_width || le16(entry + 2) != screen_height)
            continue;
        rip_maf_face_t faces[5] = {0};
        for (unsigned f = 0; f < 5; f++) {
            size_t off = le32(entry + 4 + f * 4);
            if (off < first || off > size || size - off < 50) return false;
            const uint8_t *face = data + off;
            unsigned w = le16(face), h = le16(face + 2);
            if (!w || !h || w > 32 || h > 64 || le16(face + 34) != 255) return false;
            unsigned stride = ((w + 7) / 8) * h;
            if (le16(face + 36) != stride || stride > (size - off - 50) / 255)
                return false;
            faces[f].glyphs = face + 50;
            faces[f].width = (uint8_t)w;
            faces[f].height = (uint8_t)h;
        }
        memcpy(s->maf, faces, sizeof(faces));
        return true;
    }
    return false;
}
