#!/bin/bash

if [ -d build ]; then
    rm -rf ./build
fi

if [ -d output ]; then
    rm -rf ./output
fi

mkdir build
mkdir output

cd build

cmake -DCMAKE_TOOLCHAIN_FILE=../RK3506_linux_setup.cmake ../

make
make install

cd -