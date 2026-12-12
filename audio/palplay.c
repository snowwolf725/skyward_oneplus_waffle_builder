/*
 * palplay.c - a minimal Qualcomm PAL playback client for Skyward recovery.
 *
 * It dlopen()s libar-pal.so and drives pal_stream_open/start/write directly,
 * because this platform's ALSA PCM devices are all DPCM backends: tinyplay
 * cannot write to them. PAL builds the audio graph on the ADSP through AGM.
 *
 * Environment (mirrors the OnePlus Ace 2 palplay):
 *   PALWAV    WAV file, must be 44-byte-header PCM        default /tmp/ocean.wav
 *   PALDEV    pal_device_id_t, 3 = speaker                default 3
 *   PALRATE   sample rate                                default 48000
 *   PALBITS   bit width                                  default 16
 *   PALCH     channels                                   default 2
 *   PALBYTES  max payload bytes to write                  default rate*ch*bits/8*3
 *   PALLIB    PAL shared library                         default libar-pal.so
 *   PALTYPE   pal_stream_type_t, 8 = GENERIC              default 8
 *   PALPAT    if set, print the structures and exit
 *
 * The WAV header is skipped with fseek(44); the real format must match the
 * PALRATE/PALBITS/PALCH values, since the header is not parsed.
 */

#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "PalApi.h"

#define BLOCK 4096

typedef int32_t (*fn_init)(void);
typedef void (*fn_deinit)(void);
typedef int32_t (*fn_open)(struct pal_stream_attributes *, uint32_t,
                           struct pal_device *, uint32_t, struct modifier_kv *,
                           pal_stream_callback, uint64_t,
                           pal_stream_handle_t **);
typedef int32_t (*fn_simple)(pal_stream_handle_t *);
typedef ssize_t (*fn_write)(pal_stream_handle_t *, struct pal_buffer *);

static int32_t on_event(pal_stream_handle_t *h, uint32_t event,
                        uint32_t *data, uint32_t size, uint64_t cookie) {
    (void)h; (void)data; (void)size; (void)cookie;
    fprintf(stderr, "pal event %u\n", event);
    return 0;
}

static long env_long(const char *name, long fallback) {
    const char *v = getenv(name);
    return v && *v ? strtol(v, NULL, 0) : fallback;
}

static const char *env_str(const char *name, const char *fallback) {
    const char *v = getenv(name);
    return v && *v ? v : fallback;
}

static double ms_since(struct timespec a, struct timespec b) {
    return (double)(b.tv_sec - a.tv_sec) * 1000.0 +
           (double)(b.tv_nsec - a.tv_nsec) / 1000000.0;
}

int main(void) {
    const char *lib = env_str("PALLIB", "libar-pal.so");
    const char *wav = env_str("PALWAV", "/tmp/ocean.wav");
    long dev_id = env_long("PALDEV", 3);
    long rate = env_long("PALRATE", 48000);
    long bits = env_long("PALBITS", 16);
    long ch = env_long("PALCH", 2);
    long type = env_long("PALTYPE", PAL_STREAM_GENERIC);
    long max_bytes = env_long("PALBYTES", rate * ch * (bits / 8) * 3);

    struct pal_stream_attributes attr;
    struct pal_device dev;
    struct pal_buffer buf;
    pal_stream_handle_t *handle = NULL;
    memset(&attr, 0, sizeof(attr));
    memset(&dev, 0, sizeof(dev));
    memset(&buf, 0, sizeof(buf));

    attr.type = (pal_stream_type_t)type;
    attr.direction = PAL_AUDIO_OUTPUT;
    attr.flags = (pal_stream_flags_t)0;
    attr.info.opt_stream_info.version = 1; /* PAL_STREAM_INFO_VERSION */
    attr.info.opt_stream_info.size = (int64_t)sizeof(struct pal_stream_info);
    attr.info.opt_stream_info.duration_us = -1;

    attr.in_media_config.sample_rate = (uint32_t)rate;
    attr.in_media_config.bit_width = (uint32_t)bits;
    attr.in_media_config.aud_fmt_id = PAL_AUDIO_FMT_PCM_S16_LE;
    attr.in_media_config.ch_info.channels = (uint16_t)ch;
    if (ch >= 1) attr.in_media_config.ch_info.ch_map[0] = PAL_CHMAP_CHANNEL_FL;
    if (ch >= 2) attr.in_media_config.ch_info.ch_map[1] = PAL_CHMAP_CHANNEL_FR;
    attr.out_media_config = attr.in_media_config;

    dev.id = (pal_device_id_t)dev_id;
    dev.config = attr.in_media_config;

    if (getenv("PALPAT")) {
        printf("sizeof attr=%zu dev=%zu buf=%zu stream_info=%zu\n",
               sizeof(attr), sizeof(dev), sizeof(buf),
               sizeof(struct pal_stream_info));
        printf("type=%ld dir=%u rate=%ld bits=%ld ch=%ld dev=%ld\n",
               type, (unsigned)attr.direction, rate, bits, ch, dev_id);
        return 0;
    }

    void *h = dlopen(lib, RTLD_NOW | RTLD_LOCAL);
    if (!h) { fprintf(stderr, "dlopen %s: %s\n", lib, dlerror()); return 1; }
    fn_init pal_init_ = (fn_init)dlsym(h, "pal_init");
    fn_deinit pal_deinit_ = (fn_deinit)dlsym(h, "pal_deinit");
    fn_open pal_open = (fn_open)dlsym(h, "pal_stream_open");
    fn_simple pal_start = (fn_simple)dlsym(h, "pal_stream_start");
    fn_simple pal_stop = (fn_simple)dlsym(h, "pal_stream_stop");
    fn_simple pal_close = (fn_simple)dlsym(h, "pal_stream_close");
    fn_write pal_write = (fn_write)dlsym(h, "pal_stream_write");
    if (!pal_init_ || !pal_open || !pal_start || !pal_stop || !pal_close || !pal_write) {
        fprintf(stderr, "a PAL symbol is missing: %s\n", dlerror());
        return 1;
    }

    int32_t rc = pal_init_();
    printf("pal_init = %d\n", rc);
    if (rc) return 2;

    printf("open: type=%ld dir=1 dev=%ld rate=%ld bits=%ld ch=%ld\n",
           type, dev_id, rate, bits, ch);
    rc = pal_open(&attr, 1, &dev, 0, NULL, on_event, 0, &handle);
    printf("pal_stream_open = %d (handle=%p)\n", rc, (void *)handle);
    if (rc || !handle) return 3;

    rc = pal_start(handle);
    printf("pal_stream_start = %d\n", rc);
    if (rc) return 4;

    FILE *f = fopen(wav, "rb");
    if (!f) { perror(wav); return 5; }
    if (fseek(f, 44, SEEK_SET)) { perror("fseek 44"); return 5; }

    uint8_t data[BLOCK];
    long total = 0;
    int blocks = 0;
    while (total < max_bytes) {
        size_t want = (size_t)(max_bytes - total);
        if (want > BLOCK) want = BLOCK;
        size_t got = fread(data, 1, want, f);
        if (!got) break;
        buf.buffer = data;
        buf.size = got;
        buf.offset = 0;
        buf.flags = 0;
        struct timespec a, b;
        clock_gettime(CLOCK_MONOTONIC, &a);
        ssize_t ret = pal_write(handle, &buf);
        clock_gettime(CLOCK_MONOTONIC, &b);
        if (blocks < 12 || ret != (ssize_t)got)
            printf("  w#%d got=%zu ret=%zd %.1fms\n", blocks, got, ret, ms_since(a, b));
        if (ret <= 0) break;
        total += (long)ret;
        blocks++;
    }
    printf("wrote %ld bytes in %d blocks\n", total, blocks);
    fclose(f);

    printf("about to stop\n");
    pal_stop(handle);
    pal_close(handle);
    if (pal_deinit_) pal_deinit_();
    printf("done\n");
    return 0;
}
