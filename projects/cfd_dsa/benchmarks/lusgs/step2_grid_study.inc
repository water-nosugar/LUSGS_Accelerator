#include "step2_grid_common.inc"

static uint64_t
grid_time(const Config *cfg)
{
    return cfg->coeff_grid_clock_mhz ? read_serialized_cycle_counter() : read_cycle_counter();
}

static uint64_t
grid_cycles(const Config *cfg, uint64_t elapsed)
{
    return cfg->coeff_grid_clock_mhz ?
        (__uint128_t)elapsed * cfg->coeff_grid_clock_mhz / 2000 : elapsed;
}

static uint64_t
grid_elapsed(const Config *cfg, uint64_t start)
{
    return grid_cycles(cfg, grid_time(cfg) - start);
}

typedef struct {
    CoeffPreprocessDescriptor descriptor;
    CoeffLineSummary summary;
    volatile uint64_t status;
} GridControl;

static void
grid_prepare_output(const Config *cfg, size_t words, double *y, double *dq)
{
    if (!cfg->coeff_sme_packed_spill)
        for (size_t i = 0; i < words; ++i)
            y[i] = NAN;
    for (size_t i = 0; i < words; ++i)
        dq[i] = NAN;
}

static uint64_t
grid_launch(const Config *cfg, const Problem *p, double *y, double *dq,
            GridControl *control, uint64_t round, size_t tile_cells,
            uint64_t *start)
{
    if (!cfg->coeff_grid_core_stats && !tile_cells)
        grid_prepare_output(cfg, p->cells*N, y, dq);
    control->summary = (CoeffLineSummary){0};
    control->status = COEFF_PRE_STATUS_BUSY;
    CoeffPreprocessDescriptor desc = {
        .version = 1, .size = sizeof(desc),
        .flags = COEFF_PRE_COEFF3 | COEFF_PRE_STREAMING_PROGRESS |
            COEFF_PRE_STREAMING_AUTO_RETIRE | COEFF_PRE_DINV_BASE_CONSUMER |
            COEFF_PRE_DINV_DIRECT_BYPASS | COEFF_PRE_LBAR_FORWARD_CONSUMER |
            COEFF_PRE_LBAR_DIRECT_BYPASS | COEFF_PRE_LINE_AUTONOMOUS |
            COEFF_PRE_LINE_BACKWARD_DIRECT | COEFF_PRE_BASE_DIRECT_SOLVE |
            COEFF_PRE_COMPACT_RECORD | COEFF_PRE_PACKED_RECORD |
            COEFF_PRE_WARM_SUMMARY | COEFF_PRE_LOCAL_LU | COEFF_PRE_LOCAL_UBAR |
            COEFF_PRE_LU_FORWARD,
        .generation = 0x200000000ULL + (p->cells+1)*(round-1),
        .d_addr = (uintptr_t)p->d_mat, .l_addr = (uintptr_t)p->l_mat,
        .u_addr = (uintptr_t)p->u_mat, .lu_out_addr = (uintptr_t)&control->status,
        .d_inv_out_addr = (uintptr_t)&control->status,
        .l_bar_out_addr = (uintptr_t)&control->status,
        .u_bar_out_addr = (uintptr_t)p->u_bar, .record_addr = (uintptr_t)&control->summary,
        .pivot_epsilon = cfg->pretransform_diag_epsilon,
        .reserved = {(uintptr_t)p->rhs, cfg->coeff_stream_window, (uintptr_t)dq,
                     (uintptr_t)y, p->cells},
    };
    if (cfg->coeff_sme_packed_input) {
        desc.flags |= COEFF_PRE_PACKED_COLD_INPUT;
        desc.d_addr = (uintptr_t)p->sme_cold_input;
        desc.l_addr = desc.d_addr + 200;
        desc.u_addr = desc.d_addr + 400;
        desc.reserved[0] = desc.d_addr + 600;
    }
    if (tile_cells) {
        desc.flags |= COEFF_PRE_TILE_INPUT;
        desc.cell_id = tile_cells;
    }
    control->descriptor = desc;
    full_barrier();
    if (!tile_cells)
        study_condition_cache(p, cfg);
    gem5_m5_dump_stats();
    *start = grid_time(cfg);
    return coeff_preprocess_launch(&control->descriptor);
}

static int
grid_finish(const Config *cfg, const GridControl *control, uint64_t token,
            uint64_t start, uint64_t begin, uint64_t *solve, uint64_t *core)
{
    if (!token)
        return 0;
    while (control->status == COEFF_PRE_STATUS_BUSY) {}
    uint64_t final;
    do {
        final = coeff_preprocess_wait(token);
    } while (final == COEFF_PRE_STATUS_BUSY);
    const uint64_t stop = grid_time(cfg);
    *solve = grid_cycles(cfg, stop - start);
    *core = grid_cycles(cfg, stop - begin);
    gem5_m5_dump_stats();
    const CoeffLineSummary *summary = &control->summary;
    const CoeffPreprocessDescriptor *desc = &control->descriptor;
    return control->status == COEFF_PRE_STATUS_COMPLETE && final == COEFF_PRE_STATUS_COMPLETE &&
        summary->magic == COEFF_LINE_SUMMARY_MAGIC && summary->generation == desc->generation &&
        summary->cells == desc->reserved[4] && summary->completed == summary->cells && !summary->errors;
}

static int
grid_reference(Problem *p, const Config *cfg, double *y, double *dq,
               double *maximum, double *residual, double *componentwise, double *linear)
{
    Stats stats = {};
    if (!raw_reference_solve(p, &stats, cfg->pretransform_diag_epsilon))
        return 0;
    double scale = 0;
    *maximum = 0;
    const size_t words = p->cells*N;
    for (size_t i = 0; i < words; ++i) {
        if (!isfinite(dq[i]) || (!cfg->coeff_sme_packed_spill && !isfinite(y[i])))
            return 0;
        scale = fmax(scale, fabs(p->dq_raw_ref[i]));
        *maximum = fmax(*maximum, fabs(dq[i] - p->dq_raw_ref[i]));
        if (!cfg->coeff_sme_packed_spill)
            *maximum = fmax(*maximum, fabs(y[i] - p->dq_star_raw_ref[i]));
    }
    // The packed interface exposes only dq. Use the independent forward
    // solution to test (D+U)dq = D y without cancellation from recovering y
    // via the rounded accelerator output. The old path can check both outputs.
    const double *checked_y = cfg->coeff_sme_packed_spill ? p->dq_star_raw_ref : y;
    *residual = INFINITY;
    *componentwise = raw_recurrence_residual_scaled(p, checked_y, dq, residual);
    *linear = raw_jacobian_relative_residual(p, dq);
    const double tolerance = grid_tol*fmax(scale, 1.0e-15);
    if (!isfinite(*linear) || !(*maximum <= tolerance) || !(*residual < 1.0e-15) ||
        (!cfg->coeff_sme_packed_spill && !(*componentwise < 1.0e-15))) {
        fprintf(stderr, "CFD_GRID_FP64_MISMATCH max_abs=%.17g tolerance=%.17g "
                "inner_residual=%.17g inner_componentwise=%.17g\n",
                *maximum, tolerance, *residual, *componentwise);
        return 0;
    }
    return 1;
}

static uint64_t
grid_reference_trajectory(Problem *p, const GridInput *coefficients,
                          const Config *cfg, const double *forcing,
                          double *q, double initial, double *history)
{
    Stats stats = {};
    uint64_t round = 0;
    for (; round < cfg->sweeps; ++round) {
        const double norm = grid_form(p->cells, q, forcing, coefficients, NULL, NULL)/initial;
        if (norm < grid_tol)
            break;
        if (!raw_reference_solve(p, &stats, cfg->pretransform_diag_epsilon))
            return UINT64_MAX;
        for (size_t i = 0; i < p->cells*N; ++i)
            q[i] += p->dq_raw_ref[i];
        history[round] = grid_form(p->cells, q, forcing, NULL, NULL, NULL)/initial;
    }
    return round;
}

static int
run_grid_study(const Config *cfg)
{
    const int converge = !strcmp(cfg->coeff_grid_study, "converge");
    const size_t cells = cfg->cells;
    GridHostMode host = grid_host_mode(cfg->coeff_grid_fast_host);
    // The oracle always reconstructs coefficients and residuals with scalar
    // code. Only its snapshot audit follows the guest's selected format.
    if (cfg->coeff_grid_verify && host > GRID_HOST_SCALAR)
        host = GRID_HOST_NO_HASH;
    const size_t tile_cells = cfg->coeff_grid_verify ? 0 : cfg->coeff_grid_tile_cells;
    if (host == GRID_HOST_INVALID ||
        (!converge && strcmp(cfg->coeff_grid_study, "throughput")) ||
        !cfg->coeff_grid_output || !cells || cells > SIZE_MAX/1024 ||
        cfg->lines != 1 || !cfg->check || !cfg->coeff_local_ubar ||
        cfg->coeff_publish_lu || cfg->coefficient_update_interval != 1 ||
        cfg->coeff_line_cache_allowed || !cfg->coeff_warm_summary ||
        cfg->coeff_local_ubar_spill_cells >= cells ||
        (tile_cells && (!cfg->coeff_sme_packed_input ||
            strcmp(cfg->coeff_study_cache, "legacy") || tile_cells < 32 ||
            tile_cells > 512 || (tile_cells & (tile_cells-1))))) {
        fputs("invalid cold-summary grid study configuration\n", stderr);
        return 0;
    }
#if defined(__aarch64__) && !defined(__ARM_FEATURE_SVE)
    if (host == GRID_HOST_SVE) {
        fputs("grid SVE host mode requires a SVE-enabled build\n", stderr);
        return 0;
    }
#endif
    if (!cfg->coeff_grid_verify)
        grid_report_execution(host, cfg->pretransform_diag_epsilon);
    const size_t words = cells*N;
    Problem p = {.lines = 1, .cells = cells};
    if (cfg->coeff_sme_packed_input && !cfg->coeff_grid_verify) {
        if (tile_cells)
            p.sme_cold_input = grid_buffer(2*tile_cells*SmeColdInputWords);
        else
            allocate_sme_cold_input(&p);
    } else {
        p.d_mat = grid_buffer(cells*N*N);
        p.l_mat = grid_buffer(cells*N*N);
        p.u_mat = grid_buffer(cells*N*N);
        p.rhs = grid_buffer(words);
    }
    if (cfg->coeff_grid_verify) {
        p.dq_star_raw_ref = grid_buffer(words);
        p.dq_raw_ref = grid_buffer(words);
    }
    // The legacy descriptor needs an address even for an empty spill prefix.
    const size_t spill_words = cfg->coeff_sme_packed_spill ?
        cfg->coeff_local_ubar_spill_cells*(N*N+N) : cells*N*N;
    p.u_bar = grid_buffer(spill_words ? spill_words : 8);
    double *y = grid_buffer(words);
    double *dq = grid_buffer(words);
    GridControl control;
    double *q = xcalloc(words, sizeof(double), "grid_state");
    double *forcing = xcalloc(words, sizeof(double), "grid_forcing");
    double *target = grid_buffer(words);
    double *history = xcalloc(cfg->sweeps, sizeof(double), "grid_history");
    GridInput coefficients = {p.d_mat, p.l_mat, p.u_mat, p.rhs, p.sme_cold_input};
    grid_make_target(cells, target);
    grid_form(cells, target, NULL, NULL, NULL, forcing);
    // In convergence mode the exact post-update residual also supplies
    // the next iteration's RHS. A Tile launches only after this stop test.
    double *prepared_rhs = host >= GRID_HOST_DEFERRED && converge ? grid_buffer(words) : NULL;
    const double initial = grid_host_residual(host, cells, q, forcing, prepared_rhs);
    const int core_stats = cfg->coeff_grid_core_stats && !cfg->coeff_grid_verify;
    uint64_t state_hash = host != GRID_HOST_SCALAR ? grid_state_hash(cells, q) : 0;
    GridRound pending = {0};
    double outer = 1.0;
    uint64_t rounds = 0;
    int valid = isfinite(initial) && initial > 0;
    for (; valid && rounds < cfg->sweeps; ++rounds) {
        if (converge && outer < grid_tol)
            break;
        if (!cfg->coeff_grid_verify && (cfg->coeff_grid_core_stats || tile_cells))
            grid_prepare_output(cfg, words, y, dq);
        GridSnapshot snap = grid_snapshot_start(host, cells, rounds+1, state_hash);
        if (core_stats)
            gem5_m5_dump_stats();
        const uint64_t begin = grid_time(cfg);
        GridCycles times = {0};
        double max_abs = 0, inner = 0, componentwise = 0, linear = 0;
        uint64_t token = 0, submit = 0;
        if (tile_cells) {
            double squared = 0;
            uint64_t released = 0;
            for (size_t first = 0; first < cells; first += tile_cells) {
                const size_t end = cells - first < tile_cells ? cells : first + tile_cells;
                if (first >= 2*tile_cells) {
                    const size_t required = first - tile_cells;
                    while (released < required)
                        released = coeff_preprocess_tile(token, 0);
                    if (released == UINT64_MAX)
                        break;
                }
                GridInput tile = {.packed = p.sme_cold_input +
                    (first % (2*tile_cells))*SmeColdInputWords};
                const uint64_t form_start = first ? grid_time(cfg) : begin;
                squared = grid_host_range(host, cells, first, end, q, forcing, &tile,
                                          snap.input, squared, prepared_rhs, NULL);
                times.assemble += grid_elapsed(cfg, form_start);
                if (!first) {
                    token = grid_launch(cfg, &p, y, dq, &control, snap.round,
                                        tile_cells, &submit);
                    if (!token)
                        break;
                } else {
                    spm_input_release();
                    do {
                        released = coeff_preprocess_tile(token, end);
                    } while (released == UINT64_MAX - 1);
                    if (released == UINT64_MAX)
                        break;
                }
            }
            snap.outer_relative = prepared_rhs ? outer : sqrt(squared)/initial;
            if (token && released == UINT64_MAX)
                coeff_preprocess_cancel(token);
        } else {
            const double squared = grid_host_range(host, cells, 0, cells, q, forcing,
                &coefficients, snap.input, 0, prepared_rhs, NULL);
            snap.outer_relative = prepared_rhs ? outer : sqrt(squared)/initial;
            times.assemble = grid_elapsed(cfg, begin);
            if (!cfg->coeff_grid_verify)
                token = grid_launch(cfg, &p, y, dq, &control, snap.round, 0, &submit);
        }
        if (cfg->coeff_grid_verify) {
            valid = grid_snapshot(cfg->coeff_grid_output, cfg->coeff_grid_verify,
                                  cfg->coeff_sme_packed_spill, &snap, y, dq) &&
                snap.output_digest == (grid_digest(dq, 1, cells) +
                    (cfg->coeff_sme_packed_spill ? 0 : grid_digest(y, 0, cells))) &&
                grid_reference(&p, cfg, y, dq, &max_abs, &inner, &componentwise, &linear);
        } else {
            valid = grid_finish(cfg, &control, token, submit, begin, &times.solve, &times.core);
        }
        if (!valid) {
            fprintf(stderr, "CFD_GRID_ROUND_FAILED round=%lu\n", (unsigned long)snap.round);
            break;
        }
        const int defer_norm = host >= GRID_HOST_DEFERRED && !converge &&
                               rounds+1 < cfg->sweeps;
        const uint64_t update_start = grid_time(cfg);
        if (host >= GRID_HOST_DEFERRED) {
            grid_apply_dq(host, cells, q, dq);
            const uint64_t apply_done = grid_time(cfg);
            times.apply = grid_cycles(cfg, apply_done-update_start);
            if (!defer_norm) {
                outer = grid_host_residual(host, cells, q, forcing, prepared_rhs)/initial;
                times.residual = grid_elapsed(cfg, apply_done);
            }
        } else {
            outer = grid_update(cells, q, dq, forcing)/initial;
        }
        const uint64_t update_stop = grid_time(cfg);
        times.update = grid_cycles(cfg, update_stop - update_start);
        times.iteration = grid_cycles(cfg, update_stop - begin);
        valid = isfinite(snap.outer_relative) && (defer_norm || isfinite(outer));
        // Keep validation and its reads of y, dq and q past the timed update.
        if (!cfg->coeff_grid_verify && valid) {
            snap.output_digest = grid_digest(dq, 1, cells) +
                (cfg->coeff_sme_packed_spill ? 0 : grid_digest(y, 0, cells));
            valid = grid_snapshot(cfg->coeff_grid_output, 0, cfg->coeff_sme_packed_spill,
                                  &snap, y, dq);
        }
        if (!valid) {
            fprintf(stderr, "CFD_GRID_ROUND_FAILED round=%lu\n", (unsigned long)snap.round);
            break;
        }
        if (host != GRID_HOST_SCALAR)
            state_hash = grid_state_hash(cells, q);
        grid_report_previous(&pending, snap.outer_relative, host, core_stats);
        if (defer_norm) {
            pending = (GridRound){.snap = snap, .cycles = times};
        } else {
            history[rounds] = outer;
            grid_report_round(&snap, outer, &times, host, core_stats);
            if (cfg->coeff_grid_verify)
                printf(" max_abs=%.17g inner_residual=%.17g inner_componentwise=%.17g"
                       " jacobian_relative_residual=%.17g",
                       max_abs, inner, componentwise, linear);
            putchar('\n');
        }
        fflush(stdout);
    }
    if (converge)
        valid &= outer < grid_tol;
    double target_error = 0;
    for (size_t i = 0; i < words; ++i)
        target_error = fmax(target_error, fabs(q[i]-target[i]));
    if (cfg->coeff_grid_verify && valid && converge) {
        double *cpu_q = xcalloc(words, sizeof(double), "grid_cpu_state");
        double *cpu_history = xcalloc(cfg->sweeps, sizeof(double), "grid_cpu_history");
        const uint64_t cpu_rounds = grid_reference_trajectory(&p, &coefficients, cfg, forcing,
                                                             cpu_q, initial, cpu_history);
        double curve_error = 0, state_error = 0;
        for (uint64_t i = 0; i < rounds; ++i)
            curve_error = fmax(curve_error, fabs(history[i]-cpu_history[i]));
        for (size_t i = 0; i < words; ++i)
            state_error = fmax(state_error, fabs(q[i]-cpu_q[i]));
        // The nonlinear stopping test is a relative L2 residual. The known
        // solution check bounds the absolute infinity norm of the state error.
        valid &= (cpu_rounds == rounds && curve_error <= 1e-13 &&
                  state_error <= 1e-12 && target_error <= grid_target_tol);
        printf("CFD_GRID_CPU_TRAJECTORY rounds=%lu curve_max_abs=%.17g state_max_abs=%.17g\n",
            (unsigned long)cpu_rounds, curve_error, state_error);
        free(cpu_history);
        free(cpu_q);
    }
    printf("CFD_GRID_DONE cells=%lu rounds=%lu relative_residual=%.17g target_max_abs=%.17g valid=%d\n",
        (unsigned long)cells, (unsigned long)rounds, outer, target_error, valid);
    free(prepared_rhs);
    free(history);
    free(target);
    free(forcing);
    free(q);
    free(y);
    free(dq);
    free_problem(&p);
    return valid;
}
