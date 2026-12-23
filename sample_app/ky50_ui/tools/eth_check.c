/* Run with tools/test_eth.sh in an isolated Linux network namespace. */
#include "eth_config.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(int argc,char **argv)
{
    EthConfig cfg={.manual=1,.value={"192.0.2.50","192.0.2.1","255.255.255.0"}};
    assert(eth_validate(&cfg)==ETH_OK);
    strcpy(cfg.value[ETH_IP],"192.0.2.255");assert(eth_validate(&cfg)==ETH_BAD_IP);
    strcpy(cfg.value[ETH_IP],"192.0.2.0");assert(eth_validate(&cfg)==ETH_BAD_IP);
    strcpy(cfg.value[ETH_IP],"127.0.0.1");assert(eth_validate(&cfg)==ETH_BAD_IP);
    strcpy(cfg.value[ETH_IP],"192.0.2.5");strcpy(cfg.value[ETH_GATEWAY],"192.0.2.5");
    assert(eth_validate(&cfg)==ETH_BAD_GATEWAY);
    strcpy(cfg.value[ETH_GATEWAY],"192.0.3.1");assert(eth_validate(&cfg)==ETH_OFF_SUBNET);
    strcpy(cfg.value[ETH_GATEWAY],"0.0.0.0");assert(eth_validate(&cfg)==ETH_OK);
    strcpy(cfg.value[ETH_MASK],"255.0.255.0");assert(eth_validate(&cfg)==ETH_BAD_MASK);
    if(argc==1)return 0;
    assert(argc==5);
    EthConfig live;
    assert(!eth_load(ETH_CONFIG_DIR,&cfg));
    assert(!eth_live(&live));
    assert(cfg.manual==!strcmp(argv[1],"static"));
    for(int i=0;i<ETH_FIELDS;i++) {
        if(cfg.manual)assert(!strcmp(cfg.value[i],argv[i+2]));
        assert(!strcmp(live.value[i],argv[i+2]));
    }
    printf("PASS %s  IP %s  gateway %s  mask %s\n",argv[1],argv[2],argv[3],argv[4]);
}
