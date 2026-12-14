#!/bin/bash

ROOT_DIR="../../../.."
LIB_INTERMEDIATES_PATH="$ROOT_DIR/out/target/n7v7_lamp_822_xunfei_5m_spnd_fast/obj/SHARED_LIBRARIES/liblisa_player_intermediates"
LIB_LINKED_FILE="$LIB_INTERMEDIATES_PATH/LINKED/liblisa_player.so"
OUT_LIB_DIR="$ROOT_DIR/apps/smart-light-app/lib"
OUT_INC_DIR="$ROOT_DIR/apps/smart-light-app/include"
OUT_SYS_LIB_DIR="$ROOT_DIR/device/n7v7/boards/lamp/822_xunfei_5m_spnd_fast/rootfs/usr/lib"

# 解析命令行参数
CLEAN_FIRST=false
while getopts "cC" opt; do
    case $opt in
        c|C)
            CLEAN_FIRST=true
            ;;
        \?)
            echo "用法: $0 [-c|-C]"
            echo "  -c, -C    先清理再编译"
            exit 1
            ;;
    esac
done

install_lib() {
    cp "$LIB_LINKED_FILE" "$OUT_LIB_DIR"
    cp "$LIB_LINKED_FILE" "$OUT_SYS_LIB_DIR"
}

install_inc() {
    mkdir -p $OUT_INC_DIR/lisa_player
    cp include/*.h $OUT_INC_DIR/lisa_player/
}

if [ -f "$ROOT_DIR/build.sh" ]; then
    echo "设备环境，设置环境变量"
    
    # 切换到工程根目录并设置环境
    cd $ROOT_DIR
    source build/envsetup.sh
    lunch 8
    cd -

    if [ "$CLEAN_FIRST" = true ]; then
        echo "清理编译环境..."
        rm -rf $LIB_INTERMEDIATES_PATH
    fi

    if [ -f "$LIB_LINKED_FILE" ]; then
        rm -f "$LIB_LINKED_FILE"
    fi

    echo "开始编译..."
    mm
    
    if [ $? -ne 0 ]; then
        echo "✗ 编译失败"
        exit 1
    fi

    if [ -f "$LIB_LINKED_FILE" ]; then
        echo "✓ 编译成功, 文件: $LIB_LINKED_FILE"
        echo "文件大小: $(ls -lh "$LIB_LINKED_FILE" | awk '{print $5}')"
        echo "文件MD5: $(md5sum "$LIB_LINKED_FILE" | awk '{print $1}')"
        echo "文件时间: $(date -r "$LIB_LINKED_FILE" "+%Y-%m-%d %H:%M:%S")"
        install_lib
        install_inc
        exit 0
    else
        echo "✗ 编译失败, 文件不存在: $LIB_LINKED_FILE"
        exit 1
    fi
else
    echo "Linux环境, 开始编译..."
    set -e
    make clean
    make all
fi
