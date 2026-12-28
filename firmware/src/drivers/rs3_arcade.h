#pragma once
/* Separate wire identity. The manager and the guest occupy the same
 * addresses as RS3 manager and scope. No upper-bank writes. */
#define RS_MAGIC 0x33435241u /* ARC3 */
#define RS_COMMIT 0x334B4F41u
#define RS_STACK 0x200379c0u
#define RS_SCOPE 0u
#define RS_BASE_0 0x08008000u
#define RS_SIZE_0 0x6d000u
#define RS_ABI_0 0xa301u
#define RS_COUNT 1u
#define RS_ORDER {0}
#define RS_BASES {RS_BASE_0}
#define RS_SIZES {RS_SIZE_0}
#define RS_ABIS {RS_ABI_0}
#define RS_CACHES {8192u}
/* Only the first 960 KiB of the old B cache. Keep A, the upper
 * internal bank and both GEN tails available for factory recovery. */
#define ARC_SPAN 0x78000u
#define ARC_SLOT(s) (FWL_SLOT_B + (s)*ARC_SPAN)
#define RS3_ALLOWED(a,b,m,s) ((a)==RS_BASE_0 && (b)==0x08075000u && (m)==636u && \
    ((s)==ARC_SLOT(0)+8192u || (s)==ARC_SLOT(1)+8192u))
_Static_assert(RS_SIZE_0+8192u<=ARC_SPAN && 2*ARC_SPAN<=0x100000u-5*4096u,"Arcade caches");
