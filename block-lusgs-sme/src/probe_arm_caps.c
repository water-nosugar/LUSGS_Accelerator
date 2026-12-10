#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdint.h>
#include <unistd.h>
#if defined(__aarch64__)
#include <sys/auxv.h>
#include <asm/hwcap.h>
#ifndef HWCAP_SVE
#define HWCAP_SVE (1UL << 22)
#endif
#ifndef HWCAP2_SME
#define HWCAP2_SME (1UL << 23)
#endif
#ifndef HWCAP2_SME_F64F64
#define HWCAP2_SME_F64F64 (1UL << 25)
#endif
#ifndef HWCAP2_SME_FA64
#define HWCAP2_SME_FA64 (1UL << 30)
#endif
extern uint64_t probe_rdvl_bytes(void);
extern uint64_t probe_rdsvl_bytes(void);
#endif

int
main(void)
{
    int has_sve = 0, has_sme = 0, has_sme_f64 = 0, has_sme_fa64 = 0;
    uint64_t sve_bits = 0, sme_bits = 0;
    long line_size = sysconf(_SC_LEVEL1_DCACHE_LINESIZE);
    long nproc = sysconf(_SC_NPROCESSORS_ONLN);
#if defined(__aarch64__)
    unsigned long hwcap = getauxval(AT_HWCAP);
    unsigned long hwcap2 = getauxval(AT_HWCAP2);
    has_sve = (hwcap & HWCAP_SVE) != 0;
    has_sme = (hwcap2 & HWCAP2_SME) != 0;
    has_sme_f64 = (hwcap2 & HWCAP2_SME_F64F64) != 0;
    has_sme_fa64 = (hwcap2 & HWCAP2_SME_FA64) != 0;
    if (has_sve)
        sve_bits = probe_rdvl_bytes() * 8;
    if (has_sme)
        sme_bits = probe_rdsvl_bytes() * 8;
#endif
    printf("{\n"
           "  \"arch\": \"%s\",\n"
           "  \"online_cpus\": %ld,\n"
           "  \"dcache_line_bytes\": %ld,\n"
           "  \"has_sve\": %s,\n"
           "  \"has_sme\": %s,\n"
           "  \"has_sme_f64f64\": %s,\n"
           "  \"has_sme_fa64\": %s,\n"
           "  \"sve_bits\": %llu,\n"
           "  \"sme_svl_bits\": %llu\n"
           "}\n",
#if defined(__aarch64__)
           "aarch64",
#elif defined(__x86_64__)
           "x86_64",
#else
           "unknown",
#endif
           nproc, line_size,
           has_sve ? "true" : "false",
           has_sme ? "true" : "false",
           has_sme_f64 ? "true" : "false",
           has_sme_fa64 ? "true" : "false",
           (unsigned long long)sve_bits,
           (unsigned long long)sme_bits);
    return 0;
}
