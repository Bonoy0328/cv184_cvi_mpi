#ifndef KY50_WIEGAND_H
#define KY50_WIEGAND_H
/* Shared with the factory application. Bits are stored in wire order. */
#define WG_MAX 34
#define WG_TEST_ID 12345U
struct ky50_inputs {
    unsigned char level[3]; /* raw Hand_Lock, Door_sensor, FIRE */
    unsigned char rx_level[2];
    unsigned char tx_busy, tx_done, rx_count;
    unsigned char bits[WG_MAX];
};

static inline unsigned int wg_parity(const unsigned char *p, int n)
{
    unsigned int parity = 0;
    while (n--) parity ^= *p++;
    return parity;
}

static inline int wg_encode(unsigned char *bits, int n, unsigned int value)
{
    int i, half = (n - 2) / 2;
    if ((n != 26 && n != 34) || (n == 26 && value > 0xffffff)) return -1;
    for (i = 1; i < n - 1; i++) bits[i] = (value >> (n - 2 - i)) & 1;
    bits[0] = wg_parity(bits + 1, half);
    bits[n-1] = wg_parity(bits + 1 + half, half) ^ 1;
    return 0;
}

static inline int wg_decode(const unsigned char *bits, int n, unsigned int *id)
{
    int i;
    unsigned int value = 0;
    if (n != 26 && n != 34) return -1;
    if (wg_parity(bits,n/2) || wg_parity(bits+n/2,n/2) != 1) return -2;
    for (i = 1; i < n-1; i++) value = (value << 1) | bits[i];
    *id = value;
    return 0;
}
#endif
