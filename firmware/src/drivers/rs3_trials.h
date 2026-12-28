#pragma once
static unsigned trial_paths(unsigned mask)
{
#ifdef RS3_ARCADE
    return mask & 1u;
#else
    if(mask&(1u<<RS_LIBRARY)) return 15;
    return ((mask&3)?1:0) | ((mask&5)?2:0) | ((mask&24)?4:0) | ((mask&192)?8:0);
#endif
}
static uint32_t trial_nonce(const journal *j)
{
    return j->crc|1u;
}
static bool trial_ok(const journal *j,bool passed,const volatile rs3_state *a)
{
    return passed && j->trials && j->trials<=15 && a->trial==j->trials &&
        a->generation==j->generation && a->challenge==trial_nonce(j) && a->answer==a->challenge;
}
