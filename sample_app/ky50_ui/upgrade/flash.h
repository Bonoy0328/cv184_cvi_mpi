#ifndef KY50_FLASH_H
#define KY50_FLASH_H
#include "package.h"
#include "ky50_update.h"
enum partition { BOOT=1, ROOT=5, REC=9, STATE=10 };
struct flash {
    int fd;
    unsigned size, good;
    unsigned char bad[560];
};
struct pending {
    struct ky_request req;
    unsigned copies, locked;
};
int open_flash(struct flash *f,enum partition which,int writeable);
int matches(const struct flash *f,const struct image *img);
int prepare_request(struct flash *state,uint32_t current,const struct bundle *b);
int read_request(const struct flash *state,struct pending *p);
int clear_request(const struct flash *state);
int install_images(struct flash *state,struct flash *boot,struct flash *root,
                   const struct bundle *bundle,const unsigned char *cache,
                   progress_fn progress);
#endif
