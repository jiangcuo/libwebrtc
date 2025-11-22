/*
 * FFmpeg Hardware Accelerated Video Decoder Implementation
 */

#include "src/ffmpeg_hw/ffmpeg_hw_decoder.h"
#include "api/video/i420_buffer.h"
#include "api/video/video_frame.h"
#include "rtc_base/logging.h"

extern "C" {
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

namespace libwebrtc {
namespace ffmpeg_hw {

FFmpegHWDecoder::FFmpegHWDecoder(AVCodecID codec_id, 
                                  std::shared_ptr<FFmpegHWContext> hw_context)
    : codec_id_(codec_id), hw_context_(hw_context) {
  packet_ = av_packet_alloc();
  hw_frame_ = av_frame_alloc();
  sw_frame_ = av_frame_alloc();
}

FFmpegHWDecoder::~FFmpegHWDecoder() {
  Release();
  
  if (packet_) av_packet_free(&packet_);
  if (hw_frame_) av_frame_free(&hw_frame_);
  if (sw_frame_) av_frame_free(&sw_frame_);
}

bool FFmpegHWDecoder::Configure(const Settings& settings) {
  std::lock_guard<std::mutex> lock(decode_mutex_);
  
  if (initialized_) {
    CleanupDecoder();
  }
  
  return InitializeDecoder();
}

// 静态回调函数：选择硬件像素格式
enum AVPixelFormat FFmpegHWDecoder::GetHWFormat(AVCodecContext* ctx, 
                                                 const enum AVPixelFormat* pix_fmts) {
  // 选择硬件像素格式
  for (const enum AVPixelFormat* p = pix_fmts; *p != AV_PIX_FMT_NONE; p++) {
#ifdef _WIN32
    if (*p == AV_PIX_FMT_D3D11) {  // Windows D3D11VA
      return *p;
    }
#elif defined(__linux__)
    if (*p == AV_PIX_FMT_VAAPI) {  // Linux VA-API
      return *p;
    }
#endif
  }
  return AV_PIX_FMT_NONE;
}

bool FFmpegHWDecoder::InitializeDecoder() {
  // 查找解码器
  codec_ = avcodec_find_decoder(codec_id_);
  if (!codec_) {
    RTC_LOG(LS_ERROR) << "Failed to find codec: " << codec_id_;
    return false;
  }

  // 创建解码器上下文
  codec_ctx_ = avcodec_alloc_context3(codec_);
  if (!codec_ctx_) {
    RTC_LOG(LS_ERROR) << "Failed to allocate codec context";
    return false;
  }

  // 设置硬件加速
  if (hw_context_ && hw_context_->IsValid()) {
    // 设置硬件设备上下文
    codec_ctx_->hw_device_ctx = av_buffer_ref(hw_context_->GetDeviceContext());
    
    // 设置硬件像素格式选择回调
    codec_ctx_->get_format = GetHWFormat;
    
    RTC_LOG(LS_INFO) << "Hardware acceleration enabled";
  } else {
    RTC_LOG(LS_WARNING) << "Using software decoding (no hardware context)";
  }

  // 打开解码器
  int ret = avcodec_open2(codec_ctx_, codec_, nullptr);
  if (ret < 0) {
    char errbuf[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(ret, errbuf, sizeof(errbuf));
    RTC_LOG(LS_ERROR) << "Failed to open codec: " << errbuf;
    CleanupDecoder();
    return false;
  }

  initialized_ = true;
  RTC_LOG(LS_INFO) << "FFmpeg decoder initialized: " << codec_->name;
  return true;
}

void FFmpegHWDecoder::CleanupDecoder() {
  if (codec_ctx_) {
    avcodec_free_context(&codec_ctx_);
    codec_ctx_ = nullptr;
  }
  initialized_ = false;
}

int32_t FFmpegHWDecoder::Decode(const webrtc::EncodedImage& input_image,
                                 int64_t render_time_ms) {
  std::lock_guard<std::mutex> lock(decode_mutex_);
  
  if (!initialized_ || !callback_) {
    return WEBRTC_VIDEO_CODEC_UNINITIALIZED;
  }

  // 准备数据包
  packet_->data = const_cast<uint8_t*>(input_image.data());
  packet_->size = input_image.size();
  packet_->pts = input_image.Timestamp();

  // 发送数据包到解码器
  int ret = avcodec_send_packet(codec_ctx_, packet_);
  if (ret < 0) {
    RTC_LOG(LS_ERROR) << "Error sending packet to decoder";
    return WEBRTC_VIDEO_CODEC_ERROR;
  }

  // 接收解码后的帧
  while (ret >= 0) {
    ret = avcodec_receive_frame(codec_ctx_, hw_frame_);
    
    if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
      break;  // 需要更多数据
    } else if (ret < 0) {
      RTC_LOG(LS_ERROR) << "Error receiving frame from decoder";
      return WEBRTC_VIDEO_CODEC_ERROR;
    }

    // 如果是硬件帧，需要传输到系统内存
    AVFrame* frame_to_use = hw_frame_;
    if (hw_frame_->format == AV_PIX_FMT_D3D11 || 
        hw_frame_->format == AV_PIX_FMT_VAAPI) {
      ret = av_hwframe_transfer_data(sw_frame_, hw_frame_, 0);
      if (ret < 0) {
        RTC_LOG(LS_ERROR) << "Failed to transfer hardware frame to software";
        av_frame_unref(hw_frame_);
        continue;
      }
      frame_to_use = sw_frame_;
    }

    // 转换为 I420 格式（WebRTC 标准格式）
    int width = frame_to_use->width;
    int height = frame_to_use->height;
    
    rtc::scoped_refptr<webrtc::I420Buffer> i420_buffer =
        webrtc::I420Buffer::Create(width, height);

    // 使用 libswscale 转换
    struct SwsContext* sws_ctx = sws_getContext(
        width, height, (AVPixelFormat)frame_to_use->format,
        width, height, AV_PIX_FMT_YUV420P,
        SWS_BILINEAR, nullptr, nullptr, nullptr);

    if (sws_ctx) {
      uint8_t* dst_data[4] = {
          i420_buffer->MutableDataY(),
          i420_buffer->MutableDataU(),
          i420_buffer->MutableDataV(),
          nullptr
      };
      int dst_linesize[4] = {
          i420_buffer->StrideY(),
          i420_buffer->StrideU(),
          i420_buffer->StrideV(),
          0
      };

      sws_scale(sws_ctx, frame_to_use->data, frame_to_use->linesize,
                0, height, dst_data, dst_linesize);
      sws_freeContext(sws_ctx);
    }

    // 创建 VideoFrame 并回调
    webrtc::VideoFrame decoded_frame =
        webrtc::VideoFrame::Builder()
            .set_video_frame_buffer(i420_buffer)
            .set_timestamp_rtp(input_image.Timestamp())
            .set_ntp_time_ms(input_image.ntp_time_ms_)
            .set_rotation(webrtc::kVideoRotation_0)
            .build();

    callback_->Decoded(decoded_frame);

    av_frame_unref(hw_frame_);
    if (frame_to_use == sw_frame_) {
      av_frame_unref(sw_frame_);
    }
  }

  return WEBRTC_VIDEO_CODEC_OK;
}

int32_t FFmpegHWDecoder::RegisterDecodeCompleteCallback(
    webrtc::DecodedImageCallback* callback) {
  callback_ = callback;
  return WEBRTC_VIDEO_CODEC_OK;
}

int32_t FFmpegHWDecoder::Release() {
  std::lock_guard<std::mutex> lock(decode_mutex_);
  CleanupDecoder();
  callback_ = nullptr;
  return WEBRTC_VIDEO_CODEC_OK;
}

}  // namespace ffmpeg_hw
}  // namespace libwebrtc

