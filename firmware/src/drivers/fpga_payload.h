#ifndef FPGA_PAYLOAD_H
#define FPGA_PAYLOAD_H

#include <stdint.h>

typedef struct {
    const uint8_t *bytes;
    uint32_t size;
#ifdef PACKED_FPGA
    uint32_t stored;
#endif
} fpga_payload_t;

#include <stdbool.h>
#ifdef PACKED_FPGA
bool fpga_validate(const fpga_payload_t *image);
const uint8_t *fpga_page(const fpga_payload_t *image, unsigned offset, unsigned *n);
#else
static inline bool fpga_validate(const fpga_payload_t *image) {return image->size>=16;}
static inline const uint8_t *fpga_page(const fpga_payload_t *image,unsigned offset,unsigned *n)
{
    *n=image->size-offset;
    return image->bytes+offset;
}
#endif
extern const fpga_payload_t fpga_payload;
extern const char fpga_payload_name[];
#ifdef STREAM_BITMAP
extern const fpga_payload_t fpga_stream_payload;
#endif

#endif
