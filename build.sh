#!/bin/bash

set -e

export TARGET_SOC=rk3576
export TARGET_ISP_VERSION=39
export TARGET_ARCH=aarch64
export TARGET_LIBC=glibc

while [[ $# -gt 0 ]]; do
    case $1 in
        -s|--soc)
            TARGET_SOC="$2"
            shift 2
            ;;
        -h|--help)
            echo "Usage: $0 [options]"
            echo "Options:"
            echo "  -s, --soc <soc>       Target SoC (default: rk3576)"
            echo "  -h, --help            Show this help message"
            exit 0
            ;;
        *)
            echo "Unknown option: $1"
            exit 1
            ;;
    esac
done


export TOPDIR=$(pwd)
export TOOLCHAIN_ROOT_DIR=$TOPDIR/../../prebuilts/gcc/linux-x86
export BUILD_HOST_DIR=$TOOLCHAIN_ROOT_DIR/aarch64/gcc-arm-10.3-2021.07-x86_64-aarch64-none-linux-gnu
export BUILD_TOOLCHAIN_TRIPLE=aarch64-none-linux-gnu
if [ "$TARGET_LIBC" = "uclibc" ];then
    echo "uclibc is not supported"
elif [ "$TARGET_ARCH" = "arm" ]; then
    export BUILD_HOST_DIR=$TOOLCHAIN_ROOT_DIR/arm/gcc-arm-10.3-2021.07-x86_64-arm-none-linux-gnueabihf
    export BUILD_TOOLCHAIN_TRIPLE=arm-none-linux-gnueabihf
    export BUILD_SYSROOT=libc
elif [ "$TARGET_ARCH" = "aarch64" ]; then
    export BUILD_HOST_DIR=$TOOLCHAIN_ROOT_DIR/aarch64/gcc-arm-10.3-2021.07-x86_64-aarch64-none-linux-gnu
    export BUILD_TOOLCHAIN_TRIPLE=aarch64-none-linux-gnu
    export BUILD_SYSROOT=libc
fi
export BUILD_ARCH=$TARGET_ARCH
export TOOLCHAIN_FILE=$TOPDIR/../../buildroot/output/rockchip_rk3576_cluster/host/share/buildroot/toolchainfile.cmake
export OUTPUT=$TOPDIR/out/device/${TARGET_SOC}/${TARGET_ARCH}/${TARGET_LIBC}
export INSTALL_PATH=$OUTPUT/installed

export OUTPUT=$TOPDIR/out/device/${TARGET_SOC}/${TARGET_ARCH}/${TARGET_LIBC}
export SOURCE_PATH=$TOPDIR
mkdir -p $OUTPUT && \
cd $OUTPUT && \
cmake -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_TOOLCHAIN_FILE=$TOOLCHAIN_FILE \
  -DCMAKE_SKIP_RPATH=TRUE \
  -DCMAKE_INSTALL_PREFIX="${OUTPUT}/installed" \
  -DCMAKE_EXPORT_COMPILE_COMMANDS=YES \
  -DARCH=${TARGET_ARCH} \
  -DISP_HW_VERSION=-DISP_HW_V${TARGET_ISP_VERSION} \
  -DBUILD_IN_RVCAM=TRUE \
  -DRVCAM_TARGET_SOC=${TARGET_SOC} \
  $SOURCE_PATH && \
ninja && \
ninja install && \
cd - && \
ln -sf $OUTPUT/compile_commands.json .
