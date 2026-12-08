#ifndef RHINO_EMOJI_DATA_H
#define RHINO_EMOJI_DATA_H

/* Tabla de emojis para el selector (src/emoji_data.c, generado por
 * tools/gen-emoji.py). Nombres en en, es, de, fr, it, pt. */

#define EMOJI_GROUPS 9
#define EMOJI_LANGS 6

typedef struct {
    const char *emoji;
    unsigned char group;
    const char *name[EMOJI_LANGS];
} EmojiEntry;

extern const EmojiEntry emoji_table[];
extern const int emoji_table_len;

#endif
