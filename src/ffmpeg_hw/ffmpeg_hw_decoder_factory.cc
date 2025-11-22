/*
 * FFmpeg Hardware Accelerated Video Decoder Factory Implementation
 */

#include "src/ffmpeg_hw/ffmpeg_hw_decoder_factory.h"
#include "src/ffmpeg_hw/ffmpeg_hw_decoder.h"
#include "absl/strings/match.h"
#include "api/video_codecs/video_decoder.h"
#include "rtc_base/logging.h"

extern "C" {
#include <libavcodec/avcodec.h>
}

namespace libwebrtc {
namespace ffmpeg_hw {

FFmpegHWDecoderFactory::FFmpegHWDecoderFactory() {
  // 创建硬件上下文（自动检测平台）
  hw_context_ = FFmpegHWContext::Create(HWAccelType::AUTO);
  
  if (!hw_context_ || !hw_context_->IsValid()) {
    RTC_LOG(LS_WARNING) << "Hardware acceleration not available, will use software decoding";
  } else {
    RTC_LOG(LS_INFO) << "FFmpeg hardware decoder factory initialized";
  }
}

std::vector<webrtc::SdpVideoFormat> FFmpegHWDecoderFactory::GetSupportedFormats() const {
  std::vector<webrtc::SdpVideoFormat> formats;
  
  // H264
  formats.push_back(webrtc::SdpVideoFormat("H264"));
  
  // VP9
  formats.push_back(webrtc::SdpVideoFormat("VP9"));
  
  return formats;
}

std::unique_ptr<webrtc::VideoDecoder> FFmpegHWDecoderFactory::Create(
    const webrtc::Environment& env,
    const webrtc::SdpVideoFormat& format) {
  
  AVCodecID codec_id = AV_CODEC_ID_NONE;
  
  if (absl::EqualsIgnoreCase(format.name, "H264")) {
    codec_id = AV_CODEC_ID_H264;
  } else if (absl::EqualsIgnoreCase(format.name, "VP9")) {
    codec_id = AV_CODEC_ID_VP9;
  } else {
    RTC_LOG(LS_ERROR) << "Unsupported codec: " << format.name;
    return nullptr;
  }

  return std::make_unique<FFmpegHWDecoder>(codec_id, hw_context_);
}

}  // namespace ffmpeg_hw
}  // namespace libwebrtc

