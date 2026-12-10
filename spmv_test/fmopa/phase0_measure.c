#define _GNU_SOURCE
#include <inttypes.h>
#include <linux/perf_event.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>

#define CAP_SVE (1UL << 22)
#define CAP_SME (1UL << 23)
#define CAP_F64 (1UL << 25)
#define CAP_F32 (1UL << 29)
#define CAP_FA64 (1UL << 30)

typedef double loop(unsigned long, const double *, double *);
extern loop phase0_sm, phase0_sv, phase0_mix, phase0_za_direct, phase0_za_mova;
extern loop phase0_max_normal, phase0_max_stream, phase0_sum_normal, phase0_sum_stream;
extern loop phase0_rqd_normal, phase0_rqd_stream, phase0_s_one, phase0_s_four, phase0_s_read;

enum { GROUPS = 4096, ROUNDS = 31, BLOCKS = 8, WIDTH = 5 };

struct Probe {
    const char *name;
    loop *run;
    unsigned long requires;
    unsigned fmops, fmls, other;
    double expected;
    int transpose;
};

static int
validate_transpose(const double *input, const double *output)
{
    for (size_t tile = 0; tile < BLOCKS; ++tile)
        for (size_t i = 0; i < WIDTH; ++i)
            for (size_t j = 0; j < WIDTH; ++j)
                if (output[tile * WIDTH * WIDTH + j * WIDTH + i] !=
                    input[tile * WIDTH * WIDTH + i * WIDTH + j])
                    return 0;
    return 1;
}

static double
fp32_readback(unsigned groups)
{
    float result = -0x1p-20f;
    for (unsigned i = 1; i < groups * 64; ++i)
        result = fmaf(-result, 0x1p-20f, result);
    return result;
}

int
main(int argc, char **argv)
{
    int check_only = argc == 2 && strcmp(argv[1], "--check") == 0;
    if (argc != 1 && !check_only) {
        fprintf(stderr, "usage: %s [--check]\n", argv[0]);
        return 2;
    }
    const unsigned groups = check_only ? 16 : GROUPS;
    const unsigned long caps = getauxval(AT_HWCAP2);
    if (!(getauxval(AT_HWCAP) & CAP_SVE) ||
        (caps & (CAP_SME | CAP_F64)) != (CAP_SME | CAP_F64) ||
        prctl(51, 0L, 0L, 0L, 0L) % 65536 != 64 ||
        prctl(64, 0L, 0L, 0L, 0L) % 65536 != 64) {
        fputs("Requires 512-bit SVE and FP64 SME\n", stderr);
        return 2;
    }

    const struct Probe probes[] = {
        {"fp64_fmops", phase0_sm, 0, 64, 0, 0, -(double)groups * 8, 0},
        {"streaming_fmls", phase0_sv, 0, 0, 64, 0, -(double)groups * 8, 0},
        {"mixed_fmops_fmls", phase0_mix, 0, 64, 64, 0, -(double)groups * 16, 0},
        {"transpose_direct_za", phase0_za_direct, 0, 0, 0, 80, 1, 1},
        {"transpose_z_mova", phase0_za_mova, 0, 0, 0, 80, 1, 1},
        {"fmaxv_normal", phase0_max_normal, 0, 0, 0, 64, 1, 0},
        {"fmaxv_streaming", phase0_max_stream, CAP_FA64, 0, 0, 64, 1, 0},
        {"faddv_normal", phase0_sum_normal, 0, 0, 0, 64, 2, 0},
        {"faddv_streaming", phase0_sum_stream, CAP_FA64, 0, 0, 64, 2, 0},
        {"ld1rqd_normal", phase0_rqd_normal, 0, 0, 0, 64, 1, 0},
        {"ld1rqd_streaming", phase0_rqd_stream, CAP_FA64, 0, 0, 64, 1, 0},
        {"fp32_one_tile", phase0_s_one, CAP_F32, 64, 0, 0, -(double)groups * 64, 0},
        {"fp32_four_tiles", phase0_s_four, CAP_F32, 64, 0, 0, -(double)groups * 16, 0},
        {"fp32_readback", phase0_s_read, CAP_F32, 64, 0, 64, fp32_readback(groups), 0},
    };
    enum { COUNT = sizeof(probes) / sizeof(probes[0]) };
    unsigned active[COUNT], count = 0;
    for (unsigned p = 0; p < COUNT; ++p) {
        if ((caps & probes[p].requires) == probes[p].requires)
            active[count++] = p;
        else
            fprintf(stderr, "Skipping %s (missing HWCAP2 0x%lx)\n",
                    probes[p].name, probes[p].requires);
    }
    _Alignas(64) double input[BLOCKS * WIDTH * WIDTH], output[BLOCKS * WIDTH * WIDTH];
    for (size_t i = 0; i < sizeof(input) / sizeof(input[0]); ++i)
        input[i] = (double)i + 1;

    if (check_only) {
        for (unsigned p = 0; p < count; ++p) {
            const struct Probe *probe = &probes[active[p]];
            const double checksum = probe->run(groups, input, output);
            if (checksum != probe->expected ||
                (probe->transpose && !validate_transpose(input, output))) {
                fprintf(stderr, "%s: invalid checksum %.17g expected %.17g\n",
                        probe->name, checksum, probe->expected);
                return 3;
            }
            printf("%s PASS\n", probe->name);
        }
        return 0;
    }
    struct perf_event_attr attr = {
        .type = PERF_TYPE_HARDWARE, .size = sizeof(attr),
        .config = PERF_COUNT_HW_CPU_CYCLES, .disabled = 1, .pinned = 1,
        .exclude_kernel = 1, .exclude_hv = 1,
        .read_format = PERF_FORMAT_TOTAL_TIME_ENABLED | PERF_FORMAT_TOTAL_TIME_RUNNING
    };
    int fd = syscall(SYS_perf_event_open, &attr, 0, -1, -1, 0);
    if (fd < 0) {
        perror("perf_event_open cycles:u");
        return 2;
    }

    uint64_t before[3] = {0};
    puts("round,probe,groups,fmops,fmls,other,cycles,enabled_ns,running_ns,checksum");
    for (unsigned round = 0; round <= ROUNDS; ++round) {
        for (unsigned slot = 0; slot < count; ++slot) {
            const struct Probe *probe = &probes[active[(slot + round) % count]];
            if (ioctl(fd, PERF_EVENT_IOC_RESET, 0) < 0 ||
                ioctl(fd, PERF_EVENT_IOC_ENABLE, 0) < 0) {
                perror("PMU ioctl");
                return 2;
            }
            double checksum = probe->run(groups, input, output);
            uint64_t value[3];
            if (ioctl(fd, PERF_EVENT_IOC_DISABLE, 0) < 0 ||
                read(fd, value, sizeof(value)) != sizeof(value)) {
                perror("PMU sample");
                return 2;
            }
            uint64_t enabled = value[1] - before[1], running = value[2] - before[2];
            before[1] = value[1];
            before[2] = value[2];
            if (!running || !value[0] || running != enabled || checksum != probe->expected ||
                (probe->transpose && !validate_transpose(input, output))) {
                fprintf(stderr, "%s: invalid sample, checksum %.17g expected %.17g, "
                        "PMU running/enabled %" PRIu64 "/%" PRIu64 "\n",
                        probe->name, checksum, probe->expected, running, enabled);
                return 3;
            }
            if (round)
                printf("%u,%s,%u,%u,%u,%u,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%.17g\n",
                       round, probe->name, groups, probe->fmops * groups, probe->fmls * groups,
                       probe->other * groups, value[0], enabled, running, checksum);
        }
    }
    close(fd);
    return fflush(stdout) != 0;
}
