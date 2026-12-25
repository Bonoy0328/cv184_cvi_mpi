#ifndef KY50_PACKAGE_H
#define KY50_PACKAGE_H
#include <stdint.h>
#include <stddef.h>
#define KY_PAGE 2048u
#define KY_ERASE 131072u
#define KY_ABI 1u
#define KY_NAME "KY50_UPDATE.zip"

enum result { OK, E_DISK, E_FAT, E_MISSING, E_FORMAT, E_SIGNATURE, E_BOARD,
              E_VERSION, E_DIGEST, E_CHANGED, E_LAYOUT, E_WRITE, E_READBACK,
              E_COMMIT, E_BUSY, E_SYSTEM, E_TRIAL, E_REBOOT, E_SPACE };
#define KY_PAYLOAD_OFFSET (38u+112u+64u)
struct image {
    uint32_t start, size;
    unsigned char sha[32];
};
struct bundle {
    uint32_t version;
    struct image boot, root;
    char id[65];
};
typedef void (*progress_fn)(unsigned percent);
int check_bundle(int fd, const unsigned char pub[32], uint32_t current,
                 struct bundle *bundle, progress_fn progress, unsigned char **cache);
#endif
