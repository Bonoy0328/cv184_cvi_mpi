#ifndef KY50_SIP_CONFIG_H
#define KY50_SIP_CONFIG_H

enum sip_field { SIP_IP, SIP_REMOTE_PORT, SIP_EXTENSION, SIP_FIELDS };
struct sip_config {
    char ip[16], port[6], extension[24];
    int enabled, volume;
};

/* Validation returns the first invalid field, or SIP_FIELDS on success. */
enum sip_field sip_validate(const struct sip_config *config);
int sip_config_load(const char *dir,struct sip_config *config);
int sip_config_save(const char *dir,const struct sip_config *config);
#endif
