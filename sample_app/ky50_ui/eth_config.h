#ifndef KY50_ETH_CONFIG_H
#define KY50_ETH_CONFIG_H

#ifndef ETH_CONFIG_DIR
#define ETH_CONFIG_DIR "/mnt/cfg/ky50-ui"
#endif
enum eth_field { ETH_IP, ETH_GATEWAY, ETH_MASK, ETH_FIELDS };
typedef struct {
    int manual;
    char value[ETH_FIELDS][16];
} EthConfig;
enum eth_result {
    ETH_OK, ETH_BAD_IP, ETH_BAD_GATEWAY, ETH_BAD_MASK, ETH_OFF_SUBNET,
    ETH_SAVE_FAILED, ETH_APPLY_FAILED, ETH_BUSY, ETH_RESTORE_FAILED
};

int eth_validate(const EthConfig *cfg);
int eth_load(const char *dir,EthConfig *cfg);
int eth_store(const char *dir,const EthConfig *cfg);
int eth_live(EthConfig *cfg);
#endif
