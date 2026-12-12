#include <dlfcn.h>
#include <stdio.h>
#include <stdint.h>
#include <unistd.h>

struct hw_device_t;
struct hw_module_t;
typedef int (*open_fn_t)(const struct hw_module_t *, const char *, struct hw_device_t **);
struct hw_module_methods_t { open_fn_t open; };
struct hw_module_t {
    uint32_t tag;
    uint16_t module_api_version;
    uint16_t hal_api_version;
    const char *id;
    const char *name;
    const char *author;
    struct hw_module_methods_t *methods;
    void *dso;
    uint32_t reserved[25];
};

int main(int argc, char **argv) {
    const char *lib   = argc > 1 ? argv[1] : "/vendor/lib64/hw/audio.primary.pineapple.so";
    const char *iface = argc > 2 ? argv[2] : "audio_hw_if";
    void *h = dlopen(lib, RTLD_NOW | RTLD_LOCAL);
    if (!h) { fprintf(stderr, "dlopen: %s\n", dlerror()); return 1; }
    struct hw_module_t *m = (struct hw_module_t *) dlsym(h, "HMI");
    printf("HMI=%p tag=0x%x id=%s name=%s methods=%p\n",
           (void *)m, m ? m->tag : 0, m ? m->id : "", m ? m->name : "",
           m ? (void *)m->methods : 0);
    fflush(stdout);
    if (m && m->methods && m->methods->open) {
        struct hw_device_t *dev = 0;
        int rc = m->methods->open(m, iface, &dev);
        printf("open(%s) rc=%d dev=%p\n", iface, rc, (void *)dev);
        fflush(stdout);
    }
    for (;;) pause();
    return 0;
}
