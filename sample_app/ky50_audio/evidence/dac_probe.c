/* Optional board diagnostic. Read only the right DAC DEM status field,
 * average over 40 us windows. Does not open a capture device. */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

static uint64_t ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

static struct sample { uint32_t us; uint16_t sum, count; } data[135000];

int main(void)
{
    int fd = open("/dev/mem", O_RDONLY | O_SYNC);
    if (fd < 0) return 1;
    volatile const uint32_t *dac = mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, 0x0300a000);
    close(fd);
    if (dac == MAP_FAILED) return 1;
    uint64_t start = ns(), now = start;
    unsigned k = 0;
    while (now - start < 5200000000ull && k < 135000) {
        uint64_t a = now;
        unsigned sum = 0, count = 0;
        do {
            for (int i = 0; i < 8; i++)
                sum += __builtin_popcount(dac[11] >> 24);
            count += 8;
            now = ns();
        } while (now - a < 40000);
        data[k++] = (struct sample){((a-start) + (now-a)/2)/1000, sum, count};
    }
    munmap((void *)dac, 4096);
    return fwrite(data, sizeof(data[0]), k, stdout) == k ? 0 : 1;
}
