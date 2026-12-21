#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "scope_zero.h"
#include "scope_vertical.h"

static void put(uint8_t *p, unsigned off, unsigned n)
{
    p[off] = n;
    p[off+1] = n >> 8;
}

static void check(const uint8_t *page)
{
    assert(scope_zero_valid(page));
    for (unsigned rate = 0; rate < 21; rate++)
        for (unsigned mask = 1; mask <= 3; mask++)
            for (unsigned r = 0; r < 10; r++)
                for (unsigned c = 0; c < 2; c++) {
                    unsigned bank = 0;
                    if (rate < 5) bank = rate < 4 && mask != 3 ? 2 : 1;
                    unsigned i = bank*20 + 2*r + c;
                    int lo = scope_zero_word(page, 56+2*i);
                    int hi = scope_zero_word(page, 176+2*i);
                    int ref = (int)(lo + (hi-lo)/200.0f*100.0f);
                    int q8 = (int)((28 + 200.0*(ref-lo)/(hi-lo))*256 + 0.5);
                    scope_zero_t z = scope_zero_lookup(page, rate, mask, r, c);
                    assert(z.code == ref && z.raw_q8 == q8);
                    trace_map_t m = trace_map_make(GRATICULE_TRUE, 0, 168, 168,
                                                   0, 0, NULL);
                    trace_map_zero(&m, z.raw_q8, -28);
                    assert(m.origin_q8 == q8 - 28*256);
                    assert(trace_y(&m, 100) == 84);
                    assert(trace_y(&m, 132) == 63);
                    assert(trace_y(&m, 68) == 105);
                }
}

int main(int argc, char **argv)
{
    /* Exact prefix only. ASan can catch accidental reads into trim fields. */
    uint8_t page[0x128] = {0x55};
    for (unsigned i = 0; i < 60; i++) {
        put(page, 56+2*i, 1600+i);
        put(page, 176+2*i, 3200+i+(i&1));
    }
    check(page);
    page[0] = 0xaa;
    check(page);
    assert(!scope_zero_lookup(page, 8, 1, 10, 0).code);
    assert(!scope_zero_lookup(page, 8, 1, 1, 2).code);
    assert(!scope_zero_lookup(page, 8, 0, 1, 0).code);
    for (unsigned i = 0; i < 256; i++) {
        page[0] = i;
        assert(scope_zero_valid(page) == (i == 0x55 || i == 0xaa));
    }
    page[0] = 0x55;
    for (unsigned i = 0; i < 120; i++) {
        uint8_t copy[sizeof page];
        memcpy(copy, page, sizeof page);
        put(copy, 56+2*i, 0);
        assert(!scope_zero_valid(copy));
        put(copy, 56+2*i, 0xffff);
        assert(!scope_zero_valid(copy));
        put(copy, 56+2*i, 2400);
        assert(!scope_zero_valid(copy));
    }
    put(page, 56, 100);
    put(page, 176, 1700);
    assert(!scope_zero_valid(page));
    for (int i = 1; i < argc; i++) {
        FILE *f = fopen(argv[i], "rb");
        assert(f && fread(page, 1, sizeof page, f) == sizeof page);
        fclose(f);
        check(page);
        for (unsigned c = 0; c < 2; c++) {
            scope_zero_t ref = scope_zero_lookup(page, 8, 3, 6, c);
            printf("page %d range 6 CH%u reference %u raw Q8 %u\n",
                   i, c+1, ref.code, ref.raw_q8);
        }
    }
    puts("PASS factory zero validation, banks, scope projection and scale");
}
