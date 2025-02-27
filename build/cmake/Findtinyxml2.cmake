#
# Copyright (C) 2019-2025 Rockchip Electronics Co., Ltd. All Rights Reserved.
#
# This source code is protected under international copyright law.  All rights
# reserved and protected by the copyright holders.
# This file is confidential and only available to authorized individuals with the
# permission of the copyright holders.  If you encounter this file and do not have
# permission, please contact the copyright holders and delete this file.
#
find_package(PkgConfig QUIET)
pkg_check_modules(tinyxml2 QUIET "tinyxml2")

include(FindPackageHandleStandardArgs)
find_path(tinyxml2_INCLUDE_DIR
  NAMES
  tinyxml2.h
  PATH
  include
)

find_library(tinyxml2_LIBRARY
  tinyxml2
)

find_package_handle_standard_args(tinyxml2
  DEFAULT_MSGS
  tinyxml2_INCLUDE_DIR
  tinyxml2_LIBRARY
)
mark_as_advanced(
  tinyxml2_INCLUDE_DIR
  tinyxml2_LIBRARY
)

if(tinyxml2_FOUND)
    set(tinyxml2_LIBRARIES    ${tinyxml2_LIBRARY})
    set(tinyxml2_INCLUDE_DIRS ${tinyxml2_INCLUDE_DIR})
    set(tinyxml2_CFLAGS "-DHAS_TINYXML2")

  if(tinyxml2_LIBRARY AND NOT TARGET tinyxml2::tinyxml2)
    if(IS_ABSOLUTE "${tinyxml2_LIBRARY}")
      add_library(tinyxml2::tinyxml2 UNKNOWN IMPORTED)
      set_target_properties(tinyxml2::tinyxml2 PROPERTIES IMPORTED_LOCATION "${tinyxml2_LIBRARIES}")
    else()
      add_library(tinyxml2::tinyxml2 INTERFACE IMPORTED)
      set_target_properties(tinyxml2::tinyxml2 PROPERTIES IMPORTED_LIBNAME "${tinyxml2_LIBRARIES}")
    endif()
      set_target_properties(tinyxml2::tinyxml2 PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${tinyxml2_INCLUDE_DIRS}")
  endif()
endif()
