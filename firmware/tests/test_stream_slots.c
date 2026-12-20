/* Exercise the real CH1 region policy against a byte-addressed NOR model.
 * The backend asserts independently of the helper used by the SPI driver. */
#include "flash_regions.h"
#include "fw_slots.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t chip[0x1000000];
static unsigned writes;

static int read_bytes(void *ctx, uint32_t addr, void *buf, uint32_t len)
{
    (void)ctx;
    assert((uint64_t)addr + len <= sizeof chip);
    memcpy(buf, chip + addr, len);
    return 0;
}

static int erase(void *ctx, uint32_t addr)
{
    (void)ctx;
    assert(addr >= 0xd00000 && addr < 0xf00000 && addr % 4096 == 0);
    memset(chip + addr, 255, 4096);
    writes++;
    return 0;
}

static int program(void *ctx, uint32_t addr, const void *buf, uint32_t len)
{
    (void)ctx;
    assert(addr >= 0xd00000 && (uint64_t)addr + len <= 0xf00000);
    assert(len && addr % 256 + len <= 256);
    for (unsigned i = 0; i < len; i++) chip[addr+i] &= ((const uint8_t *)buf)[i];
    writes++;
    return 0;
}

int main(void)
{
    const flash_region_backend_t backend = {read_bytes, erase, program, NULL};
    assert(flash_regions_init(&backend) == FLASH_REGION_OK);
    uint8_t data[512] = {0x46, 0x57, 0x43, 0x31};
    for (uint32_t addr = 0; addr < sizeof chip; addr += 4096) {
        bool allowed = addr >= 0xd00000 && addr < 0xf00000;
        assert(fw_slot_contains(addr, 4096) == allowed);
        assert((flash_regions_check_abs(addr, 4096) == FLASH_REGION_OK) == allowed);
    }
    for (unsigned i = 0; i < FLASH_REGION_COUNT; i++) {
        if (i == FLASH_REGION_FWCACHE) continue;
        assert(flash_region_write(i, 0, data, 32) != FLASH_REGION_OK);
        assert(flash_region_reset(i) != FLASH_REGION_OK);
        assert(flash_region_append(i, data, 32) != FLASH_REGION_OK);
    }
    assert(!fw_slot_contains(0xd00000, 0));
    assert(!fw_slot_contains(0xe00000, UINT32_MAX));
    assert(!fw_slot_contains(UINT32_MAX, 2));
    for (uint32_t edge = 0xd00000; edge <= 0xf00000; edge += 0x100000) {
        assert(!fw_slot_contains(edge - 1, 2));
        assert(flash_regions_write_abs(edge - 256, data, 512) != FLASH_REGION_OK);
        assert(flash_regions_erase_abs(edge - 4096, 8192) != FLASH_REGION_OK);
    }
    assert(flash_region_write(FLASH_REGION_FWCACHE, 0xfffff, data, 2) != FLASH_REGION_OK);
    assert(flash_region_reset(FLASH_REGION_FWCACHE) != FLASH_REGION_OK);
    assert(writes == 0);
    for (uint32_t base = 0xd00000; base <= 0xe00000; base += 0x100000) {
        assert(fw_slot_contains(base, 0x100000));
        for (uint32_t off = 0; off <= 0xff000; off += 0xff000) {
            uint32_t addr = base + off;
            assert(flash_regions_erase_abs(addr, 4096) == FLASH_REGION_OK);
            if (off) addr += 4096 - sizeof data;
            assert(flash_regions_write_abs(addr, data, sizeof data) == FLASH_REGION_OK);
            assert(!memcmp(chip + addr, data, sizeof data));
        }
    }
    assert(chip[0xcfffff] == 0 && chip[0xf00000] == 0);
    puts("PASS both slots, all 4096 sectors, cross-slot and wraparound rejection");
    return 0;
}
