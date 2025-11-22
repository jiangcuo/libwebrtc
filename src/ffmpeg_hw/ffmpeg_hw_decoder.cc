#include "src/ffmpeg_hw/ffmpeg_hw_decoder.h"

#include <string>

#include "api/video/i420_buffer.h"
#include "api/video/video_frame_buffer.h"
#include "rtc_base/logging.h"
#include "third_party/libyuv/include/libyuv.h"

extern "C" {
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

namespace ffmpeg_hw {

namespace {

AVCodecID CodecTypeToAVCodecID(webrtc::VideoCodecType codec_type) {
  switch (codec_type) {
    case webrtc::kVideoCodecH264:
      return AV_CODEC_ID_H264;
    case webrtc::kVideoCodecVP9:
      return AV_CODEC_ID_VP9;
    default:
      return AV_CODEC_ID_NONE;
  }
}

AVPixelFormat GetHWFormat(AVCodecContext* ctx, const AVPixelFormat* pix_fmts) {
  const AVPixelFormat* p;
  for (p = pix_fmts; *p != AV_PIX_FMT_NONE; p++) {
    if (*p == static_cast<AVPixelFormat>(
                  reinterpret_cast<intptr_t>(ctx->opaque))) {
      return *p;
    }
  }
  RTC_LOG(LS_ERROR) << "Failed to get HW surface format.";
  return AV_PIX_FMT_NONE;
}

}  // namespace

FFmpegHWDecoder::FFmpegHWDecoder(AVHWDeviceType hw_device_type)
    : hw_device_type_(hw_device_type) {
  RTC_LOG(LS_INFO) << "=== FFmpegHWDecoder::FFmpegHWDecoder - Created with device type: "
                   << av_hwdevice_get_type_name(hw_device_type);
}

FFmpegHWDecoder::~FFmpegHWDecoder() {
  Release();
}

bool FFmpegHWDecoder::Configure(const Settings& settings) {
  RTC_LOG(LS_INFO) << "=== FFmpegHWDecoder::Configure - codec_type: " << settings.codec_type();
  
  codec_type_ = settings.codec_type();
  
  if (initialized_) {
    RTC_LOG(LS_WARNING) << "FFmpegHWDecoder::Configure - Already initialized, releasing...";
    ReleaseFFmpeg();
  }
  
  if (!InitFFmpeg(codec_type_)) {
    RTC_LOG(LS_ERROR) << "=== FFmpegHWDecoder::Configure - Failed to initialize FFmpeg ===";
    return false;
  }
  
  initialized_ = true;
  RTC_LOG(LS_INFO) << "=== FFmpegHWDecoder::Configure - Success ===";
  return true;
}

bool FFmpegHWDecoder::InitFFmpeg(webrtc::VideoCodecType codec_type) {
  AVCodecID codec_id = CodecTypeToAVCodecID(codec_type);
  if (codec_id == AV_CODEC_ID_NONE) {
    RTC_LOG(LS_ERROR) << "Unsupported codec type: " << codec_type;
    return false;
  }

  // Find decoder
  codec_ = avcodec_find_decoder(codec_id);
  if (!codec_) {
    RTC_LOG(LS_ERROR) << "avcodec_find_decoder failed for codec_id: "
                      << codec_id;
    return false;
  }

  // Create codec context
  codec_ctx_ = avcodec_alloc_context3(codec_);
  if (!codec_ctx_) {
    RTC_LOG(LS_ERROR) << "avcodec_alloc_context3 failed";
    return false;
  }

  // Set optimization parameters for better decoding performance
  codec_ctx_->thread_count = 0;  // Auto detect thread count
  codec_ctx_->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;  // Enable frame and slice threading
  
  // Low latency optimization - important for real-time video
  codec_ctx_->flags |= AV_CODEC_FLAG_LOW_DELAY;
  codec_ctx_->flags2 |= AV_CODEC_FLAG2_FAST;  // Fast decoding mode
  
  // Skip loop filter for better performance (slight quality tradeoff)
  codec_ctx_->skip_loop_filter = AVDISCARD_NONREF;  // Skip loop filter for non-reference frames
  
  // Additional optimization flags
  codec_ctx_->workaround_bugs = FF_BUG_AUTODETECT;
  codec_ctx_->error_concealment = FF_EC_GUESS_MVS | FF_EC_DEBLOCK;
  
  RTC_LOG(LS_INFO) << "Decoder optimization parameters set: "
                   << "threads=" << (codec_ctx_->thread_count == 0 ? "auto" : std::to_string(codec_ctx_->thread_count))
                   << ", low_delay=true, fast_decode=true";

  // Initialize hardware device context
  int ret = av_hwdevice_ctx_create(&hw_device_ctx_, hw_device_type_, nullptr,
                                    nullptr, 0);
  if (ret < 0) {
    char errbuf[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(ret, errbuf, sizeof(errbuf));
    RTC_LOG(LS_ERROR) << "av_hwdevice_ctx_create failed: " << errbuf;
    return false;
  }

  codec_ctx_->hw_device_ctx = av_buffer_ref(hw_device_ctx_);

  // Set get_format callback to select hardware pixel format
  for (int i = 0;; i++) {
    const AVCodecHWConfig* config = avcodec_get_hw_config(codec_, i);
    if (!config) {
      RTC_LOG(LS_ERROR) << "Decoder does not support device type "
                        << av_hwdevice_get_type_name(hw_device_type_);
      return false;
    }
    if (config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX &&
        config->device_type == hw_device_type_) {
      codec_ctx_->opaque = reinterpret_cast<void*>(
          static_cast<intptr_t>(config->pix_fmt));
      codec_ctx_->get_format = GetHWFormat;
      break;
    }
  }

  // Open codec
  AVDictionary* opts = nullptr;
  
  // Additional optimization options
  av_dict_set(&opts, "threads", "auto", 0);  // Automatic thread count
  av_dict_set(&opts, "refcounted_frames", "1", 0);  // Use reference counting for frames
  
  // Low latency settings
  if (codec_id == AV_CODEC_ID_H264) {
    av_dict_set(&opts, "tune", "zerolatency", 0);  // Zero latency tuning for H264
  }
  
  ret = avcodec_open2(codec_ctx_, codec_, &opts);
  av_dict_free(&opts);  // Free dictionary after use
  
  if (ret < 0) {
    char errbuf[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(ret, errbuf, sizeof(errbuf));
    RTC_LOG(LS_ERROR) << "avcodec_open2 failed: " << errbuf;
    return false;
  }

  // Allocate frames and packet
  hw_frame_ = av_frame_alloc();
  sw_frame_ = av_frame_alloc();
  packet_ = av_packet_alloc();

  if (!hw_frame_ || !sw_frame_ || !packet_) {
    RTC_LOG(LS_ERROR) << "Failed to allocate frame or packet";
    return false;
  }

  RTC_LOG(LS_INFO) << "FFmpeg initialized successfully";
  return true;
}

void FFmpegHWDecoder::ReleaseFFmpeg() {
  if (packet_) {
    av_packet_free(&packet_);
    packet_ = nullptr;
  }
  if (sw_frame_) {
    av_frame_free(&sw_frame_);
    sw_frame_ = nullptr;
  }
  if (hw_frame_) {
    av_frame_free(&hw_frame_);
    hw_frame_ = nullptr;
  }
  if (codec_ctx_) {
    avcodec_free_context(&codec_ctx_);
    codec_ctx_ = nullptr;
  }
  if (hw_device_ctx_) {
    av_buffer_unref(&hw_device_ctx_);
    hw_device_ctx_ = nullptr;
  }
  codec_ = nullptr;
  initialized_ = false;
}

int32_t FFmpegHWDecoder::Decode(const webrtc::EncodedImage& input_image,
                                 int64_t render_time_ms) {
  if (!initialized_ || !callback_) {
    RTC_LOG(LS_ERROR) << "=== FFmpegHWDecoder::Decode - ERROR: Decoder not initialized or callback not set ===";
    return WEBRTC_VIDEO_CODEC_UNINITIALIZED;
  }

  RTC_LOG(LS_VERBOSE) << "FFmpegHWDecoder::Decode - size: " << input_image.size() 
                      << " timestamp: " << input_image.RtpTimestamp();

  // Prepare packet
  packet_->data = const_cast<uint8_t*>(input_image.data());
  packet_->size = input_image.size();
  packet_->pts = input_image.RtpTimestamp();

  // Send packet to decoder
  int ret = avcodec_send_packet(codec_ctx_, packet_);
  if (ret < 0) {
    char errbuf[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(ret, errbuf, sizeof(errbuf));
    RTC_LOG(LS_ERROR) << "avcodec_send_packet failed: " << errbuf;
    return WEBRTC_VIDEO_CODEC_ERROR;
  }

  // Receive decoded frames
  while (ret >= 0) {
    ret = avcodec_receive_frame(codec_ctx_, hw_frame_);
    if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
      break;
    } else if (ret < 0) {
      char errbuf[AV_ERROR_MAX_STRING_SIZE];
      av_strerror(ret, errbuf, sizeof(errbuf));
      RTC_LOG(LS_ERROR) << "avcodec_receive_frame failed: " << errbuf;
      return WEBRTC_VIDEO_CODEC_ERROR;
    }

    // Transfer data from GPU to CPU
    if (hw_frame_->format == static_cast<int>(
                                 reinterpret_cast<intptr_t>(codec_ctx_->opaque))) {
      ret = av_hwframe_transfer_data(sw_frame_, hw_frame_, 0);
      if (ret < 0) {
        char errbuf[AV_ERROR_MAX_STRING_SIZE];
        av_strerror(ret, errbuf, sizeof(errbuf));
        RTC_LOG(LS_ERROR) << "av_hwframe_transfer_data failed: " << errbuf;
        return WEBRTC_VIDEO_CODEC_ERROR;
      }
    } else {
      av_frame_unref(sw_frame_);
      av_frame_ref(sw_frame_, hw_frame_);
    }

    // Convert to I420 and create VideoFrame
    int width = sw_frame_->width;
    int height = sw_frame_->height;

    rtc::scoped_refptr<webrtc::I420Buffer> i420_buffer =
        webrtc::I420Buffer::Create(width, height);

    // Use libyuv to convert
    if (sw_frame_->format == AV_PIX_FMT_YUV420P ||
        sw_frame_->format == AV_PIX_FMT_YUVJ420P) {
      libyuv::I420Copy(sw_frame_->data[0], sw_frame_->linesize[0],
                       sw_frame_->data[1], sw_frame_->linesize[1],
                       sw_frame_->data[2], sw_frame_->linesize[2],
                       i420_buffer->MutableDataY(), i420_buffer->StrideY(),
                       i420_buffer->MutableDataU(), i420_buffer->StrideU(),
                       i420_buffer->MutableDataV(), i420_buffer->StrideV(),
                       width, height);
    } else if (sw_frame_->format == AV_PIX_FMT_NV12) {
      libyuv::NV12ToI420(sw_frame_->data[0], sw_frame_->linesize[0],
                         sw_frame_->data[1], sw_frame_->linesize[1],
                         i420_buffer->MutableDataY(), i420_buffer->StrideY(),
                         i420_buffer->MutableDataU(), i420_buffer->StrideU(),
                         i420_buffer->MutableDataV(), i420_buffer->StrideV(),
                         width, height);
    } else {
      RTC_LOG(LS_ERROR) << "Unsupported pixel format: " << sw_frame_->format;
      return WEBRTC_VIDEO_CODEC_ERROR;
    }

    webrtc::VideoFrame decoded_frame =
        webrtc::VideoFrame::Builder()
            .set_video_frame_buffer(i420_buffer)
            .set_timestamp_rtp(input_image.RtpTimestamp())
            .set_timestamp_us(render_time_ms * 1000)
            .build();

    callback_->Decoded(decoded_frame);

    av_frame_unref(hw_frame_);
    av_frame_unref(sw_frame_);
  }

  return WEBRTC_VIDEO_CODEC_OK;
}

int32_t FFmpegHWDecoder::RegisterDecodeCompleteCallback(
    webrtc::DecodedImageCallback* callback) {
  callback_ = callback;
  return WEBRTC_VIDEO_CODEC_OK;
}

int32_t FFmpegHWDecoder::Release() {
  RTC_LOG(LS_INFO) << "FFmpegHWDecoder::Release";
  ReleaseFFmpeg();
  callback_ = nullptr;
  return WEBRTC_VIDEO_CODEC_OK;
}

webrtc::VideoDecoder::DecoderInfo FFmpegHWDecoder::GetDecoderInfo() const {
  DecoderInfo info;
  info.implementation_name = "FFmpegHWDecoder";
  info.is_hardware_accelerated = true;
  return info;
}

}  // namespace ffmpeg_hw
