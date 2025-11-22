/*
 * FFmpeg Hardware Acceleration Context Implementation
 */

#include "src/ffmpeg_hw/ffmpeg_hw_context.h"
#include "rtc_base/logging.h"

extern "C" {
#include <libavutil/error.h>
}

namespace libwebrtc {
namespace ffmpeg_hw {

std::unique_ptr<FFmpegHWContext> FFmpegHWContext::Create(HWAccelType type) {
  auto context = std::unique_ptr<FFmpegHWContext>(new FFmpegHWContext());
  if (!context->Initialize(type)) {
    return nullptr;
  }
  return context;
}

FFmpegHWContext::~FFmpegHWContext() {
  if (hw_device_ctx_) {
    av_buffer_unref(&hw_device_ctx_);
  }
}

bool FFmpegHWContext::Initialize(HWAccelType type) {
  AVHWDeviceType device_type = AV_HWDEVICE_TYPE_NONE;
  
  if (type == HWAccelType::AUTO) {
#ifdef _WIN32
    // Windows: 优先 D3D11VA
    type = HWAccelType::D3D11VA;
#elif defined(__linux__)
    // Linux: 使用 VA-API
    type = HWAccelType::VAAPI;
#else
    RTC_LOG(LS_ERROR) << "Unsupported platform for hardware acceleration";
    return false;
#endif
  }

  switch (type) {
    case HWAccelType::D3D11VA:
      device_type = AV_HWDEVICE_TYPE_D3D11VA;
      break;
    case HWAccelType::DXVA2:
      device_type = AV_HWDEVICE_TYPE_DXVA2;
      break;
    case HWAccelType::VAAPI:
      device_type = AV_HWDEVICE_TYPE_VAAPI;
      break;
    default:
      RTC_LOG(LS_ERROR) << "Invalid hardware acceleration type";
      return false;
  }

  int ret = av_hwdevice_ctx_create(&hw_device_ctx_, device_type, nullptr, nullptr, 0);
  if (ret < 0) {
    char errbuf[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(ret, errbuf, sizeof(errbuf));
    RTC_LOG(LS_ERROR) << "Failed to create hardware device context: " << errbuf;
    return false;
  }

  type_ = type;
  RTC_LOG(LS_INFO) << "Hardware acceleration initialized: " 
                   << av_hwdevice_get_type_name(device_type);
  return true;
}

}  // namespace ffmpeg_hw
}  // namespace libwebrtc

