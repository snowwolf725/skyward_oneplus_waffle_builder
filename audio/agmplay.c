/*
 * agmplay.c - open QTI primary audio HAL (registers AGM/PAL HIDL services
 * in-process), then drive a PAL playback stream from the same process.
 */
#include <dlfcn.h>
#include <stdio.h>
#include <stdint.h>
#include <unistd.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "PalApi.h"

#define BLOCK 4096

struct hw_device_t;
struct hw_module_t;
typedef int (*open_fn_t)(const struct hw_module_t *, const char *, struct hw_device_t **);
struct hw_module_methods_t { open_fn_t open; };
struct hw_module_t {
    uint32_t tag; uint16_t module_api_version; uint16_t hal_api_version;
    const char *id; const char *name; const char *author;
    struct hw_module_methods_t *methods; void *dso; uint32_t reserved[25];
};

typedef int32_t (*fn_init)(void);
typedef void (*fn_deinit)(void);
typedef int32_t (*fn_open)(struct pal_stream_attributes *, uint32_t,
                           struct pal_device *, uint32_t, struct modifier_kv *,
                           pal_stream_callback, uint64_t, pal_stream_handle_t **);
typedef int32_t (*fn_simple)(pal_stream_handle_t *);
typedef ssize_t (*fn_write)(pal_stream_handle_t *, struct pal_buffer *);

static int32_t on_event(pal_stream_handle_t *h, uint32_t event,
                        uint32_t *data, uint32_t size, uint64_t cookie) {
    (void)h; (void)data; (void)size; (void)cookie;
    fprintf(stderr, "pal event %u\n", event);
    return 0;
}

static double ms_since(struct timespec a, struct timespec b) {
    return (double)(b.tv_sec - a.tv_sec) * 1000.0 + (double)(b.tv_nsec - a.tv_nsec) / 1000000.0;
}

static void *play_thread(void *arg) {
    (void)arg;
    sleep(4);
    void *h = dlopen("libar-pal.so", RTLD_NOW | RTLD_LOCAL);
    if (!h) { fprintf(stderr, "play: dlopen PAL: %s\n", dlerror()); return NULL; }
    fn_init pal_init_ = (fn_init)dlsym(h, "pal_init");
    fn_deinit pal_deinit_ = (fn_deinit)dlsym(h, "pal_deinit");
    fn_open pal_open = (fn_open)dlsym(h, "pal_stream_open");
    fn_simple pal_start = (fn_simple)dlsym(h, "pal_stream_start");
    fn_simple pal_stop = (fn_simple)dlsym(h, "pal_stream_stop");
    fn_simple pal_close = (fn_simple)dlsym(h, "pal_stream_close");
    fn_write pal_write = (fn_write)dlsym(h, "pal_stream_write");
    if (!pal_init_ || !pal_open || !pal_start || !pal_stop || !pal_close || !pal_write) {
        fprintf(stderr, "play: missing PAL symbol\n"); return NULL;
    }

    int32_t rc = pal_init_();
    fprintf(stderr, "play: pal_init = %d\n", rc);
    if (rc) return NULL;

    struct pal_stream_attributes attr;
    struct pal_device dev;
    struct pal_buffer buf;
    pal_stream_handle_t *handle = NULL;
    memset(&attr, 0, sizeof(attr)); memset(&dev, 0, sizeof(dev)); memset(&buf, 0, sizeof(buf));
    long stype = 8; const char *st = getenv("STYPE"); if (st && *st) stype = strtol(st, NULL, 0);
    long rate = 48000; const char *rt = getenv("RATE"); if (rt && *rt) rate = strtol(rt, NULL, 0);
    long bits = 16; const char *bt = getenv("BITS"); if (bt && *bt) bits = strtol(bt, NULL, 0);
    long chn = 2; const char *ct = getenv("CH"); if (ct && *ct) chn = strtol(ct, NULL, 0);
    long dvid = 3; const char *dt = getenv("DID"); if (dt && *dt) dvid = strtol(dt, NULL, 0);
    long infover = 1; const char *iv = getenv("INFOVER"); if (iv && *iv) infover = strtol(iv, NULL, 0);
    attr.type = (pal_stream_type_t)stype;
    attr.direction = PAL_AUDIO_OUTPUT;
    attr.flags = (pal_stream_flags_t)0;
    attr.info.opt_stream_info.version = infover;
    attr.info.opt_stream_info.size = (int64_t)sizeof(struct pal_stream_info);
    attr.info.opt_stream_info.duration_us = -1;
    attr.in_media_config.sample_rate = (uint32_t)rate;
    attr.in_media_config.bit_width = (uint32_t)bits;
    attr.in_media_config.aud_fmt_id = PAL_AUDIO_FMT_PCM_S16_LE;
    attr.in_media_config.ch_info.channels = (uint16_t)chn;
    attr.in_media_config.ch_info.ch_map[0] = PAL_CHMAP_CHANNEL_FL;
    attr.in_media_config.ch_info.ch_map[1] = PAL_CHMAP_CHANNEL_FR;
    attr.out_media_config = attr.in_media_config;
    dev.id = (pal_device_id_t)dvid;
    dev.config = attr.in_media_config;

    rc = pal_open(&attr, 1, &dev, 0, NULL, on_event, 0, &handle);
    fprintf(stderr, "play: open stype=%ld rate=%ld bits=%ld ch=%ld did=%ld infover=%ld => %d handle=%p\n", stype,rate,bits,chn,dvid,infover,rc,(void*)handle);
    if (rc || !handle) return NULL;
    rc = pal_start(handle);
    fprintf(stderr, "play: pal_stream_start = %d\n", rc);
    if (rc) return NULL;

    const char *wav = getenv("WAVFILE"); if (!wav) wav = "/tmp/tone48.wav";
    long maxb = 576000;
    const char *mb = getenv("MAXBYTES"); if (mb && *mb) maxb = strtol(mb, NULL, 0);
    FILE *f = fopen(wav, "rb");
    if (!f) { perror("fopen wav"); return NULL; }
    fseek(f, 44, SEEK_SET);
    uint8_t data[BLOCK];
    long total = 0; int blocks = 0;
    while (total < maxb) {
        size_t want = (size_t)(maxb - total); if (want > BLOCK) want = BLOCK;
        size_t got = fread(data, 1, want, f); if (!got) break;
        buf.buffer = data; buf.size = got; buf.offset = 0; buf.flags = 0;
        struct timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a);
        ssize_t ret = pal_write(handle, &buf);
        clock_gettime(CLOCK_MONOTONIC, &b);
        fprintf(stderr, "play: w#%d got=%zu ret=%zd %.1fms\n", blocks, got, ret, ms_since(a, b));
        if (ret <= 0) break;
        total += ret; blocks++;
    }
    fprintf(stderr, "play: wrote %ld bytes in %d blocks\n", total, blocks);
    fclose(f);
    pal_stop(handle);
    pal_close(handle);
    if (pal_deinit_) pal_deinit_();
    fprintf(stderr, "play: DONE\n");
    return NULL;
}

int main(void) {
    void *h = dlopen("/vendor/lib64/hw/audio.primary.pineapple.so", RTLD_NOW | RTLD_LOCAL);
    if (!h) { fprintf(stderr, "dlopen primary: %s\n", dlerror()); return 1; }
    struct hw_module_t *m = (struct hw_module_t *)dlsym(h, "HMI");
    if (!m || !m->methods || !m->methods->open) { fprintf(stderr, "no HMI\n"); return 1; }
    fprintf(stderr, "opening audio HAL ...\n");
    struct hw_device_t *dev = 0;
    pthread_t th; pthread_create(&th, NULL, play_thread, NULL);
    int rc = m->methods->open(m, "audio_hw_if", &dev);
    fprintf(stderr, "adev_open rc=%d dev=%p\n", rc, (void *)dev);
    for (;;) pause();
}
