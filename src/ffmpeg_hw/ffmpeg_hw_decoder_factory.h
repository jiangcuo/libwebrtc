#ifndef LIBWEBRTC_FFMPEG_HW_DECODER_FACTORY_H_
#define LIBWEBRTC_FFMPEG_HW_DECODER_FACTORY_H_

#include <memory>
#include <vector>

#include "api/video_codecs/sdp_video_format.h"
#include "api/video_codecs/video_decoder_factory.h"

extern "C" {
#include <libavutil/hwcontext.h>
}

namespace ffmpeg_hw {

class FFmpegHWDecoderFactory : public webrtc::VideoDecoderFactory {
 public:
  FFmpegHWDecoderFactory();
  ~FFmpegHWDecoderFactory() override;

  // VideoDecoderFactory implementation
  std::vector<webrtc::SdpVideoFormat> GetSupportedFormats() const override;
  
  std::unique_ptr<webrtc::VideoDecoder> Create(
      const webrtc::Environment& env,
      const webrtc::SdpVideoFormat& format) override;

  bool IsHardwareAccelerated() const { return hw_device_type_ != AV_HWDEVICE_TYPE_NONE; }

 private:
  AVHWDeviceType hw_device_type_;
};

}  // namespace ffmpeg_hw

#endif  // LIBWEBRTC_FFMPEG_HW_DECODER_FACTORY_H_
