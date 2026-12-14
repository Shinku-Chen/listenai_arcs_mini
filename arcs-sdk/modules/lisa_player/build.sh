if [ -d build ]; then
    rm -rf ./build
fi

if [ -d output ]; then
    rm -rf ./output
fi

mkdir build

cd build

cmake ../
make
make install

cd -