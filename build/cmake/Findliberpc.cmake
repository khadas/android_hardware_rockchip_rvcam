find_package(PkgConfig QUIET)
pkg_check_modules(liberpc QUIET "liberpc")

include(FindPackageHandleStandardArgs)

set(HEADER_PATHS
    "erpc/config"
    "erpc/infra"
    "erpc/port"
    "erpc/setup"
    "erpc/transports"
    "erpc/utils/rpmsg_char"
    "erpc/utils/rpmsg_mem"
)
set(REQUIRED_HEADERS
    "erpc_version.h"
    "erpc_mbf_setup.h"
    "erpc_common.h"
    "erpc_config_internal.h"
    "erpc_config.h"
    "erpc_rpmsg_char.h"
    "erpc_rpmsg_mem.h"
)

foreach(HEADER ${REQUIRED_HEADERS})
    find_path(HEADER_PATH_${HEADER}
        NAMES ${HEADER}
        PATHS include
        PATH_SUFFIXES ${HEADER_PATHS}
    )
    if(NOT HEADER_PATH_${HEADER})
        message(FATAL_ERROR "Required header ${HEADER} not found")
    endif()
    list(APPEND HEADER_PATHS_FOUND "${HEADER_PATH_${HEADER}}")
endforeach()
list(REMOVE_DUPLICATES LIBERPC_INCLUDE_DIRS)
set(LIBERPC_INCLUDE_DIR ${HEADER_PATHS_FOUND})

find_library(LIBERPC_LIBRARY
  erpc
)
find_package_handle_standard_args(liberpc
  DEFAULT_MSGS
  LIBERPC_LIBRARY
)
mark_as_advanced(
  LIBERPC_INCLUDE_DIR
  LIBERPC_LIBRARY
)

if(liberpc_FOUND)
  get_filename_component(LIBERPC_LIBRARY_DIR "${LIBERPC_LIBRARY}" PATH)
  set(LIBERPC_LIBRARIES    ${LIBERPC_LIBRARY})
  set(LIBERPC_INCLUDE_DIRS ${LIBERPC_INCLUDE_DIR})
  set(LIBERPC_CFLAGS "-DHAS_LIBERPC")

  if(LIBERPC_LIBRARY AND NOT TARGET liberpc::liberpc)
    if(IS_ABSOLUTE "${LIBERPC_LIBRARY}")
      add_library(liberpc::liberpc UNKNOWN IMPORTED)
      set_target_properties(liberpc::liberpc PROPERTIES IMPORTED_LOCATION
        "${LIBERPC_LIBRARY}")
    else()
      add_library(liberpc::liberpc INTERFACE IMPORTED)
      set_target_properties(liberpc::liberpc PROPERTIES IMPORTED_LIBNAME
        "${LIBERPC_LIBRARY}")
    endif()
    set_target_properties(liberpc::liberpc PROPERTIES INTERFACE_INCLUDE_DIRECTORIES
      "${LIBERPC_INCLUDE_DIR}")
  endif()
endif()
