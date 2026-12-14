if [ -d build ]; then
    rm -rf ./build
fi

if [ -d output ]; then
    rm -rf ./output
fi

mkdir build

cd build

cmake -DCMAKE_TOOLCHAIN_FILE=../R328_linux_setup.cmake ../

export STAGING_DIR=/home/mokee/code/r328/haier-ac/out/cowbell-perf2_xr829/staging_dir/target

make
make install

cd -