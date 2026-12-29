/*
 * Copyright (C) 2019 Intel Corporation.  All rights reserved.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

#include "../wasm_runtime_common.h"
#include "../wasm_exec_env.h"

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-non-prototype"
#endif

#if !defined(BUILD_TARGET_X86_64) && !defined(BUILD_TARGET_AMD_64)

void
invokeNative(void (*native_code)(), uint32 argv[], uint32 argc)
{
    bh_assert(argc >= sizeof(WASMExecEnv *) / sizeof(uint32));

    switch (argc) {
        case 0:
            native_code();
            break;
        case 1:
            native_code(argv[0]);
            break;
        case 2:
            native_code(argv[0], argv[1]);
            break;
        case 3:
            native_code(argv[0], argv[1], argv[2]);
            break;
        case 4:
            native_code(argv[0], argv[1], argv[2], argv[3]);
            break;
        case 5:
            native_code(argv[0], argv[1], argv[2], argv[3], argv[4]);
            break;
        case 6:
            native_code(argv[0], argv[1], argv[2], argv[3], argv[4], argv[5]);
            break;
        case 7:
            native_code(argv[0], argv[1], argv[2], argv[3], argv[4], argv[5],
                        argv[6]);
            break;
        case 8:
            native_code(argv[0], argv[1], argv[2], argv[3], argv[4], argv[5],
                        argv[6], argv[7]);
            break;
        case 9:
            native_code(argv[0], argv[1], argv[2], argv[3], argv[4], argv[5],
                        argv[6], argv[7], argv[8]);
            break;
        case 10:
            native_code(argv[0], argv[1], argv[2], argv[3], argv[4], argv[5],
                        argv[6], argv[7], argv[8], argv[9]);
            break;
        case 11:
            native_code(argv[0], argv[1], argv[2], argv[3], argv[4], argv[5],
                        argv[6], argv[7], argv[8], argv[9], argv[10]);
            break;
        case 12:
            native_code(argv[0], argv[1], argv[2], argv[3], argv[4], argv[5],
                        argv[6], argv[7], argv[8], argv[9], argv[10], argv[11]);
            break;
        case 13:
            native_code(argv[0], argv[1], argv[2], argv[3], argv[4], argv[5],
                        argv[6], argv[7], argv[8], argv[9], argv[10], argv[11],
                        argv[12]);
            break;
        case 14:
            native_code(argv[0], argv[1], argv[2], argv[3], argv[4], argv[5],
                        argv[6], argv[7], argv[8], argv[9], argv[10], argv[11],
                        argv[12], argv[13]);
            break;
        case 15:
            native_code(argv[0], argv[1], argv[2], argv[3], argv[4], argv[5],
                        argv[6], argv[7], argv[8], argv[9], argv[10], argv[11],
                        argv[12], argv[13], argv[14]);
            break;
        case 16:
            native_code(argv[0], argv[1], argv[2], argv[3], argv[4], argv[5],
                        argv[6], argv[7], argv[8], argv[9], argv[10], argv[11],
                        argv[12], argv[13], argv[14], argv[15]);
            break;
        case 17:
            native_code(argv[0], argv[1], argv[2], argv[3], argv[4], argv[5],
                        argv[6], argv[7], argv[8], argv[9], argv[10], argv[11],
                        argv[12], argv[13], argv[14], argv[15], argv[16]);
            break;
        case 18:
            native_code(argv[0], argv[1], argv[2], argv[3], argv[4], argv[5],
                        argv[6], argv[7], argv[8], argv[9], argv[10], argv[11],
                        argv[12], argv[13], argv[14], argv[15], argv[16],
                        argv[17]);
            break;
        case 19:
            native_code(argv[0], argv[1], argv[2], argv[3], argv[4], argv[5],
                        argv[6], argv[7], argv[8], argv[9], argv[10], argv[11],
                        argv[12], argv[13], argv[14], argv[15], argv[16],
                        argv[17], argv[18]);
            break;
        case 20:
            native_code(argv[0], argv[1], argv[2], argv[3], argv[4], argv[5],
                        argv[6], argv[7], argv[8], argv[9], argv[10], argv[11],
                        argv[12], argv[13], argv[14], argv[15], argv[16],
                        argv[17], argv[18], argv[19]);
            break;
        default:
        {
            /* FIXME: If this happen, add more cases. */
            WASMExecEnv *exec_env = *(WASMExecEnv **)argv;
            WASMModuleInstanceCommon *module_inst = exec_env->module_inst;
            wasm_runtime_set_exception(
                module_inst,
                "the argument number of native function exceeds maximum");
            return;
        }
    }
}

#else /* x86_64: Nova C trampoline replacing the MASM/source assembly */
#include "../wasm_runtime_common.h"
#include "../wasm_exec_env.h"

uint64_t
invokeNative(void (*native_code)(void), uint64_t *args, uint64_t n_stacks)
{
    typedef uint64_t (*NativeFn4)(uint64_t, uint64_t, uint64_t, uint64_t);
    typedef uint64_t (*NativeFn5)(uint64_t, uint64_t, uint64_t, uint64_t,
                                  uint64_t);
    typedef uint64_t (*NativeFn6)(uint64_t, uint64_t, uint64_t, uint64_t,
                                  uint64_t, uint64_t);
    typedef uint64_t (*NativeFn7)(uint64_t, uint64_t, uint64_t, uint64_t,
                                  uint64_t, uint64_t, uint64_t);
    typedef uint64_t (*NativeFn8)(uint64_t, uint64_t, uint64_t, uint64_t,
                                  uint64_t, uint64_t, uint64_t, uint64_t);
#if defined(_WIN32) || defined(_WIN32_)
    /* Windows x64: 4 float-slot positions live before the integer slots, and
       the integer register slots are also 4. Extra arguments follow in the
       stack area (reported through n_stacks). */
    enum { NOVA_INT_BASE = 4, NOVA_REG_INTS = 4 };
    const uint64_t* ints = args + NOVA_INT_BASE;
    const uint64_t* stacks = ints + NOVA_REG_INTS;
    switch (n_stacks) {
        case 0:
            return ((NativeFn4)native_code)(ints[0], ints[1], ints[2],
                                            ints[3]);
        case 1:
            return ((NativeFn5)native_code)(ints[0], ints[1], ints[2],
                                            ints[3], stacks[0]);
        case 2:
            return ((NativeFn6)native_code)(ints[0], ints[1], ints[2],
                                            ints[3], stacks[0], stacks[1]);
        case 3:
            return ((NativeFn7)native_code)(ints[0], ints[1], ints[2],
                                            ints[3], stacks[0], stacks[1],
                                            stacks[2]);
        default:
            return 0;
    }
#else
    /* SysV x64: 8 float/vector register slots live before 6 integer register
       slots; extra arguments follow in the stack area. */
    enum { NOVA_INT_BASE = 8, NOVA_REG_INTS = 6 };
    const uint64_t* ints = args + NOVA_INT_BASE;
    const uint64_t* stacks = ints + NOVA_REG_INTS;
    switch (n_stacks) {
        case 0:
            return ((NativeFn6)native_code)(ints[0], ints[1], ints[2],
                                            ints[3], ints[4], ints[5]);
        case 1:
            return ((NativeFn7)native_code)(ints[0], ints[1], ints[2],
                                            ints[3], ints[4], ints[5],
                                            stacks[0]);
        case 2:
            return ((NativeFn8)native_code)(ints[0], ints[1], ints[2],
                                            ints[3], ints[4], ints[5],
                                            stacks[0], stacks[1]);
        default:
            return 0;
    }
#endif
}

#endif

#if defined(__clang__)
#pragma clang diagnostic pop
#endif
