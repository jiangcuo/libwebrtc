#include "src/ffmpeg_hw/ffmpeg_hw_decoder_factory.h"

#include "api/video_codecs/sdp_video_format.h"
#include "rtc_base/logging.h"
#include "src/ffmpeg_hw/ffmpeg_hw_decoder.h"

extern "C" {
#include <libavcodec/avcodec.h>
}

namespace ffmpeg_hw {

FFmpegHWDecoderFactory::FFmpegHWDecoderFactory()
    : hw_device_type_(AV_HWDEVICE_TYPE_NONE) {
  // Try to initialize hardware device
#if defined(_WIN32)
  hw_device_type_ = AV_HWDEVICE_TYPE_D3D11VA;
#elif defined(__linux__)
  hw_device_type_ = AV_HWDEVICE_TYPE_VAAPI;
#endif

  // Test if hardware device is available
  AVBufferRef* test_ctx = nullptr;
  int ret = av_hwdevice_ctx_create(&test_ctx, hw_device_type_, nullptr,
                                    nullptr, 0);
  if (ret < 0) {
    char errbuf[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(ret, errbuf, sizeof(errbuf));
    RTC_LOG(LS_WARNING) << "Hardware device type "
                        << av_hwdevice_get_type_name(hw_device_type_)
                        << " not available: " << errbuf;
    hw_device_type_ = AV_HWDEVICE_TYPE_NONE;
  } else {
    av_buffer_unref(&test_ctx);
    RTC_LOG(LS_INFO) << "FFmpeg hardware decoding initialized with "
                     << av_hwdevice_get_type_name(hw_device_type_);
  }
}

FFmpegHWDecoderFactory::~FFmpegHWDecoderFactory() = default;

std::vector<webrtc::SdpVideoFormat>
FFmpegHWDecoderFactory::GetSupportedFormats() const {
  std::vector<webrtc::SdpVideoFormat> formats;
  
  if (hw_device_type_ == AV_HWDEVICE_TYPE_NONE) {
    return formats;
  }

  // Add H264 with all common profiles
  const AVCodec* h264_decoder = avcodec_find_decoder(AV_CODEC_ID_H264);
  if (h264_decoder) {
    bool h264_hw_supported = false;
    for (int i = 0;; i++) {
      const AVCodecHWConfig* config = avcodec_get_hw_config(h264_decoder, i);
      if (!config) {
        break;
      }
      if (config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX &&
          config->device_type == hw_device_type_) {
        h264_hw_supported = true;
        break;
      }
    }
    if (h264_hw_supported) {
      // Add H264 with common profile-level-ids that WebRTC uses
      // Baseline (42e0xx)
      formats.push_back(webrtc::SdpVideoFormat(
          "H264", {{"level-asymmetry-allowed", "1"},
                   {"packetization-mode", "1"},
                   {"profile-level-id", "42e01f"}}));
      formats.push_back(webrtc::SdpVideoFormat(
          "H264", {{"level-asymmetry-allowed", "1"},
                   {"packetization-mode", "0"},
                   {"profile-level-id", "42e01f"}}));
      formats.push_back(webrtc::SdpVideoFormat(
          "H264", {{"level-asymmetry-allowed", "1"},
                   {"packetization-mode", "1"},
                   {"profile-level-id", "42001f"}}));
      formats.push_back(webrtc::SdpVideoFormat(
          "H264", {{"level-asymmetry-allowed", "1"},
                   {"packetization-mode", "0"},
                   {"profile-level-id", "42001f"}}));
      
      // Main (4d00xx)
      formats.push_back(webrtc::SdpVideoFormat(
          "H264", {{"level-asymmetry-allowed", "1"},
                   {"packetization-mode", "1"},
                   {"profile-level-id", "4d001f"}}));
      formats.push_back(webrtc::SdpVideoFormat(
          "H264", {{"level-asymmetry-allowed", "1"},
                   {"packetization-mode", "0"},
                   {"profile-level-id", "4d001f"}}));
      
      // High (6400xx)
      formats.push_back(webrtc::SdpVideoFormat(
          "H264", {{"level-asymmetry-allowed", "1"},
                   {"packetization-mode", "1"},
                   {"profile-level-id", "640c1f"}}));
      
      RTC_LOG(LS_INFO) << "H264 hardware decoding supported with multiple profiles";
    }
  }

  // Add VP9 with all common profiles
  const AVCodec* vp9_decoder = avcodec_find_decoder(AV_CODEC_ID_VP9);
  if (vp9_decoder) {
    bool vp9_hw_supported = false;
    for (int i = 0;; i++) {
      const AVCodecHWConfig* config = avcodec_get_hw_config(vp9_decoder, i);
      if (!config) {
        break;
      }
      if (config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX &&
          config->device_type == hw_device_type_) {
        vp9_hw_supported = true;
        break;
      }
    }
    if (vp9_hw_supported) {
      // Add VP9 with common profiles (0, 1, 2, 3)
      formats.push_back(webrtc::SdpVideoFormat("VP9", {{"profile-id", "0"}}));
      formats.push_back(webrtc::SdpVideoFormat("VP9", {{"profile-id", "1"}}));
      formats.push_back(webrtc::SdpVideoFormat("VP9", {{"profile-id", "2"}}));
      formats.push_back(webrtc::SdpVideoFormat("VP9", {{"profile-id", "3"}}));
      RTC_LOG(LS_INFO) << "VP9 hardware decoding supported with multiple profiles";
    }
  }

  return formats;
}

std::unique_ptr<webrtc::VideoDecoder> FFmpegHWDecoderFactory::Create(
    const webrtc::Environment& /* env */,
    const webrtc::SdpVideoFormat& format) {
  if (hw_device_type_ == AV_HWDEVICE_TYPE_NONE) {
    RTC_LOG(LS_ERROR) << "=== FFmpegHWDecoderFactory::Create - Hardware decoding not available";
    return nullptr;
  }

  RTC_LOG(LS_INFO) << "=== FFmpegHWDecoderFactory::Create - Creating FFmpeg hardware decoder";
  RTC_LOG(LS_INFO) << "    Codec: " << format.name;
  RTC_LOG(LS_INFO) << "    Parameters:";
  for (const auto& param : format.parameters) {
    RTC_LOG(LS_INFO) << "      " << param.first << " = " << param.second;
  }
  RTC_LOG(LS_INFO) << "    HW Device Type: " << av_hwdevice_get_type_name(hw_device_type_);
  
  auto decoder = std::make_unique<FFmpegHWDecoder>(hw_device_type_);
  RTC_LOG(LS_INFO) << "=== FFmpegHWDecoderFactory::Create - Decoder created successfully";
  return decoder;
}

}  // namespace ffmpeg_hw
