# RNNoise (vendored)

Source: https://github.com/xiph/rnnoise/releases/download/v0.2/rnnoise-0.2.tar.gz
(sha256 90fce4b00b9ff24c08dbfe31b82ffd43bae383d85c5535676d28b0a2b11c0d37), BSD-3-Clause, see COPYING.

Copied unchanged: include/rnnoise.h, src/*.c and src/*.h (without the dump_features.c / write_weights.c tools),
src/x86/*.h. Built as a static library by CMakeLists.txt (portable C + SSE2, no runtime CPU dispatch).
Used by VX Denoise (Source/VxDenoise.cpp).
