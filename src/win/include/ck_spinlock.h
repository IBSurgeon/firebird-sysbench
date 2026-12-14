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
  Spinlock for MSVC builds. It is the same algorithm as the default
  Concurrency Kit spinlock (fetch-and-store, see spinlock/fas.h), and it has
  the same size.
*/

#ifndef CK_SPINLOCK_H
#define CK_SPINLOCK_H

#include <stdbool.h>

#include "ck_pr.h"

typedef struct
{
  unsigned int value;
} ck_spinlock_t;

#define CK_SPINLOCK_INITIALIZER { false }

CK_CC_INLINE static void
ck_spinlock_init(ck_spinlock_t *lock)
{
  lock->value = false;
  ck_pr_barrier();
}

CK_CC_INLINE static bool
ck_spinlock_trylock(ck_spinlock_t *lock)
{
  return ck_pr_fas_uint(&lock->value, true) == false;
}

CK_CC_INLINE static bool
ck_spinlock_locked(ck_spinlock_t *lock)
{
  return ck_pr_load_uint(&lock->value) != false;
}

CK_CC_INLINE static void
ck_spinlock_lock(ck_spinlock_t *lock)
{
  while (ck_pr_fas_uint(&lock->value, true) == true)
  {
    while (ck_pr_load_uint(&lock->value) == true)
      ck_pr_stall();
  }
}

CK_CC_INLINE static void
ck_spinlock_unlock(ck_spinlock_t *lock)
{
  ck_pr_store_uint(&lock->value, false);
}

#endif /* CK_SPINLOCK_H */
