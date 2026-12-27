#include "fpga_payload.h"
#ifdef PACKED_FPGA
#include "fpga_blocks.h"
#include "packed_fpga.h"
const fpga_payload_t fpga_payload={packed_1,WIRE_BYTES,sizeof packed_1};
const fpga_payload_t fpga_stream_payload={packed_2,WIRE_BYTES,sizeof packed_2};
const char fpga_payload_name[]="openscope-instrument";

/* All callers own SPI3 exclusively. Preflight the immutable image before
 * CS goes low. A page is valid until the next decode on the same bus. */
static uint8_t block[WIRE_PAGE];
bool fpga_validate(const fpga_payload_t *image)
{
    return wire_check(image->bytes,image->stored,image==&fpga_payload ? 1:2,block);
}
const uint8_t *fpga_page(const fpga_payload_t *image,unsigned offset,unsigned *n)
{
    *n=image->size-offset;
    if (*n>WIRE_PAGE) *n=WIRE_PAGE;
    /* Derive the page from this reader's offset. A second preflight or
     * diagnostic reader cannot advance another loader's cursor. At most
     * 28 short length fields precede the requested page. */
    const uint8_t *cursor=image->bytes+HEADER_BYTES;
    for (unsigned i=0;i<offset/WIRE_PAGE;i++)
        cursor+=2+(cursor[0] | cursor[1]<<8);
    unsigned len=cursor[0] | cursor[1]<<8;
    (void)wire_block(cursor+2,len,block,*n);
    return block;
}
#else
#include "fpga_cal_table.h"

/* The stock SPI3 capture (issue #18, window 4) defines the byte order
 * following 0x3B. The alternate .fs header uses the same wire order.
 * Keep one immutable array in flash. Each uploader owns its CS framing
 * and cursor. A version-only reference must not retain the array. */
_Static_assert(sizeof fpga_h2_cal_table == FPGA_H2_CAL_TABLE_SIZE, "H2 size");
_Static_assert(FPGA_H2_CAL_TABLE_SIZE >= 16, "diagnostic tail window");
const fpga_payload_t fpga_payload = {
    fpga_h2_cal_table, sizeof fpga_h2_cal_table
};
#ifdef FPGA_ALT_BITSTREAM
const char fpga_payload_name[] = FPGA_BITSTREAM_NAME;
#else
const char fpga_payload_name[] = "stock";
#endif

#ifdef STREAM_BITMAP
/* Unlike the duplicate per-uploader images, these serve different modes. */
#undef FPGA_BITSTREAM_NAME
#include "fpga_bitstream_bitmap.h"
_Static_assert(sizeof fpga_bitmap_bytes == FPGA_H2_CAL_TABLE_SIZE, "stream FPGA size");
const fpga_payload_t fpga_stream_payload = {
    fpga_bitmap_bytes, sizeof fpga_bitmap_bytes
};
#endif
#endif
