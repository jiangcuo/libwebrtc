#ifndef LIBWEBRTC_FFMPEG_HW_DECODER_H_
#define LIBWEBRTC_FFMPEG_HW_DECODER_H_

#include "api/video_codecs/video_decoder.h"
#include "modules/video_coding/include/video_error_codes.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
}

namespace ffmpeg_hw {

class FFmpegHWDecoder : public webrtc::VideoDecoder {
 public:
  explicit FFmpegHWDecoder(AVHWDeviceType hw_device_type);
  ~FFmpegHWDecoder() override;

  // VideoDecoder implementation
  bool Configure(const Settings& settings) override;
  int32_t Decode(const webrtc::EncodedImage& input_image,
                 int64_t render_time_ms) override;
  int32_t RegisterDecodeCompleteCallback(
      webrtc::DecodedImageCallback* callback) override;
  int32_t Release() override;
  DecoderInfo GetDecoderInfo() const override;

 private:
  bool InitFFmpeg(webrtc::VideoCodecType codec_type);
  void ReleaseFFmpeg();
  
  AVHWDeviceType hw_device_type_;
  AVBufferRef* hw_device_ctx_ = nullptr;
  const AVCodec* codec_ = nullptr;
  AVCodecContext* codec_ctx_ = nullptr;
  AVFrame* hw_frame_ = nullptr;
  AVFrame* sw_frame_ = nullptr;
  AVPacket* packet_ = nullptr;
  
  webrtc::DecodedImageCallback* callback_ = nullptr;
  webrtc::VideoCodecType codec_type_ = webrtc::kVideoCodecGeneric;
  bool initialized_ = false;
};

}  // namespace ffmpeg_hw

#endif  // LIBWEBRTC_FFMPEG_HW_DECODER_H_
