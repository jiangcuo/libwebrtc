#!/bin/bash
# FFmpeg Linux Build Script with Hardware Acceleration
# Supports VA-API for Intel/AMD GPUs

set -e

FFMPEG_SRC="../ffmpeg-webrtc"
INSTALL_DIR="$(pwd)/third_party/ffmpeg"

echo "Building FFmpeg for Linux with VA-API support..."

# 检查 VA-API 依赖
if ! pkg-config --exists libva libva-drm; then
  echo "❌ Error: VA-API libraries not found!"
  echo "Please install: sudo apt install libva-dev libva-drm2"
  exit 1
fi

cd "$FFMPEG_SRC"

# Linux 配置
./configure \
  --prefix="$INSTALL_DIR" \
  --enable-shared \
  --disable-static \
  --disable-programs \
  --disable-doc \
  --disable-avdevice \
  --disable-swresample \
  --disable-postproc \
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
  --enable-vaapi \
  --enable-hwaccel=h264_vaapi \
  --enable-hwaccel=vp9_vaapi \
  \
  --extra-cflags="$(pkg-config --cflags libva libva-drm)" \
  --extra-ldflags="$(pkg-config --libs libva libva-drm)"

make -j$(nproc)
make install

echo ""
echo "✅ FFmpeg built successfully for Linux!"
echo "📁 Installation directory: $INSTALL_DIR"
echo ""
echo "Supported hardware acceleration:"
echo "  - VA-API (Intel/AMD)"
echo ""
echo "To verify VA-API support, run: vainfo"
echo ""

