#include "scope_cal.h"
#include <assert.h>
#include <math.h>

int main(void)
{
    uint32_t id[] = {1, 2, 3};
    float ref = scope_cal_mv_per_count(2, 6);
    float other = scope_cal_mv_per_count(2, 2);
    float ch1 = scope_cal_mv_per_count(1, 6);
    scope_cal_bind_unit(id);
    assert(fabsf(scope_cal_mv_per_count(2, 6) - ref * 0.99f) < 0.0001f);
    assert(scope_cal_mv_per_count(1, 6) == ch1);
    assert(scope_cal_mv_per_count(2, 2) == other);
    assert(scope_cal_mv_per_count(2, 10) == 0);
    for (unsigned i = 0; i < 3; ++i) {
        id[i]++;
        scope_cal_bind_unit(id);
        assert(scope_cal_mv_per_count(2, 6) == ref);
        id[i]--;
    }
    scope_cal_bind_unit(0);
    assert(scope_cal_mv_per_count(2, 6) == ref);
}
