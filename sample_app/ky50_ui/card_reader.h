#ifndef KY50_CARD_READER_H
#define KY50_CARD_READER_H
#include <stdint.h>
enum card_kind { CARD_ID, CARD_IC };
const char *card_test_start(enum card_kind kind);
const char *card_test_poll(uint64_t *id_started_ms);
void card_test_cancel(void);
enum { CARD_EVENT_ID=1, CARD_EVENT_IC=2 };
int card_take(char token[33]);
int card_watch_poll(int enable);
#endif
