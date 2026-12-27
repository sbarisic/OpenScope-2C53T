#include "image_request.h"
#include <assert.h>

int main(void)
{
    volatile uint32_t pair[2]={0};
    for (unsigned i=0;i<64;i++) {
        unsigned flags=i<<26;
        bool clean=flags==POWER_RSTF_SW || flags==(POWER_RSTF_SW|POWER_RSTF_NRST);
        assert(image_software_reset(flags)==clean);
        for (unsigned k=0;k<2;k++) {
            image_post(pair,k);
            unsigned expected=clean?(k?IMAGE_USB:IMAGE_RETURN):IMAGE_NORMAL;
            assert(image_consume(pair,image_software_reset(flags))==expected);
            assert(!pair[0] && !pair[1]);
            assert(image_consume(pair,true)==IMAGE_NORMAL);
        }
    }
    for (unsigned b=0;b<64;b++) {
        image_post(pair,true);
        pair[b/32]^=1u<<(b%32);
        assert(image_consume(pair,true)==IMAGE_NORMAL);
    }
    pair[0]=IMAGE_TAG+3;
    pair[1]=~pair[0];
    assert(image_consume(pair,true)==IMAGE_NORMAL);
}
