set -eu
export PATH="$DEVKITPPC/bin:$PATH"
make -C deps/bearssl-0.6 -j3 lib BUILD=ppc CC=powerpc-eabi-gcc AR=powerpc-eabi-ar CFLAGS="-Os -mcpu=750 -meabi -mhard-float -ffunction-sections -fdata-sections -DBR_USE_URANDOM=0"
ln -sfn ../fatfs-mod-dkp-mods deps/libdvm-2.1.0/fatfs
cmake -S deps/libdvm-2.1.0 -B build-fat -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Wii.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-fat -j2
make -C booter clean
make -C booter
cp booter/{app_booter,return}.bin data/
make clean
make
make BUILD=build-loader TARGET=boot SOURCES=bootstrap clean
make BUILD=build-loader TARGET=boot SOURCES=bootstrap
test $(stat -c%s boot.dol) -lt 589824
