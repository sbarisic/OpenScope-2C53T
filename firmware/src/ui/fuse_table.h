/*
 * Automotive fuse resistance lookup table
 *
 * Used for parasitic drain testing: measure millivolt drop across an
 * in-place fuse, divide by resistance to estimate circuit current.
 *   current_A = voltage_drop_mV / resistance_mOhm
 *
 * Resistance values averaged from multiple sources. Expect ~10% accuracy.
 * Source data: docs/fuse_model.json
 */

#ifndef FUSE_TABLE_H
#define FUSE_TABLE_H

#include <stdint.h>

typedef struct {
    uint8_t  rating_amps;     /* Fuse rating (1-100A) */
    uint32_t resistance_uohm; /* Resistance in micro-ohms (0.001 mOhm = 1 uOhm) */
} fuse_entry_t;

typedef enum {
    FUSE_TYPE_ATO_ATC = 0,  /* Standard blade */
    FUSE_TYPE_MINI,         /* ATM / Mini blade */
    FUSE_TYPE_MICRO,        /* Micro2 (Micro3 is a three-blade part: not supported) */
    FUSE_TYPE_MAXI,         /* APX / Maxi blade */
    FUSE_TYPE_JCASE,        /* JCase cartridge */
    FUSE_TYPE_COUNT
} fuse_type_t;

/* Index table for lookup by fuse_type_t */
typedef struct {
    const fuse_entry_t *entries;
    uint8_t count;
} fuse_table_t;

/* One set shared by the model, meter and standalone fuse screens. */
extern const char *const fuse_type_names[FUSE_TYPE_COUNT];
extern const fuse_table_t fuse_tables[FUSE_TYPE_COUNT];

/*
 * Look up fuse resistance in micro-ohms.
 * Returns 0 if the rating is not found for the given type.
 */
static inline uint32_t fuse_lookup_resistance_uohm(fuse_type_t type, uint8_t rating_amps)
{
    if (type >= FUSE_TYPE_COUNT)
        return 0;
    const fuse_table_t *tbl = &fuse_tables[type];
    for (uint8_t i = 0; i < tbl->count; i++) {
        if (tbl->entries[i].rating_amps == rating_amps)
            return tbl->entries[i].resistance_uohm;
    }
    return 0;
}

/*
 * Estimate current in milliamps from voltage drop in microvolts.
 *   current_mA = voltage_drop_uV * 1000 / resistance_uOhm
 * (uV / uOhm is amps; it returned that, unscaled, until 2026-10-06.)
 *
 * Returns 0 if the fuse type/rating is unknown.
 */
static inline uint32_t fuse_estimate_current_mA(fuse_type_t type, uint8_t rating_amps,
                                                  uint32_t voltage_drop_uV)
{
    uint32_t r = fuse_lookup_resistance_uohm(type, rating_amps);
    if (r == 0)
        return 0;
    return (uint32_t)(((uint64_t)voltage_drop_uV * 1000u) / r);
}

#endif /* FUSE_TABLE_H */
