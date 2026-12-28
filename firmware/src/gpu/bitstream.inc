/* Literal bytes followed by a bitmap of their original wire positions.
 * Boot owns scratch through both passes. Validate before touching GPIO. */
#include "gpu_image.h"

enum { SSPI_BYTES=115638, SSPI_MAP=(SSPI_BYTES+7)/8 };
_Static_assert(GPU_PAYLOAD_SIZE>=SSPI_MAP && GPU_PAYLOAD_SIZE<=65536, "FPGA image");
extern const uint8_t *rs_unpack(void *, const uint8_t *, unsigned, unsigned);

static bool bitstream(const uint8_t *p,bool send)
{
    if (!p) return false;
    const uint8_t *map=p+(GPU_PAYLOAD_SIZE-SSPI_MAP);
    if (map[SSPI_MAP-1] >> (SSPI_BYTES%8)) return false;
    uint32_t crc=~0u;
    for (unsigned j=0;j<SSPI_BYTES;j++) {
        if (!(j%4096)) watchdog_feed();
        uint8_t byte=0;
        if (map[j>>3]&(1u<<(j&7))) {
            if (p==map || !*p) return false;
            byte=*p++;
        }
        if (send) bb(byte);
        else {
            crc^=byte;
            for (int k=0;k<8;k++) crc=(crc>>1)^((crc&1)?0xedb88320u:0);
        }
    }
    return p==map && (send || ~crc==GPU_IMAGE_CRC);
}

static const uint8_t *prepare_image(void *scratch)
{
    const uint8_t *p=rs_unpack(scratch,gpu_packed,sizeof gpu_packed,GPU_PAYLOAD_SIZE);
    return bitstream(p,false) ? p : NULL;
}
