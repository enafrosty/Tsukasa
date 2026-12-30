# Project Tsukasa - CMake Cross-Compilation Toolchain File
#
# Copyright (C) 2025-2026 frosty (@enafrosty) and Project Tsukasa contributors.
#
# Project Tsukasa was created and is maintained by frosty (@enafrosty).
# This program is free software: you can redistribute it and/or modify it
# under the terms of the GNU General Public License as published by the
# Free Software Foundation, either version 3 of the License, or (at your
# option) any later version. See the top-level LICENSE file.
#
# This program is distributed in the hope that it will be useful, but
# WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
#

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

get_filename_component(_TSK_TOOLCHAIN_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

set(CMAKE_SYSROOT "${_TSK_TOOLCHAIN_ROOT}/sysroot")
set(CMAKE_FIND_ROOT_PATH "${CMAKE_SYSROOT}")

set(CMAKE_C_COMPILER   "${_TSK_TOOLCHAIN_ROOT}/bin/x86_64-tsukasa-clang")
set(CMAKE_CXX_COMPILER "${_TSK_TOOLCHAIN_ROOT}/bin/x86_64-tsukasa-clang++")
set(CMAKE_AR           "${_TSK_TOOLCHAIN_ROOT}/bin/x86_64-tsukasa-ar" CACHE FILEPATH "Archiver")
set(CMAKE_RANLIB       "${_TSK_TOOLCHAIN_ROOT}/bin/x86_64-tsukasa-ranlib" CACHE FILEPATH "Ranlib")
set(CMAKE_STRIP        "${_TSK_TOOLCHAIN_ROOT}/bin/x86_64-tsukasa-strip" CACHE FILEPATH "Strip")
set(CMAKE_LINKER       "${_TSK_TOOLCHAIN_ROOT}/bin/x86_64-tsukasa-ld" CACHE FILEPATH "Linker")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
