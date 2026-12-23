/* Included in meter_ui.c. Parsing, RX diagnostics and continuity keep
 * their original inputs. Only the display task drains the history. */
static float meter_unit_scale(const char *unit)
{
    switch (*unit) {
    case 'm': return 1e-3f;
    case 'u': return 1e-6f;
    case 'n': return 1e-9f;
    case 'k': return 1e3f;
    case 'M': return 1e6f;
    default: return 1;
    }
}

static void history_rescale(float factor)
{
    meter_min_val *= factor;
    meter_max_val *= factor;
    meter_avg_accum *= factor;
    meter_avg_error *= factor;
    chart_max *= factor;
    chart_min *= factor;
    hist_min_val *= factor;
    hist_max_val *= factor;
    for (unsigned i=0; i<chart_count; ++i) chart_buf[i] *= factor;
    if (meter_rel_enabled) meter_rel_reference *= factor;
}

static void filtered_reading(meter_reading_t *r)
{
    /* A new frame may have arrived after the drain. Never combine its
     * units or status with a previous number. */
    if (filtered_seq != r->update_count) return;
    if (reading_expired) {
        r->valid = false;
        strcpy(r->display_str, "---");
        return;
    }
    if (!r->valid || !smoothing.valid) return;
    if (r->value != filtered_value) {
        if (r->value) r->bar_fraction *= fabsf(filtered_value / r->value);
        if (r->bar_fraction > 1) r->bar_fraction = 1;
        r->value = filtered_value;
        fmt_float(r->display_str, sizeof r->display_str, filtered_value,
                  str_decimals(r->display_str));
    }
}

bool meter_observe(void)
{
    static uint32_t previous, dropped;
    static uint8_t mode, range, decimals;
    bool changed = false;
    meter_frame_history_t h;
    uint32_t skipped;
    for (unsigned i=0; i<METER_FRAME_HISTORY_LEN &&
         meter_next_report(&report_cursor, &h, &skipped); ++i) {
        ++measure_stats.reports;
        measure_stats.last_rx = h.received;
        measure_stats.lost += skipped;
        if (skipped || dropped != meter_rx_dropped || h.update_count != previous+1u) {
            smoothing.valid = false;
            gap = true;
            hold_stable_count = 0;
            dropped = meter_rx_dropped;
        }
        previous = h.update_count;
        if (h.submode != meter_submode || h.result_class != METER_RESULT_NORMAL ||
            !str_is_number(h.display_str)) {
            smoothing.valid = false;
            gap = true;
            hold_stable_count = 0;
            continue;
        }
        unsigned places = str_decimals(h.display_str);
        history_decimals = places > 6 ? 6 : (int)places;
        reading_expired = false;
        if (mode != h.submode || decimals != places || range != h.range ||
            !history_unit || strcmp(history_unit,h.unit_suffix)) {
            if (history_unit && mode == h.submode)
                history_rescale(meter_unit_scale(history_unit)/meter_unit_scale(h.unit_suffix));
            if (!history_unit || strcmp(history_unit,h.unit_suffix))
                meter_screen_invalidate();
            smoothing.valid = false;
            hold_stable_count = 0;
            mode = h.submode;
            range = h.range;
            decimals = places;
            history_unit = h.unit_suffix;
        }
        float old = filtered_value;
        filtered_value = meter_filter(&smoothing, h.value, places, h.received);
        filtered_seq = h.update_count;
        if (gap) {
            /* Never draw a connecting segment across lost observations.
             * Keep accumulated statistics, restart the visible trace. */
            chart_count = chart_head = 0;
            gap = false;
        }
        meter_update_stats(filtered_value);
        ++measure_stats.accepted;
        changed |= old != filtered_value || meter_layout == METER_LAYOUT_CHART ||
                   meter_layout == METER_LAYOUT_STATS;
    }
    /* The RX task publishes status changes separately. If the wire
     * falls silent, do not keep displaying an old numeric value. Allow
     * extra time for capacitance charging. These are UI timeouts. */
    if (smoothing.valid && xTaskGetTickCount()-smoothing.tick >
                           (mode == 9 ? 15000u : 3000u)) {
        smoothing.valid = false;
        reading_expired = true;
        gap = true;
        changed = true;
    }
    return changed;
}
