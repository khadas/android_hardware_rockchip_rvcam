find_package(PkgConfig QUIET)
pkg_check_modules(RKAIQ QUIET "rkaiq")

include(FindPackageHandleStandardArgs)
find_path(RKAIQ_INCLUDE_DIR
  NAMES
  rkaiq/common/rk_aiq.h
  HINTS
  ${RKAIQ_ADDITIONAL_SEARCH_PATHS}/include
  NO_CMAKE_FIND_ROOT_PATH
  )
find_library(RKAIQ_LIBRARY
  NAMES
  rkaiq
  librkaiq.a
  HINTS
  ${RKAIQ_ADDITIONAL_SEARCH_PATHS}/lib
  NO_CMAKE_FIND_ROOT_PATH
  )
find_package_handle_standard_args(RkAiq
  DEFAULT_MSG
  RKAIQ_INCLUDE_DIR
  RKAIQ_LIBRARY
  )
mark_as_advanced(
  RKAIQ_INCLUDE_DIR
  RKAIQ_LIBRARY)

if(RkAiq_FOUND)
  set(RKAIQ_LIBRARIES    ${RKAIQ_LIBRARY})
  set(RKAIQ_INCLUDE_DIRS
    ${RKAIQ_INCLUDE_DIR};
    ${RKAIQ_INCLUDE_DIR}/rkaiq;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/algos;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/algos/a3dlut;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/algos/ablc;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/algos/accm;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/algos/acp;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/algos/adebayer;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/algos/adehaze;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/algos/adpcc;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/algos/ae;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/algos/af;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/algos/agamma;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/algos/amerge;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/algos/aie;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/algos/alsc;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/algos/anr;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/algos/aorb;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/algos/asd;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/algos/asharp;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/algos/awb;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/common;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/iq_parser;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/iq_parser_v2;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/uAPI2;
    ${RKAIQ_INCLUDE_DIR}/rkaiq/xcore)

  if(RKAIQ_LIBRARY AND NOT TARGET RkAiq::RkAiq)
    if(IS_ABSOLUTE "${RKAIQ_LIBRARIES}")
      add_library(RkAiq::RkAiq UNKNOWN IMPORTED)
      set_target_properties(RkAiq::RkAiq PROPERTIES IMPORTED_LOCATION
        "${RKAIQ_LIBRARIES}")
    else()
      add_library(RkAiq::RkAiq INTERFACE IMPORTED)
      set_target_properties(RkAiq::RkAiq PROPERTIES IMPORTED_LIBNAME
        "${RKAIQ_LIBRARIES}")
    endif()
    set_target_properties(RkAiq::RkAiq PROPERTIES INTERFACE_INCLUDE_DIRECTORIES
      "${RKAIQ_INCLUDE_DIRS}")
  endif()
endif()
