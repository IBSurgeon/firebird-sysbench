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
  POSIX <dlfcn.h> for MSVC builds, on top of LoadLibraryEx().

  If the name has a directory part, the DLLs that the library needs are
  searched in that directory first (LOAD_WITH_ALTERED_SEARCH_PATH).
*/

#ifndef SB_WIN_DLFCN_H
#define SB_WIN_DLFCN_H

#define RTLD_LAZY   0
#define RTLD_NOW    0
#define RTLD_GLOBAL 0
#define RTLD_LOCAL  0

#ifdef __cplusplus
extern "C" {
#endif

void *dlopen(const char *filename, int flags);
void *dlsym(void *handle, const char *symbol);
int dlclose(void *handle);
const char *dlerror(void);

#ifdef __cplusplus
}
#endif

#endif /* SB_WIN_DLFCN_H */
