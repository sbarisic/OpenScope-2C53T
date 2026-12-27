#pragma once
#include <stdint.h>
#include "shared_mem.h"
/* Success leases the shared pool until the caller calls shared_mem_release(). */
const uint8_t *boot_unpack(const uint8_t *data,unsigned len,unsigned expected);
