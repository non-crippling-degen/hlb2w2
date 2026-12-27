#!/bin/sh
# Builds and runs outline_test.c against the shaders of an already built build/pc
cd "$(dirname "$0")/../.." || exit 1
cc -Wall pc/shaders/outline_test.c -Ibuild/pc $(pkg-config --cflags --libs sdl3) -o build/pc/outline-test && build/pc/outline-test
