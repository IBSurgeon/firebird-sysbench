/*
   Copyright (C) 2026 sysbench contributors

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; either version 2 of the License, or
   (at your option) any later version.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program; if not, write to the Free Software
   Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
*/

/*
  The subset of the Concurrency Kit atomic primitives (ck_pr.h) that sysbench
  and ck_ring.h use, written with MSVC intrinsics for x86-64.

  Concurrency Kit uses GCC inline assembler and cannot be compiled with MSVC.
  The semantics below are those of the x86-64 port of Concurrency Kit:

    - x86-64 has total store order. Loads and stores of aligned values up to
      64 bits are atomic, so ck_pr_load_*() and ck_pr_store_*() are plain
      volatile accesses.
    - With total store order the load, store and store_atomic fences are
      compiler barriers only, as in Concurrency Kit (CK_MD_TSO).
*/

#ifndef CK_PR_H
#define CK_PR_H

#include <intrin.h>
#include <stdbool.h>
#include <stdint.h>

#include "ck_cc.h"
#include "ck_md.h"

/* Tell sb_ck_pr.h that the 64-bit primitives are available */
#define CK_F_PR_LOAD_64
#define CK_F_PR_STORE_64
#define CK_F_PR_CAS_64
#define CK_F_PR_FAA_64
#define CK_F_PR_FAS_64

CK_CC_INLINE static void
ck_pr_stall(void)
{
  _mm_pause();
}

/*
  Compiler barrier. sysbench also calls it in empty loops that must not be
  removed by the optimizer (memory and mutex tests), so it emits one NOP
  instruction.
*/
CK_CC_INLINE static void
ck_pr_barrier(void)
{
#pragma warning(suppress: 4996)
  _ReadWriteBarrier();
  __nop();
}

#define CK_PR_FENCE(T)                          \
  CK_CC_INLINE static void                      \
  ck_pr_fence_##T(void)                         \
  {                                             \
    __pragma(warning(suppress: 4996))           \
    _ReadWriteBarrier();                        \
  }

CK_PR_FENCE(load)
CK_PR_FENCE(store)
CK_PR_FENCE(store_atomic)
CK_PR_FENCE(load_atomic)
CK_PR_FENCE(atomic)

#undef CK_PR_FENCE

CK_CC_INLINE static void
ck_pr_fence_memory(void)
{
  _mm_mfence();
}

/* Atomic load and store */

#define CK_PR_LOAD_STORE(S, T)                  \
  CK_CC_INLINE static T                         \
  ck_pr_load_##S(const T *target)               \
  {                                             \
    return *(const volatile T *) target;        \
  }                                             \
  CK_CC_INLINE static void                      \
  ck_pr_store_##S(T *target, T v)               \
  {                                             \
    *(volatile T *) target = v;                 \
  }

CK_PR_LOAD_STORE(64, uint64_t)
CK_PR_LOAD_STORE(32, uint32_t)
CK_PR_LOAD_STORE(8, uint8_t)
CK_PR_LOAD_STORE(uint, unsigned int)
CK_PR_LOAD_STORE(int, int)

#undef CK_PR_LOAD_STORE

/*
  32-bit and 64-bit read-modify-write operations.

  I is the MSVC intrinsic suffix (empty for long, 64 for __int64) and W is
  the intrinsic operand type.
*/

#define CK_PR_RMW(S, T, I, W)                                           \
  /* Fetch-and-add: returns the previous value */                       \
  CK_CC_INLINE static T                                                 \
  ck_pr_faa_##S(T *target, T delta)                                     \
  {                                                                     \
    return (T) _InterlockedExchangeAdd##I((volatile W *) target,        \
                                          (W) delta);                   \
  }                                                                     \
  /* Fetch-and-store: returns the previous value */                     \
  CK_CC_INLINE static T                                                 \
  ck_pr_fas_##S(T *target, T v)                                         \
  {                                                                     \
    return (T) _InterlockedExchange##I((volatile W *) target, (W) v);   \
  }                                                                     \
  CK_CC_INLINE static bool                                              \
  ck_pr_cas_##S(T *target, T compare, T set)                            \
  {                                                                     \
    return _InterlockedCompareExchange##I((volatile W *) target,        \
                                          (W) set, (W) compare) ==      \
      (W) compare;                                                      \
  }                                                                     \
  /* Compare-and-swap that also returns the value found in *target */   \
  CK_CC_INLINE static bool                                              \
  ck_pr_cas_##S##_value(T *target, T compare, T set, T *v)              \
  {                                                                     \
    const T previous =                                                  \
      (T) _InterlockedCompareExchange##I((volatile W *) target,         \
                                         (W) set, (W) compare);         \
    *v = previous;                                                      \
    return previous == compare;                                         \
  }                                                                     \
  CK_CC_INLINE static void                                              \
  ck_pr_add_##S(T *target, T delta)                                     \
  {                                                                     \
    (void) _InterlockedExchangeAdd##I((volatile W *) target,            \
                                      (W) delta);                       \
  }                                                                     \
  CK_CC_INLINE static void                                              \
  ck_pr_sub_##S(T *target, T delta)                                     \
  {                                                                     \
    (void) _InterlockedExchangeAdd##I((volatile W *) target,            \
                                      -(W) delta);                      \
  }                                                                     \
  CK_CC_INLINE static void                                              \
  ck_pr_inc_##S(T *target)                                              \
  {                                                                     \
    (void) _InterlockedIncrement##I((volatile W *) target);             \
  }                                                                     \
  CK_CC_INLINE static void                                              \
  ck_pr_dec_##S(T *target)                                              \
  {                                                                     \
    (void) _InterlockedDecrement##I((volatile W *) target);             \
  }

CK_PR_RMW(64, uint64_t, 64, __int64)
CK_PR_RMW(32, uint32_t, , long)
CK_PR_RMW(uint, unsigned int, , long)
CK_PR_RMW(int, int, , long)

#undef CK_PR_RMW

#endif /* CK_PR_H */
