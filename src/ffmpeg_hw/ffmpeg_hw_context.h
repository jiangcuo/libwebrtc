/*
 * FFmpeg Hardware Acceleration Context
 * 
 * This file provides hardware acceleration context management for FFmpeg decoders.
 * Supports D3D11VA (Windows) and VA-API (Linux).
 */

#ifndef LIBWEBRTC_FFMPEG_HW_CONTEXT_H_
#define LIBWEBRTC_FFMPEG_HW_CONTEXT_H_

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
}

#include <memory>
#include <string>

namespace libwebrtc {
namespace ffmpeg_hw {

enum class HWAccelType {
  NONE,
  D3D11VA,    // Windows
  DXVA2,      // Windows (legacy)
  VAAPI,      // Linux
  AUTO        // 自动检测
};

class FFmpegHWContext {
 public:
  static std::unique_ptr<FFmpegHWContext> Create(HWAccelType type = HWAccelType::AUTO);
  
  ~FFmpegHWContext();

  // 获取 AVBufferRef 用于解码器
  AVBufferRef* GetDeviceContext() { return hw_device_ctx_; }
  
  // 获取硬件加速类型
  HWAccelType GetType() const { return type_; }
  
  // 检查是否初始化成功
  bool IsValid() const { return hw_device_ctx_ != nullptr; }

 private:
  FFmpegHWContext() = default;
  bool Initialize(HWAccelType type);
  
  AVBufferRef* hw_device_ctx_ = nullptr;
  HWAccelType type_ = HWAccelType::NONE;
};

}  // namespace ffmpeg_hw
}  // namespace libwebrtc

#endif  // LIBWEBRTC_FFMPEG_HW_CONTEXT_H_

