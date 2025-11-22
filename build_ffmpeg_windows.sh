#!/bin/bash
# FFmpeg Windows Build Script with Hardware Acceleration
# Supports D3D11VA for Intel/AMD/NVIDIA GPUs

set -e

FFMPEG_SRC="../ffmpeg-webrtc"
INSTALL_DIR="$(pwd)/third_party/ffmpeg"

echo "Building FFmpeg for Windows with D3D11VA support..."
echo ""

# # 检查环境
# echo "Checking build environment..."
# echo "MSYSTEM: $MSYSTEM"

# if [ "$MSYSTEM" != "UCRT64" ]; then
#   echo "❌ Error: Please use MSYS2 UCRT64 terminal!"
#   echo "   Current: $MSYSTEM"
#   echo "   Expected: UCRT64"
#   exit 1
# fi

# # 检查必要工具
# echo "Checking required tools..."
# command -v gcc >/dev/null 2>&1 || { echo "❌ gcc not found! Run: pacman -S mingw-w64-ucrt-x86_64-gcc"; exit 1; }
# command -v yasm >/dev/null 2>&1 || { echo "❌ yasm not found! Run: pacman -S mingw-w64-ucrt-x86_64-yasm"; exit 1; }
# command -v nasm >/dev/null 2>&1 || { echo "❌ nasm not found! Run: pacman -S mingw-w64-ucrt-x86_64-nasm"; exit 1; }
# command -v make >/dev/null 2>&1 || { echo "❌ make not found! Run: pacman -S make"; exit 1; }

# echo "✅ GCC: $(gcc --version | head -1)"
# echo "✅ YASM: $(yasm --version | head -1)"
# echo "✅ NASM: $(nasm --version | head -1)"
# echo ""

cd "$FFMPEG_SRC"
export  ARCH=x86_64
# Windows 配置（使用 MSYS2/MinGW）
./configure \
  --prefix="$INSTALL_DIR" \
  --pkg-config-flags=--static \
  --extra-ldflags=-static \
  --disable-static \
  --enable-shared \
  --disable-programs \
  --disable-doc \
  --disable-avdevice \
  --disable-swresample \
  --disable-avfilter \
  --disable-network \
  --disable-encoders \
  --disable-muxers \
  --disable-filters \
  --build-suffix=_webrtc \
  \
  --enable-decoder=h264 \
  --enable-decoder=vp9 \
  --enable-parser=h264 \
  --enable-parser=vp9 \
  \
  --enable-d3d11va \
  --enable-dxva2 \
  --enable-hwaccel=h264_d3d11va \
  --enable-hwaccel=h264_d3d11va2 \
  --enable-hwaccel=h264_dxva2 \
  --enable-hwaccel=vp9_d3d11va \
  --enable-hwaccel=vp9_d3d11va2 \
  --enable-hwaccel=vp9_dxva2 \
  \
  --extra-cflags="-D_WIN32_WINNT=0x0602" \
  --extra-ldflags="-ld3d11 -ldxgi"

make -j$(nproc)
make install

echo ""
echo "✅ FFmpeg built successfully for Windows!"
echo "📁 Installation directory: $INSTALL_DIR"
echo ""
echo "Supported hardware acceleration:"
echo "  - D3D11VA (Intel/AMD/NVIDIA)"
echo "  - DXVA2 (Legacy)"
echo ""

