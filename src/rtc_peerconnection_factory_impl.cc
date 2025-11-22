#include "rtc_peerconnection_factory_impl.h"

#include "api/audio_codecs/builtin_audio_decoder_factory.h"
#include "api/audio_codecs/builtin_audio_encoder_factory.h"
#include "api/create_peerconnection_factory.h"
#include "api/media_stream_interface.h"
#include "api/video_codecs/builtin_video_decoder_factory.h"
#include "api/video_codecs/builtin_video_encoder_factory.h"
#include "modules/audio_device/audio_device_impl.h"
#include "rtc_audio_source_impl.h"
#include "rtc_media_stream_impl.h"
#include "rtc_mediaconstraints_impl.h"
#include "rtc_peerconnection_impl.h"
#include "rtc_rtp_capabilities_impl.h"
#include "rtc_video_device_impl.h"
#include "rtc_video_source_impl.h"
#if defined(USE_INTEL_MEDIA_SDK)
#include "src/win/mediacapabilities.h"
#include "src/win/msdkvideodecoderfactory.h"
#include "src/win/msdkvideoencoderfactory.h"
#endif
#if defined(WEBRTC_IOS)
#include "engine/sdk/objc/Framework/Classes/videotoolboxvideocodecfactory.h"
#endif
// 新增：FFmpeg 硬件解码器
#if defined(USE_FFMPEG_HW_DECODER)
#include "src/ffmpeg_hw/ffmpeg_hw_decoder_factory.h"
#endif
#include <api/task_queue/default_task_queue_factory.h>

namespace libwebrtc {

#if defined(USE_INTEL_MEDIA_SDK)
std::unique_ptr<webrtc::VideoEncoderFactory> CreateIntelVideoEncoderFactory() {
  if (!owt::base::MediaCapabilities::Get()) {
    return webrtc::CreateBuiltinVideoEncoderFactory();
  }
  return std::make_unique<owt::base::MSDKVideoEncoderFactory>();
}

std::unique_ptr<webrtc::VideoDecoderFactory> CreateIntelVideoDecoderFactory() {
  if (!owt::base::MediaCapabilities::Get()) {
    return webrtc::CreateBuiltinVideoDecoderFactory();
  }
  return std::make_unique<owt::base::MSDKVideoDecoderFactory>();
}
#endif

// 创建智能解码器工厂（带回退机制）
std::unique_ptr<webrtc::VideoDecoderFactory> CreateSmartVideoDecoderFactory() {
  
#if defined(_WIN32)
  // Windows 平台优先级
  
  // 1. 优先尝试 Intel Media SDK（仅 Intel CPU）
#if defined(USE_INTEL_MEDIA_SDK)
  // 先检查 Intel Media SDK 是否可用
  if (owt::base::MediaCapabilities::Get()) {
    RTC_LOG(LS_INFO) << "Intel Media SDK available, using it (priority 1)";
    return std::make_unique<owt::base::MSDKVideoDecoderFactory>();
  }
#endif

#if defined(USE_FFMPEG_HW_DECODER)
  // 2. 尝试 FFmpeg D3D11VA（支持所有硬件）
  auto ffmpeg_factory = std::make_unique<ffmpeg_hw::FFmpegHWDecoderFactory>();
  if (ffmpeg_factory->IsHardwareAccelerated()) {
    RTC_LOG(LS_INFO) << "Using FFmpeg D3D11VA decoder (priority 2)";
    return ffmpeg_factory;
  }
#endif

#elif defined(__linux__)
  // Linux 平台优先级
  
#if defined(USE_FFMPEG_HW_DECODER)
  // 1. 优先使用 FFmpeg VA-API
  auto ffmpeg_factory = std::make_unique<ffmpeg_hw::FFmpegHWDecoderFactory>();
  if (ffmpeg_factory->IsHardwareAccelerated()) {
    RTC_LOG(LS_INFO) << "Using FFmpeg VA-API decoder (priority 1)";
    return ffmpeg_factory;
  }
#endif

#endif

  // 3. 最后回退到软件解码器
  RTC_LOG(LS_WARNING) << "Hardware acceleration not available, using software decoder";
  return webrtc::CreateBuiltinVideoDecoderFactory();
}

RTCPeerConnectionFactoryImpl::RTCPeerConnectionFactoryImpl() {}

RTCPeerConnectionFactoryImpl::~RTCPeerConnectionFactoryImpl() {}

bool RTCPeerConnectionFactoryImpl::Initialize() {
  worker_thread_ = webrtc::Thread::Create();
  worker_thread_->SetName("worker_thread", nullptr);
  RTC_CHECK(worker_thread_->Start()) << "Failed to start thread";

  signaling_thread_ = webrtc::Thread::Create();
  signaling_thread_->SetName("signaling_thread", nullptr);
  RTC_CHECK(signaling_thread_->Start()) << "Failed to start thread";

  network_thread_ = webrtc::Thread::CreateWithSocketServer();
  network_thread_->SetName("network_thread", nullptr);
  RTC_CHECK(network_thread_->Start()) << "Failed to start thread";
  if (!audio_device_module_) {
    task_queue_factory_ = webrtc::CreateDefaultTaskQueueFactory();
    worker_thread_->BlockingCall([&] { CreateAudioDeviceModule_w(); });
  }

  if (!audio_processing_impl_) {
    worker_thread_->BlockingCall([this] {
      audio_processing_impl_ = new RefCountedObject<RTCAudioProcessingImpl>();
    });
  }

  if (!audio_transport_factory_) {
    worker_thread_->BlockingCall([this] {
      audio_transport_factory_ =
          webrtc::make_ref_counted<CustomAudioTransportFactory>();
    });
  }

  if (!rtc_peerconnection_factory_) {
    rtc_peerconnection_factory_ = CreatePeerConnectionFactory(
        network_thread_.get(), worker_thread_.get(), signaling_thread_.get(),
        audio_device_module_, 
        
        // 音频编解码器
        webrtc::CreateBuiltinAudioEncoderFactory(),
        webrtc::CreateBuiltinAudioDecoderFactory(),
        
        // 视频编码器（Encoder）：保持原样，用于发送视频
#if defined(USE_INTEL_MEDIA_SDK)
        CreateIntelVideoEncoderFactory(),  // Intel 硬件编码
#else
        webrtc::CreateBuiltinVideoEncoderFactory(),  // 软件编码
#endif
        
        // 视频解码器（Decoder）：使用智能回退机制，用于接收视频
        CreateSmartVideoDecoderFactory(),
        
        nullptr, audio_processing_impl_->GetAudioProcessing(), nullptr, nullptr,
        audio_transport_factory_);
  }

  if (!rtc_peerconnection_factory_.get()) {
    Terminate();
    return false;
  }

  return true;
}

bool RTCPeerConnectionFactoryImpl::Terminate() {
  worker_thread_->BlockingCall([&] {
    audio_device_impl_ = nullptr;
    video_device_impl_ = nullptr;
    audio_processing_impl_ = nullptr;
  });
  rtc_peerconnection_factory_ = NULL;
  if (audio_device_module_) {
    worker_thread_->BlockingCall([this] { DestroyAudioDeviceModule_w(); });
  }

  return true;
}

void RTCPeerConnectionFactoryImpl::CreateAudioDeviceModule_w() {
  if (!audio_device_module_)
    audio_device_module_ = webrtc::AudioDeviceModule::Create(
        webrtc::AudioDeviceModule::kPlatformDefaultAudio,
        task_queue_factory_.get());
}

void RTCPeerConnectionFactoryImpl::DestroyAudioDeviceModule_w() {
  if (audio_device_module_) audio_device_module_ = nullptr;
}

scoped_refptr<RTCPeerConnection> RTCPeerConnectionFactoryImpl::Create(
    const RTCConfiguration& configuration,
    scoped_refptr<RTCMediaConstraints> constraints) {
  scoped_refptr<RTCPeerConnection> peerconnection =
      scoped_refptr<RTCPeerConnectionImpl>(
          new RefCountedObject<RTCPeerConnectionImpl>(
              configuration, constraints, rtc_peerconnection_factory_));
  peerconnections_.push_back(peerconnection);
  return peerconnection;
}

void RTCPeerConnectionFactoryImpl::Delete(
    scoped_refptr<RTCPeerConnection> peerconnection) {
  peerconnections_.erase(
      std::remove_if(
          peerconnections_.begin(), peerconnections_.end(),
          [peerconnection](const scoped_refptr<RTCPeerConnection> pc_) {
            return pc_ == peerconnection;
          }),
      peerconnections_.end());
}

scoped_refptr<RTCAudioDevice> RTCPeerConnectionFactoryImpl::GetAudioDevice() {
  if (!audio_device_module_) {
    worker_thread_->BlockingCall([this] { CreateAudioDeviceModule_w(); });
  }

  if (!audio_device_impl_)
    audio_device_impl_ =
        scoped_refptr<AudioDeviceImpl>(new RefCountedObject<AudioDeviceImpl>(
            audio_device_module_, worker_thread_.get()));

  return audio_device_impl_;
}

scoped_refptr<RTCAudioProcessing>
RTCPeerConnectionFactoryImpl::GetAudioProcessing() {
  if (!audio_processing_impl_) {
    worker_thread_->BlockingCall([this] {
      audio_processing_impl_ = new RefCountedObject<RTCAudioProcessingImpl>();
    });
  }

  return audio_processing_impl_;
}

scoped_refptr<RTCVideoDevice> RTCPeerConnectionFactoryImpl::GetVideoDevice() {
  if (!video_device_impl_)
    video_device_impl_ = scoped_refptr<RTCVideoDeviceImpl>(
        new RefCountedObject<RTCVideoDeviceImpl>(worker_thread_.get()));

  return video_device_impl_;
}

webrtc::scoped_refptr<libwebrtc::LocalAudioSource>
RTCPeerConnectionFactoryImpl::CreateAudioSourceWithOptions(
    webrtc::AudioOptions* options, bool is_custom_source) {
  RTC_DCHECK(options);
  // if is_custom_source == true, not using the default audio transport,
  // you can put costom audio frame via LocalAudioSource::CaptureFrame(...)
  // and the audio transport will be null.
  // otherwise, use the default audio transport, audio transport will
  // put audio frame from your platform adm to your
  // LocalAudioSource::SendAudioData(...).
  if (webrtc::Thread::Current() != signaling_thread_.get()) {
    return signaling_thread_->BlockingCall([this, options, is_custom_source] {
      return libwebrtc::LocalAudioSource::Create(
          options, is_custom_source
                       ? nullptr
                       : audio_transport_factory_->audio_transport_impl());
    });
  }
  return libwebrtc::LocalAudioSource::Create(
      options, is_custom_source
                   ? nullptr
                   : audio_transport_factory_->audio_transport_impl());
}

scoped_refptr<RTCAudioSource> RTCPeerConnectionFactoryImpl::CreateAudioSource(
    const string audio_source_label, RTCAudioSource::SourceType source_type) {
  auto options = webrtc::AudioOptions();
  webrtc::scoped_refptr<libwebrtc::LocalAudioSource> rtc_source_track =
      CreateAudioSourceWithOptions(&options, source_type == RTCAudioSource::SourceType::kCustom);
  scoped_refptr<RTCAudioSourceImpl> source = scoped_refptr<RTCAudioSourceImpl>(
      new RefCountedObject<RTCAudioSourceImpl>(rtc_source_track, source_type));
  return source;
}

#ifdef RTC_DESKTOP_DEVICE
scoped_refptr<RTCDesktopDevice>
RTCPeerConnectionFactoryImpl::GetDesktopDevice() {
  if (!desktop_device_impl_) {
    desktop_device_impl_ = scoped_refptr<RTCDesktopDeviceImpl>(
        new RefCountedObject<RTCDesktopDeviceImpl>(signaling_thread_.get()));
  }
  return desktop_device_impl_;
}
#endif

scoped_refptr<RTCVideoSource> RTCPeerConnectionFactoryImpl::CreateVideoSource(
    scoped_refptr<RTCVideoCapturer> capturer, const string video_source_label,
    scoped_refptr<RTCMediaConstraints> constraints) {
  if (webrtc::Thread::Current() != signaling_thread_.get()) {
    scoped_refptr<RTCVideoSource> source = signaling_thread_->BlockingCall(
        [this, capturer, video_source_label, constraints] {
          return CreateVideoSource_s(
              capturer, to_std_string(video_source_label).c_str(), constraints);
        });
    return source;
  }

  return CreateVideoSource_s(
      capturer, to_std_string(video_source_label).c_str(), constraints);
}

scoped_refptr<RTCVideoSource> RTCPeerConnectionFactoryImpl::CreateVideoSource_s(
    scoped_refptr<RTCVideoCapturer> capturer, const char* video_source_label,
    scoped_refptr<RTCMediaConstraints> constraints) {
  RTCVideoCapturerImpl* capturer_impl =
      static_cast<RTCVideoCapturerImpl*>(capturer.get());
  /*RTCMediaConstraintsImpl* media_constraints =
          static_cast<RTCMediaConstraintsImpl*>(constraints.get());*/
  webrtc::scoped_refptr<webrtc::VideoTrackSourceInterface> rtc_source_track =
      webrtc::scoped_refptr<webrtc::VideoTrackSourceInterface>(
          new webrtc::RefCountedObject<webrtc::internal::CapturerTrackSource>(
              capturer_impl->video_capturer()));
  scoped_refptr<RTCVideoSourceImpl> source = scoped_refptr<RTCVideoSourceImpl>(
      new RefCountedObject<RTCVideoSourceImpl>(rtc_source_track));
  return source;
}

#ifdef RTC_DESKTOP_DEVICE
scoped_refptr<RTCVideoSource> RTCPeerConnectionFactoryImpl::CreateDesktopSource(
    scoped_refptr<RTCDesktopCapturer> capturer, const string video_source_label,
    scoped_refptr<RTCMediaConstraints> constraints) {
  if (webrtc::Thread::Current() != signaling_thread_.get()) {
    scoped_refptr<RTCVideoSource> source = signaling_thread_->BlockingCall(
        [this, capturer, video_source_label, constraints] {
          return CreateDesktopSource_d(
              capturer, to_std_string(video_source_label).c_str(), constraints);
        });
    return source;
  }

  return CreateDesktopSource_d(
      capturer, to_std_string(video_source_label).c_str(), constraints);
}

scoped_refptr<RTCVideoSource>
RTCPeerConnectionFactoryImpl::CreateDesktopSource_d(
    scoped_refptr<RTCDesktopCapturer> capturer, const char* video_source_label,
    scoped_refptr<RTCMediaConstraints> constraints) {
  webrtc::scoped_refptr<webrtc::VideoTrackSourceInterface> rtc_source_track =
      webrtc::scoped_refptr<webrtc::VideoTrackSourceInterface>(
          new webrtc::RefCountedObject<ScreenCapturerTrackSource>(capturer));

  scoped_refptr<RTCVideoSourceImpl> source = scoped_refptr<RTCVideoSourceImpl>(
      new RefCountedObject<RTCVideoSourceImpl>(rtc_source_track));

  return source;
}
#endif

scoped_refptr<RTCMediaStream> RTCPeerConnectionFactoryImpl::CreateStream(
    const string stream_id) {
  webrtc::scoped_refptr<webrtc::MediaStreamInterface> rtc_stream =
      rtc_peerconnection_factory_->CreateLocalMediaStream(
          to_std_string(stream_id));

  scoped_refptr<MediaStreamImpl> stream = scoped_refptr<MediaStreamImpl>(
      new RefCountedObject<MediaStreamImpl>(rtc_stream));

  return stream;
}

scoped_refptr<RTCVideoTrack> RTCPeerConnectionFactoryImpl::CreateVideoTrack(
    scoped_refptr<RTCVideoSource> source, const string track_id) {
  scoped_refptr<RTCVideoSourceImpl> source_adapter(
      static_cast<RTCVideoSourceImpl*>(source.get()));
  webrtc::scoped_refptr<webrtc::VideoTrackInterface> rtc_video_track =
      rtc_peerconnection_factory_->CreateVideoTrack(
          source_adapter->rtc_source_track(), track_id.std_string());

  scoped_refptr<VideoTrackImpl> video_track = scoped_refptr<VideoTrackImpl>(
      new RefCountedObject<VideoTrackImpl>(rtc_video_track));

  // 	webrtc::VideoTrackProxyWithInternal<webrtc::VideoTrackInterface>
  // *track_proxy =
  // dynamic_cast<webrtc::VideoTrackProxyWithInternal<webrtc::VideoTrackInterface>
  // *>(video_track.get()); 	if (track_proxy) {
  // 		webrtc::MediaStreamTrack<VideoTrackInterface> *track =
  // dynamic_cast<webrtc::MediaStreamTrack<VideoTrackInterface>*>(track_proxy->internal());
  // 		LOG(INFO) << "VideoTrackInterface: " << track->id();
  // 	}

  return video_track;
}

scoped_refptr<RTCAudioTrack> RTCPeerConnectionFactoryImpl::CreateAudioTrack(
    scoped_refptr<RTCAudioSource> source, const string track_id) {
  RTCAudioSourceImpl* source_impl =
      static_cast<RTCAudioSourceImpl*>(source.get());

  webrtc::scoped_refptr<webrtc::AudioTrackInterface> audio_track(
      rtc_peerconnection_factory_->CreateAudioTrack(
          to_std_string(track_id), source_impl->rtc_audio_source().get()));

  scoped_refptr<AudioTrackImpl> track = scoped_refptr<AudioTrackImpl>(
      new RefCountedObject<AudioTrackImpl>(audio_track));
  return track;
}

scoped_refptr<RTCRtpCapabilities>
RTCPeerConnectionFactoryImpl::GetRtpSenderCapabilities(
    RTCMediaType media_type) {
  if (webrtc::Thread::Current() != signaling_thread_.get()) {
    scoped_refptr<RTCRtpCapabilities> capabilities =
        signaling_thread_->BlockingCall([this, media_type] {
          return GetRtpSenderCapabilities(media_type);
        });
    return capabilities;
  }

  webrtc::MediaType type = webrtc::MediaType::AUDIO;
  switch (media_type) {
    case RTCMediaType::AUDIO:
      type = webrtc::MediaType::AUDIO;
      break;
    case RTCMediaType::VIDEO:
      type = webrtc::MediaType::VIDEO;
      break;
    default:
      break;
  }
  webrtc::RtpCapabilities rtp_capabilities =
      rtc_peerconnection_factory_->GetRtpSenderCapabilities(type);
  return scoped_refptr<RTCRtpCapabilities>(
      new RefCountedObject<RTCRtpCapabilitiesImpl>(rtp_capabilities));
}

scoped_refptr<RTCRtpCapabilities>
RTCPeerConnectionFactoryImpl::GetRtpReceiverCapabilities(
    RTCMediaType media_type) {
  if (webrtc::Thread::Current() != signaling_thread_.get()) {
    scoped_refptr<RTCRtpCapabilities> capabilities =
        signaling_thread_->BlockingCall([this, media_type] {
          return GetRtpSenderCapabilities(media_type);
        });
    return capabilities;
  }
  webrtc::MediaType type = webrtc::MediaType::AUDIO;
  switch (media_type) {
    case RTCMediaType::AUDIO:
      type = webrtc::MediaType::AUDIO;
      break;
    case RTCMediaType::VIDEO:
      type = webrtc::MediaType::VIDEO;
      break;
    default:
      break;
  }
  webrtc::RtpCapabilities rtp_capabilities =
      rtc_peerconnection_factory_->GetRtpReceiverCapabilities(type);
  return scoped_refptr<RTCRtpCapabilities>(
      new RefCountedObject<RTCRtpCapabilitiesImpl>(rtp_capabilities));
}

}  // namespace libwebrtc
