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
  Compiler abstractions of Concurrency Kit (ck_cc.h) for MSVC. Concurrency
  Kit itself supports GCC-compatible compilers only.
*/

#ifndef CK_CC_H
#define CK_CC_H

#include <stdint.h>

#include "ck_md.h"

#define CK_CC_UNUSED
#define CK_CC_USED
#define CK_CC_INLINE         __inline
#define CK_CC_FORCE_INLINE   __forceinline
#define CK_CC_RESTRICT       __restrict
#define CK_CC_PACKED
#define CK_CC_WEAKREF
#define CK_CC_ALIASED

/*
  MSVC accepts the alignment specifier only before the declarator. Write
  'CK_CC_CACHELINE type name;', never 'type name CK_CC_CACHELINE;'.
*/
#define CK_CC_ALIGN(B)       __declspec(align(B))
#define CK_CC_CACHELINE      __declspec(align(64))

#define CK_CC_LIKELY(x)      (x)
#define CK_CC_UNLIKELY(x)    (x)

#define CK_CC_TYPEOF(X, DEFAULT) (DEFAULT)
#define CK_CC_DECONST_PTR(X) ((void *)(uintptr_t)(X))
#define CK_CC_PAD(x)         union { char pad[x]; }

#if CK_MD_CACHELINE != 64
# error CK_CC_CACHELINE must match CK_MD_CACHELINE
#endif

#endif /* CK_CC_H */
