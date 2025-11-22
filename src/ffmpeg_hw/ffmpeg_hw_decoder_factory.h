/*
 * FFmpeg Hardware Accelerated Video Decoder Factory
 * 
 * Creates FFmpeg hardware decoders for H264 and VP9.
 */

#ifndef LIBWEBRTC_FFMPEG_HW_DECODER_FACTORY_H_
#define LIBWEBRTC_FFMPEG_HW_DECODER_FACTORY_H_

#include "api/video_codecs/video_decoder_factory.h"
#include "api/environment/environment.h"
#include "src/ffmpeg_hw/ffmpeg_hw_context.h"
#include <memory>

namespace libwebrtc {
namespace ffmpeg_hw {

class FFmpegHWDecoderFactory : public webrtc::VideoDecoderFactory {
 public:
  FFmpegHWDecoderFactory();
  ~FFmpegHWDecoderFactory() override = default;

  // WebRTC VideoDecoderFactory 接口
  std::vector<webrtc::SdpVideoFormat> GetSupportedFormats() const override;

  std::unique_ptr<webrtc::VideoDecoder> Create(
      const webrtc::Environment& env,
      const webrtc::SdpVideoFormat& format) override;

  // 检查是否成功启用硬件加速
  bool IsHardwareAccelerated() const {
    return hw_context_ && hw_context_->IsValid();
  }

 private:
  std::shared_ptr<FFmpegHWContext> hw_context_;
};

}  // namespace ffmpeg_hw
}  // namespace libwebrtc

#endif  // LIBWEBRTC_FFMPEG_HW_DECODER_FACTORY_H_

