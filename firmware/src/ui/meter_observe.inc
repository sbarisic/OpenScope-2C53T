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

/* Only scale UI copies. Keep filtering, USB and raw diagnostics in the
 * meter's native units. 0.223 kOhm -> 223 Ohm, 0.2203 kOhm -> 220.3 Ohm. */
static bool resistance_in_ohms(uint8_t mode, const char **unit, float *value, int *places)
{
    if (mode != 6 || !*unit || strcmp(*unit, "kOhm") || *value <= -1 || *value >= 1)
        return false;
    *unit = "Ohm";
    *value *= 1000;
    *places = *places > 3 ? *places - 3 : 0;
    return true;
}

static void format_resistance(meter_reading_t *r)
{
    if (r->submode != 6 || !r->valid || r->result_class != METER_RESULT_NORMAL ||
        !str_is_number(r->display_str)) return;
    int dec = str_decimals(r->display_str);
    if (resistance_in_ohms(r->submode, &r->unit_suffix, &r->value, &dec))
        fmt_float(r->display_str, sizeof r->display_str, r->value, dec);
}

static void history_units(const char *unit, int places)
{
    history_decimals = places > 6 ? 6 : places;
    if (history_unit && !strcmp(history_unit, unit)) return;
    if (history_unit)
        history_rescale(meter_unit_scale(history_unit) / meter_unit_scale(unit));
    history_unit = unit;
}

#ifdef DISPLAY_PIPELINE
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
#ifdef METER_LOG
    meter_log_sync();
#endif
    if (guard_active() || meter_autoselect_is_running()) {
        report_cursor=meter_report_count;
        smoothing.valid=false;
        gap=true;
        return false;
    }
    static uint32_t previous, dropped;
    static uint8_t mode, range, decimals;
    static const char *source_unit;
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
#ifdef METER_LOG
            if (skipped) meter_log_publish(ML_HISTORY_LOSS,h.received,skipped);
            if (dropped!=meter_rx_dropped)
                meter_log_publish(ML_RX_LOSS,h.received,meter_rx_dropped-dropped);
#endif
            dropped = meter_rx_dropped;
        }
        previous = h.update_count;
        if (h.submode != meter_submode || h.result_class != METER_RESULT_NORMAL ||
            !str_is_number(h.display_str) || !h.unit_suffix) {
#ifdef METER_LOG
            meter_log_publish(h.submode==meter_submode && h.result_class==METER_RESULT_OVERLOAD ?
                              ML_OVERLOAD : ML_INVALID,h.received,h.reject_reason);
#endif
            audio_invalid(meter_submode,h.submode==meter_submode && h.result_class==METER_RESULT_OVERLOAD);
            smoothing.valid = false;
            gap = true;
            hold_stable_count = 0;
            continue;
        }
        unsigned places = str_decimals(h.display_str);
        reading_expired = false;
        if (mode != h.submode || decimals != places || range != h.range ||
            !source_unit || strcmp(source_unit, h.unit_suffix)) {
            smoothing.valid = false;
            hold_stable_count = 0;
            if (mode != h.submode) history_unit = NULL;
            mode = h.submode;
            range = h.range;
            decimals = places;
            source_unit = h.unit_suffix;
        }
        float old = filtered_value;
        filtered_value = meter_filter(&smoothing, h.value, places, h.received);
        filtered_seq = h.update_count;
        if (meter_layout==METER_LAYOUT_AUDIO &&
            (fpga_meter_transition_busy() || meter_autoselect_is_running()))
            audio_invalid(mode,false);
        else {
            float scale=meter_unit_scale(h.unit_suffix);
            float count=scale;
            for (unsigned j=0;j<places;j++) count*=.1f;
            audio_report(mode,h.value*scale,filtered_value*scale,count,h.received);
        }
        if (gap) {
            /* Never draw a connecting segment across lost observations.
             * Keep accumulated statistics, restart the visible trace. */
            chart_count = chart_head = 0;
            gap = false;
        }
        float value = filtered_value;
        int dec = (int)places;
        const char *unit = h.unit_suffix;
        resistance_in_ohms(mode, &unit, &value, &dec);
        changed |= !history_unit || strcmp(history_unit, unit);
#ifdef METER_LOG
        meter_log_value(mode,h.received,value,dec,unit);
#endif
        history_units(unit, dec);
        meter_update_stats(value);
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
#ifdef METER_LOG
        meter_log_publish(ML_STALE,xTaskGetTickCount(),0);
#endif
        reading_expired = true;
        gap = true;
        changed = true;
    }
    return changed;
}
#endif
