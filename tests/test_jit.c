#include "harness.h"

#include <stdlib.h>

DECLARE_PROGRAM(arith);
DECLARE_PROGRAM(loop);
DECLARE_PROGRAM(condbr);
DECLARE_PROGRAM(csel_ops);
DECLARE_PROGRAM(bl_sub);
DECLARE_PROGRAM(simd_fp);
DECLARE_PROGRAM(stolen);
DECLARE_PROGRAM(pcrel);
DECLARE_PROGRAM(long_block);
DECLARE_PROGRAM(pstate_bits);
DECLARE_PROGRAM(pac);
DECLARE_PROGRAM(eor3_portable);
DECLARE_PROGRAM(dotprod_portable);
DECLARE_PROGRAM(sha3_misc_portable);
extern const char jit_programs_begin[], jit_programs_finish[];

static const TestProgram programs[] = {
    TEST_PROGRAM(arith),   TEST_PROGRAM(loop),   TEST_PROGRAM(condbr),
    TEST_PROGRAM(csel_ops), TEST_PROGRAM(bl_sub), TEST_PROGRAM(simd_fp),
    TEST_PROGRAM(stolen),  TEST_PROGRAM(pcrel),  TEST_PROGRAM(long_block), TEST_PROGRAM(pstate_bits),
};

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    static HvMachine m;
    if (hv_machine_init(&m, 4 << 20) != 0) {
        printf("machine init failed\n");
        return 1;
    }
    /* The programs' own text is guest RAM at PA = host address, so ADR and
       pointer values agree with the native run. */
    hv_machine_add_ram(&m, (uint64_t)(uintptr_t)jit_programs_begin, jit_programs_finish - jit_programs_begin,
                       (void *)jit_programs_begin, 1);
    uint8_t *stack = aligned_alloc(16384, 65536);
    hv_machine_add_ram(&m, (uint64_t)(uintptr_t)stack, 65536, stack, 0);
    uint64_t sp = (uint64_t)(uintptr_t)stack + 32768;

    m.trace = getenv("HV_TRACE") != NULL;
    int failed = 0;
    size_t count = sizeof programs / sizeof programs[0];
    for (size_t i = 0; i < count; i++) {
        const TestProgram *p = &programs[i];
        /* Two seeds per program: one with flags clear, one with NZCV set going in. */
        for (int variant = 0; variant < 2; variant++) {
            static HvCpu init, native, jit;
            memset(&init, 0, sizeof init);
            seed_cpu(&init, i * 2 + variant + 1, sp);
            if (variant) init.nzcv = 0xa0000000;
            run_native(p, &init, &native, NULL);
            int bad = run_jit(&m, p, &init, &jit, NULL);
            if (!bad) bad = compare_cpus(p->name, &native, &jit);
            printf("%-12s seed %d: %s\n", p->name, variant, bad ? "FAIL" : "ok");
            failed += bad != 0;
        }
    }
    /* PAC: compare against the inputs, with canonical pointers in the registers. */
    {
        static HvCpu init, jit;
        static const TestProgram pac_prog = TEST_PROGRAM(pac);
        memset(&init, 0, sizeof init);
        seed_cpu(&init, 99, sp);
        for (int r = 0; r < 31; r++) init.x[r] = r & 1 ? 0xfffffe0007123450ull + r * 8 : 0x100004000ull + r * 8;
        int bad = run_jit(&m, &pac_prog, &init, &jit, NULL);
        HvCpu want = init;
        want.x[4] = 0;
        want.x[9] = init.x[30];  /* RETAB came back here, so x30 was restored */
        want.x[10] = init.x[30];
        if (!bad) bad = compare_cpus("pac", &want, &jit);
        printf("%-12s       : %s\n", "pac", bad ? "FAIL" : "ok");
        failed += bad != 0;
    }
    /* EOR3: compare against scalar XOR, without executing SHA3 on the host. */
    {
        static HvCpu init, want, jit;
        static const TestProgram prog = TEST_PROGRAM(eor3_portable);
        static const unsigned regs[][4] = {{1, 2, 1, 19}, {0, 2, 3, 4}, {5, 5, 6, 7}, {8, 9, 10, 8}, {11, 11, 11, 12}, {13, 13, 14, 13}, {15, 16, 15, 15}, {17, 17, 17, 17}, {18, 19, 19, 20}, {31, 30, 29, 31}, {21, 22, 23, 23}};
        for (int variant = 0; variant < 2; variant++) {
            memset(&init, 0, sizeof init);
            seed_cpu(&init, 123 + variant, sp);
            init.nzcv = variant ? 0xa0000000 : 0;
            want = init;
            for (size_t i = 0; i < sizeof regs / sizeof regs[0]; i++) {
                const unsigned *r = regs[i];
                want.v[r[0]] = want.v[r[1]] ^ want.v[r[2]] ^ want.v[r[3]];
            }
            int bad = run_jit(&m, &prog, &init, &jit, NULL);
            if (!bad) bad = compare_cpus("eor3", &want, &jit);
            printf("eor3 seed %d: %s\n", variant, bad ? "FAIL" : "ok");
            failed += bad != 0;
        }
    }
    /* Dot products: independent scalar oracle, modulo-32-bit accumulation.
       Include extreme unsigned/signed bytes, aliases and upper-half clearing. */
    {
        static HvCpu init, want, jit;
        static const TestProgram prog = TEST_PROGRAM(dotprod_portable);
        static const int ops[][6] = {{2, 0, 1, 1, 1, -1}, {0, 0, 1, 1, 0, -1}, {1, 0, 1, 0, 1, -1}, {31, 31, 31, 0, 0, -1}, {8, 9, 10, 1, 1, 0}, {11, 11, 12, 1, 0, 1}, {13, 14, 13, 0, 1, 2}, {15, 15, 15, 0, 0, 3}, {16, 17, 31, 1, 1, 3}, {18, 19, 20, 0, 1, 0}, {21, 22, 23, 1, 0, 2}, {24, 25, 26, 0, 0, 1}};
        for (int variant = 0; variant < 4; variant++) {
            memset(&init, 0, sizeof init);
            seed_cpu(&init, 200 + variant, sp);
            if (variant >= 2) for (unsigned v = 0; v < 32; ++v)
                init.v[v] = variant == 2 ? ~(__uint128_t)0 :
                    ((__uint128_t)0x8080808080808080ull << 64) | 0x8080808080808080ull;
            init.nzcv = variant & 1 ? 0xa0000000 : 0;
            want = init;
            for (size_t i = 0; i < sizeof ops / sizeof ops[0]; i++) {
                const int *o = ops[i];
                __uint128_t acc = want.v[o[0]], n = want.v[o[1]], m = want.v[o[2]], out = 0;
                for (int j = 0; j < (o[3] ? 4 : 2); j++) {
                    uint32_t sum = (uint32_t)(acc >> (32*j));
                    int ml = o[5] < 0 ? j : o[5];
                    for (int b = 0; b < 4; b++) {
                        unsigned a = (unsigned)(n >> (32*j+8*b)) & 255u;
                        unsigned c = (unsigned)(m >> (32*ml+8*b)) & 255u;
                        int av = o[4] || a < 128 ? (int)a : (int)a - 256;
                        int cv = o[4] || c < 128 ? (int)c : (int)c - 256;
                        sum += (uint32_t)(av * cv);
                    }
                    out |= (__uint128_t)sum << (32*j);
                }
                want.v[o[0]] = out;
            }
            int bad = run_jit(&m, &prog, &init, &jit, NULL);
            if (!bad) bad = compare_cpus("dotprod", &want, &jit);
            printf("dotprod seed %d: %s\n", variant, bad ? "FAIL" : "ok");
            failed += bad != 0;
        }
    }
    /* SHA3 bit operations: independent 64-bit lane rotates and Boolean oracle. */
    {
        static HvCpu init, want, jit;
        static const TestProgram prog = TEST_PROGRAM(sha3_misc_portable);
        static const unsigned ops[][5] = {{0, 2, 0, 1, 3}, {0, 4, 4, 5, 6}, {0, 7, 8, 7, 7}, {0, 31, 31, 31, 31}, {1, 9, 9, 10, 0}, {1, 11, 12, 11, 0}, {1, 13, 13, 13, 0}, {2, 14, 15, 16, 0}, {2, 17, 17, 18, 1}, {2, 19, 20, 19, 63}, {2, 21, 21, 21, 32}, {2, 22, 23, 24, 37}};
        for (int variant = 0; variant < 2; variant++) {
            memset(&init, 0, sizeof init);
            seed_cpu(&init, 300 + variant, sp);
            init.nzcv = variant ? 0xa0000000 : 0;
            want = init;
            for (size_t i = 0; i < sizeof ops / sizeof ops[0]; i++) {
                const unsigned *o = ops[i];
                __uint128_t n = want.v[o[2]], m = want.v[o[3]], out = 0;
                if (o[0] == 0) out = n ^ (m & ~want.v[o[4]]);
                else for (unsigned j = 0; j < 2; j++) {
                    uint64_t a = (uint64_t)(n >> (64*j)), b = (uint64_t)(m >> (64*j)), r;
                    if (o[0] == 1) r = a ^ ((b << 1) | (b >> 63));
                    else {
                        unsigned s = o[4];
                        r = a ^ b;
                        if (s) r = (r >> s) | (r << (64-s));
                    }
                    out |= (__uint128_t)r << (64*j);
                }
                want.v[o[1]] = out;
            }
            int bad = run_jit(&m, &prog, &init, &jit, NULL);
            if (!bad) bad = compare_cpus("sha3-misc", &want, &jit);
            printf("sha3-misc seed %d: %s\n", variant, bad ? "FAIL" : "ok");
            failed += bad != 0;
        }
    }
    /* Again with a JIT region so small that it fills (and everything is flushed)
       in the middle of a program, chains pending and all. */
    {
        static HvMachine small;
        if (hv_machine_init(&small, 1024) != 0) return 1;
        hv_machine_add_ram(&small, (uint64_t)(uintptr_t)jit_programs_begin, jit_programs_finish - jit_programs_begin,
                           (void *)jit_programs_begin, 1);
        hv_machine_add_ram(&small, (uint64_t)(uintptr_t)stack, 65536, stack, 0);
        for (size_t i = 0; i < count; i++) {
            static HvCpu init, native, jit;
            memset(&init, 0, sizeof init);
            seed_cpu(&init, i * 2 + 1, sp);
            run_native(&programs[i], &init, &native, NULL);
            int bad = run_jit(&small, &programs[i], &init, &jit, NULL);
            if (!bad) bad = compare_cpus(programs[i].name, &native, &jit);
            if (bad) printf("%-12s with a full JIT region: FAIL\n", programs[i].name);
            failed += bad != 0;
        }
        printf("with a 1 KB JIT region: %llu flushes\n", (unsigned long long)small.stats.block_flushes);
    }
    printf("%zu programs x 2 seeds, %d failures, %d blocks translated\n", count, failed, m.nblocks);
    return failed != 0;
}
