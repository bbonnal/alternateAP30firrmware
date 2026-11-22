/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT
 * SPDX-FileCopyrightText: 2026 berettavexee (echo-mini-newfw, MIT)
 * Origin: echo-mini-newfw@b979178:fw/src/browser.c (file_codec only) */
#include "hifi_proto.h"
#include "library.h"

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

uint32_t file_codec(const char *name)
{
    static const struct { const char *ext; uint32_t codec; } t[] = {
        { "wav", HP_CODEC_WAV }, { "flac", HP_CODEC_FLAC }, { "fla", HP_CODEC_FLAC },
        { "mp3", HP_CODEC_MP3 }, { "ogg", HP_CODEC_VORBIS }, { "oga", HP_CODEC_VORBIS },
        { "opus", HP_CODEC_OPUS }, { "opu", HP_CODEC_OPUS }, { "aiff", HP_CODEC_AIFF },
        { "aif", HP_CODEC_AIFF }, { "aifc", HP_CODEC_AIFF }, { "m4a", HP_CODEC_AAC },
        { "m4b", HP_CODEC_AAC }, { "mp4", HP_CODEC_AAC }, { "mpc", HP_CODEC_MPC },
        { "mp+", HP_CODEC_MPC }, { "mpp", HP_CODEC_MPC }, { "wv", HP_CODEC_WAVPACK },
    };
    const char *dot = 0;
    for (const char *p = name; *p; p++)
        if (*p == '.')
            dot = p;
    if (!dot)
        return 0;
    for (unsigned i = 0; i < sizeof t / sizeof *t; i++) {
        const char *e = t[i].ext, *p = dot + 1;
        while (*e && lower(*p) == *e) {
            e++;
            p++;
        }
        if (!*e && !*p)
            return t[i].codec;
    }
    return 0;
}
