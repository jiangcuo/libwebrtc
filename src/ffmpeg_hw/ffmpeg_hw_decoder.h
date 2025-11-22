/*
 * FFmpeg Hardware Accelerated Video Decoder
 * 
 * Supports H264 and VP9 hardware decoding using D3D11VA (Windows) or VA-API (Linux).
 */

#ifndef LIBWEBRTC_FFMPEG_HW_DECODER_H_
#define LIBWEBRTC_FFMPEG_HW_DECODER_H_

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
#include <libavutil/imgutils.h>
#include <libavutil/hwcontext.h>
}

#include "api/video_codecs/video_decoder.h"
#include "src/ffmpeg_hw/ffmpeg_hw_context.h"
#include <memory>
#include <mutex>

namespace libwebrtc {
namespace ffmpeg_hw {

class FFmpegHWDecoder : public webrtc::VideoDecoder {
 public:
  FFmpegHWDecoder(AVCodecID codec_id, std::shared_ptr<FFmpegHWContext> hw_context);
  ~FFmpegHWDecoder() override;

  // VideoDecoder 接口实现
  bool Configure(const Settings& settings) override;
  int32_t Decode(const webrtc::EncodedImage& input_image,
                 int64_t render_time_ms) override;
  int32_t RegisterDecodeCompleteCallback(
      webrtc::DecodedImageCallback* callback) override;
  int32_t Release() override;
  const char* ImplementationName() const override { return "FFmpegHW"; }

 private:
  bool InitializeDecoder();
  void CleanupDecoder();
  
  // 获取硬件像素格式的回调函数
  static enum AVPixelFormat GetHWFormat(AVCodecContext* ctx, const enum AVPixelFormat* pix_fmts);

  AVCodecID codec_id_;
  std::shared_ptr<FFmpegHWContext> hw_context_;
  
  AVCodecContext* codec_ctx_ = nullptr;
  const AVCodec* codec_ = nullptr;
  AVPacket* packet_ = nullptr;
  AVFrame* hw_frame_ = nullptr;
  AVFrame* sw_frame_ = nullptr;
  
  webrtc::DecodedImageCallback* callback_ = nullptr;
  std::mutex decode_mutex_;
  
  bool initialized_ = false;
};

}  // namespace ffmpeg_hw
}  // namespace libwebrtc

#endif  // LIBWEBRTC_FFMPEG_HW_DECODER_H_

