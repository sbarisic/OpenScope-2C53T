#include "fpga_payload.h"
#ifdef RESIDENT
#ifdef RS3
#include "rs3_map.h"
#else
#include "resident_map.h"
#endif
#ifdef SDR_GUEST
const fpga_payload_t fpga_payload={(const uint8_t*)(RS_BASE_4+128),RS_WIRE};
const char fpga_payload_name[]="openscope-sdr";
#else
const fpga_payload_t fpga_payload={(const uint8_t*)(RS_BASE_1+128),RS_WIRE};
const fpga_payload_t fpga_stream_payload={(const uint8_t*)(RS_BASE_2+128),RS_WIRE};
const char fpga_payload_name[]="openscope-instrument";
#endif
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
