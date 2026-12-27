#include "keys.h"
#include <assert.h>

int main(void)
{
    uint16_t ghost;
    unsigned map[]={BTN_CH2,BTN_DOWN,BTN_SAVE,BTN_MENU,BTN_TRIGGER,BTN_SELECT,
                    BTN_MOVE,BTN_RIGHT,BTN_LEFT,BTN_CH1,BTN_OK,BTN_AUTO,
                    BTN_POWER,BTN_PRM,BTN_UP};
    for (unsigned i=0;i<15;i++) for(unsigned j=i;j<15;j++) {
        uint8_t rows[4]={0};
        rows[i/4]|=1u<<(i%4);
        rows[j/4]|=1u<<(j%4);
        uint16_t v=keys_matrix(rows,&ghost);
        for(unsigned n=12;n<15;n++) if(n==i||n==j) v|=KEY(map[n]);
        assert(!ghost && v==(KEY(map[i])|KEY(map[j])));
        key_filter_t f={0};
        for(unsigned n=0;n<9;n++) assert(!keys_filter(&f,v,0));
        assert(keys_filter(&f,v,0)&&f.held==v);
        for(unsigned n=0;n<10;n++) keys_filter(&f,0,0);
        assert(!f.held);
    }
    uint8_t rectangle[]={9,9,0};
    uint16_t v=keys_matrix(rectangle,&ghost);
    assert(v==ghost && (ghost & KEY(BTN_MENU)));
    key_repeat_t k={0};
    assert(!keys_update(&k,v,ghost,NAV,NAV));
    for(unsigned i=0;i<32;i++) assert(!keys_update(&k,KEY(BTN_MENU),0,NAV,NAV));
    for(unsigned i=1;i<=360;i++)
        assert(!!keys_update(&k,KEY(BTN_LEFT),0,PAN,TRIG)==(i==10||i==310||i==330||i==350));
    for(unsigned i=0;i<500;i++) assert(!keys_update(&k,KEY(BTN_LEFT),0,NAV,NAV));
}
