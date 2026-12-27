/* Link a scalar copy only into the host differential test. */
#define CR_REFERENCE
#define cr_baud reference_baud
#define cr_init reference_init
#define cr_gap reference_gap
#define cr_feed reference_feed
#define cr_bank reference_bank
#include "../src/decode/can_rx.c"
