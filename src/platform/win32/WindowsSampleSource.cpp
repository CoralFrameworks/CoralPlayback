#include "WindowsSampleSource.h"

#include <mfapi.h>
#include <mferror.h>

#include <utility>

using Microsoft::WRL::ComPtr;

namespace coral {

namespace {

void copyAttributes(IMFAttributes* source, IMFAttributes* destination) {
  if (source == nullptr || destination == nullptr) {
    return;
  }
  UINT32 count = 0;
  if (FAILED(source->GetCount(&count))) {
    return;
  }
  for (UINT32 index = 0; index < count; ++index) {
    GUID key = GUID_NULL;
    PROPVARIANT value;
    PropVariantInit(&value);
    if (SUCCEEDED(source->GetItemByIndex(index, &key, &value))) {
      destination->SetItem(key, value);
    }
    PropVariantClear(&value);
  }
}

HRESULT createNv12MediaType(IMFMediaType* nativeType, IMFMediaType** result) {
  if (nativeType == nullptr || result == nullptr) {
    return E_POINTER;
  }
  UINT32 width = 0;
  UINT32 height = 0;
  MFGetAttributeSize(nativeType, MF_MT_FRAME_SIZE, &width, &height);
  UINT32 rateNumerator = 0;
  UINT32 rateDenominator = 0;
  MFGetAttributeRatio(nativeType, MF_MT_FRAME_RATE, &rateNumerator, &rateDenominator);
  if (rateNumerator == 0 || rateDenominator == 0) {
    rateNumerator = 30;
    rateDenominator = 1;
  }
  UINT32 aspectNumerator = 1;
  UINT32 aspectDenominator = 1;
  MFGetAttributeRatio(nativeType, MF_MT_PIXEL_ASPECT_RATIO, &aspectNumerator, &aspectDenominator);
  if (aspectNumerator == 0 || aspectDenominator == 0) {
    aspectNumerator = 1;
    aspectDenominator = 1;
  }

  ComPtr<IMFMediaType> type;
  HRESULT hr = MFCreateMediaType(&type);
  if (FAILED(hr)) {
    return hr;
  }
  hr = type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
  if (FAILED(hr)) {
    return hr;
  }
  hr = type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
  if (FAILED(hr)) {
    return hr;
  }
  if (width != 0 && height != 0) {
    hr = MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, width, height);
    if (FAILED(hr)) {
      return hr;
    }
  }
  hr = MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, rateNumerator, rateDenominator);
  if (FAILED(hr)) {
    return hr;
  }
  hr = MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, aspectNumerator, aspectDenominator);
  if (FAILED(hr)) {
    return hr;
  }
  hr = type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
  if (FAILED(hr)) {
    return hr;
  }

  // Carry the colour description over so the Media Engine does not have to assume BT.709.
  const GUID colorKeys[] = { MF_MT_YUV_MATRIX, MF_MT_VIDEO_PRIMARIES, MF_MT_TRANSFER_FUNCTION,
    MF_MT_VIDEO_NOMINAL_RANGE };
  for (const GUID& key: colorKeys) {
    UINT32 value = 0;
    if (SUCCEEDED(nativeType->GetUINT32(key, &value))) {
      type->SetUINT32(key, value);
    }
  }

  *result = type.Detach();
  return S_OK;
}

HRESULT createStreamDescriptor(DWORD streamId, IMFMediaType* type, IMFStreamDescriptor* nativeDescriptor,
        IMFStreamDescriptor** result) {
  if (type == nullptr || result == nullptr) {
    return E_POINTER;
  }
  ComPtr<IMFMediaType> mediaType(type);
  ComPtr<IMFStreamDescriptor> descriptor;
  HRESULT hr = MFCreateStreamDescriptor(streamId, 1, mediaType.GetAddressOf(), &descriptor);
  if (FAILED(hr)) {
    return hr;
  }
  copyAttributes(nativeDescriptor, descriptor.Get());
  descriptor->SetUINT32(MF_SD_PROTECTED, FALSE);
  ComPtr<IMFMediaTypeHandler> handler;
  hr = descriptor->GetMediaTypeHandler(&handler);
  if (FAILED(hr)) {
    return hr;
  }
  hr = handler->SetCurrentMediaType(type);
  if (FAILED(hr)) {
    return hr;
  }
  *result = descriptor.Detach();
  return S_OK;
}

} // namespace

WindowsSampleSource::~WindowsSampleSource() = default;

HRESULT WindowsSampleSource::Initialize(const std::string& path) {
  if (path.empty()) return E_INVALIDARG;
  const int size = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
  std::wstring url(static_cast<size_t>(size), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, url.data(), size);
  url.pop_back();

  ComPtr<IMFSourceResolver> resolver;
  HRESULT hr = MFCreateSourceResolver(&resolver);
  if (FAILED(hr)) return hr;
  MF_OBJECT_TYPE type = MF_OBJECT_INVALID;
  ComPtr<IUnknown> unknown;
  hr = resolver->CreateObjectFromURL(url.c_str(), MF_RESOLUTION_MEDIASOURCE, nullptr, &type, &unknown);
  if (FAILED(hr)) return hr;
  ComPtr<IMFMediaSource> native;
  hr = unknown.As(&native);
  if (FAILED(hr)) return hr;

  ComPtr<IMFPresentationDescriptor> nativeDescriptor;
  hr = native->CreatePresentationDescriptor(&nativeDescriptor);
  if (FAILED(hr)) return hr;
  DWORD streamCount = 0;
  hr = nativeDescriptor->GetStreamDescriptorCount(&streamCount);
  if (FAILED(hr)) return hr;

  // Expose the first video stream and, when present, the first audio stream. The Media Engine
  // needs the audio stream to drive the presentation clock for ordinary playback.
  DWORD videoStreamIndex = 0;
  DWORD audioStreamIndex = 0;
  ComPtr<IMFStreamDescriptor> videoDescriptor;
  ComPtr<IMFMediaTypeHandler> videoHandler;
  ComPtr<IMFStreamDescriptor> audioDescriptor;
  ComPtr<IMFMediaTypeHandler> audioHandler;
  for (DWORD index = 0; index < streamCount; ++index) {
    BOOL selected = FALSE;
    ComPtr<IMFStreamDescriptor> streamDescriptor;
    if (FAILED(nativeDescriptor->GetStreamDescriptorByIndex(index, &selected, &streamDescriptor))) {
      continue;
    }
    ComPtr<IMFMediaTypeHandler> handler;
    if (FAILED(streamDescriptor->GetMediaTypeHandler(&handler))) {
      continue;
    }
    GUID majorType = GUID_NULL;
    if (FAILED(handler->GetMajorType(&majorType))) {
      continue;
    }
    if (IsEqualGUID(majorType, MFMediaType_Video) && videoHandler == nullptr) {
      videoStreamIndex = index;
      videoDescriptor = std::move(streamDescriptor);
      videoHandler = std::move(handler);
    } else if (IsEqualGUID(majorType, MFMediaType_Audio) && audioHandler == nullptr) {
      audioStreamIndex = index;
      audioDescriptor = std::move(streamDescriptor);
      audioHandler = std::move(handler);
    }
  }
  if (videoHandler == nullptr || videoDescriptor == nullptr) {
    return MF_E_INVALIDMEDIATYPE;
  }
  const bool hasAudio = audioHandler != nullptr && audioDescriptor != nullptr;

  ComPtr<IMFAttributes> readerAttributes;
  hr = MFCreateAttributes(&readerAttributes, 2);
  if (FAILED(hr)) return hr;
  hr = readerAttributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
  if (FAILED(hr)) return hr;
  hr = readerAttributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
  if (FAILED(hr)) return hr;
  hr = MFCreateSourceReaderFromMediaSource(native.Get(), readerAttributes.Get(), &reader_);
  if (FAILED(hr)) return hr;
  for (DWORD index = 0; index < streamCount; ++index) {
    const bool video = index == videoStreamIndex;
    const bool audio = hasAudio && index == audioStreamIndex;
    reader_->SetStreamSelection(index, video || audio);
  }

  // The Source Reader converts compressed video to RGB32 by default. Setting the current type to
  // NV12 makes it decode into the format the Media Engine's renderer consumes.
  ComPtr<IMFMediaType> nativeVideoType;
  hr = videoHandler->GetCurrentMediaType(&nativeVideoType);
  if (FAILED(hr)) return hr;
  ComPtr<IMFMediaType> nv12Type;
  hr = createNv12MediaType(nativeVideoType.Get(), &nv12Type);
  if (FAILED(hr)) return hr;
  hr = reader_->SetCurrentMediaType(videoStreamIndex, nullptr, nv12Type.Get());
  if (FAILED(hr)) return hr;
  ComPtr<IMFMediaType> videoOutputType;
  hr = reader_->GetCurrentMediaType(videoStreamIndex, &videoOutputType);
  if (FAILED(hr)) return hr;

  ComPtr<IMFMediaType> audioOutputType;
  if (hasAudio) {
    hr = reader_->GetCurrentMediaType(audioStreamIndex, &audioOutputType);
    if (FAILED(hr)) return hr;
  }

  ComPtr<IMFStreamDescriptor> customVideoDescriptor;
  hr = createStreamDescriptor(0, videoOutputType.Get(), videoDescriptor.Get(), &customVideoDescriptor);
  if (FAILED(hr)) return hr;
  ComPtr<IMFStreamDescriptor> customAudioDescriptor;
  if (hasAudio) {
    hr = createStreamDescriptor(1, audioOutputType.Get(), audioDescriptor.Get(), &customAudioDescriptor);
    if (FAILED(hr)) return hr;
  }

  IMFStreamDescriptor* streamDescriptors[] = { customVideoDescriptor.Get(), customAudioDescriptor.Get() };
  const DWORD customStreamCount = hasAudio ? 2 : 1;
  ComPtr<IMFPresentationDescriptor> customDescriptor;
  hr = MFCreatePresentationDescriptor(customStreamCount, streamDescriptors, &customDescriptor);
  if (FAILED(hr)) return hr;
  copyAttributes(nativeDescriptor.Get(), customDescriptor.Get());
  UINT64 duration = 0;
  PROPVARIANT durationValue;
  PropVariantInit(&durationValue);
  if (SUCCEEDED(reader_->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &durationValue))) {
    if (durationValue.vt == VT_UI8) duration = durationValue.uhVal.QuadPart;
  }
  PropVariantClear(&durationValue);
  if (duration == 0) nativeDescriptor->GetUINT64(MF_PD_DURATION, &duration);
  customDescriptor->SetUINT64(MF_PD_DURATION, duration);
  for (DWORD index = 0; index < customStreamCount; ++index) {
    hr = customDescriptor->SelectStream(index);
    if (FAILED(hr)) return hr;
  }
  descriptor_ = customDescriptor;

  hr = MFCreateEventQueue(&events_);
  if (FAILED(hr)) return hr;
  hr = MFCreateAttributes(&sourceAttributes_, 0);
  if (FAILED(hr)) return hr;
  hr = MFCreateAttributes(&streamAttributes_, 0);
  if (FAILED(hr)) return hr;
  streamAttributes_->SetUINT32(MF_SD_PROTECTED, FALSE);

  {
    ComPtr<WindowsSampleStream> stream;
    stream.Attach(new WindowsSampleStream(0, videoStreamIndex, reader_.Get(), static_cast<IMFMediaSource*>(this),
            customVideoDescriptor.Get()));
    if (stream.Get() == nullptr) return E_OUTOFMEMORY;
    streams_.push_back({ std::move(stream), false });
  }
  if (hasAudio) {
    ComPtr<WindowsSampleStream> stream;
    stream.Attach(new WindowsSampleStream(1, audioStreamIndex, reader_.Get(), static_cast<IMFMediaSource*>(this),
            customAudioDescriptor.Get()));
    if (stream.Get() == nullptr) return E_OUTOFMEMORY;
    streams_.push_back({ std::move(stream), false });
  }
  return S_OK;
}

HRESULT STDMETHODCALLTYPE WindowsSampleSource::QueryInterface(REFIID riid, void** object) {
  if (object == nullptr) return E_POINTER;
  *object = nullptr;
  if (riid == IID_IUnknown || riid == __uuidof(IMFMediaSourceEx) || riid == __uuidof(IMFMediaSource)) {
    *object = static_cast<IMFMediaSourceEx*>(this);
    AddRef();
    return S_OK;
  }
  if (riid == __uuidof(IMFTrustedInput)) {
    *object = static_cast<IMFTrustedInput*>(this);
    AddRef();
    return S_OK;
  }
  if (riid == __uuidof(IMFGetService)) {
    *object = static_cast<IMFGetService*>(this);
    AddRef();
    return S_OK;
  }
  if (riid == __uuidof(IMFRateSupport)) {
    *object = static_cast<IMFRateSupport*>(this);
    AddRef();
    return S_OK;
  }
  if (riid == __uuidof(IMFRateControl)) {
    *object = static_cast<IMFRateControl*>(this);
    AddRef();
    return S_OK;
  }
  return E_NOINTERFACE;
}

WindowsSampleSource::StreamEntry* WindowsSampleSource::findStream(DWORD streamId) {
  for (auto& entry : streams_) {
    if (entry.stream != nullptr && entry.stream->StreamId() == streamId) {
      return &entry;
    }
  }
  return nullptr;
}

HRESULT WindowsSampleSource::GetCharacteristics(DWORD* characteristics) {
  if (characteristics == nullptr) return E_POINTER;
  *characteristics = MFMEDIASOURCE_CAN_SEEK | MFMEDIASOURCE_CAN_PAUSE;
  return S_OK;
}

HRESULT WindowsSampleSource::CreatePresentationDescriptor(IMFPresentationDescriptor** presentationDescriptor) {
  if (presentationDescriptor == nullptr || descriptor_ == nullptr) return E_POINTER;
  return descriptor_->Clone(presentationDescriptor);
}

HRESULT WindowsSampleSource::Start(IMFPresentationDescriptor* presentationDescriptor, const GUID* timeFormat,
        const PROPVARIANT* startPosition) {
  if (events_ == nullptr) return MF_E_SHUTDOWN;
  if (presentationDescriptor == nullptr || startPosition == nullptr) return E_INVALIDARG;
  if (timeFormat != nullptr && !IsEqualGUID(*timeFormat, GUID_NULL)) {
    return MF_E_UNSUPPORTED_TIME_FORMAT;
  }
  if (startPosition->vt != VT_I8 && startPosition->vt != VT_EMPTY) {
    return MF_E_UNSUPPORTED_TIME_FORMAT;
  }
  const bool seek = startPosition->vt == VT_I8 && startPosition->hVal.QuadPart > 0;
  if (seek && reader_ != nullptr) {
    reader_->SetCurrentPosition(GUID_NULL, *startPosition);
  }

  DWORD streamCount = 0;
  HRESULT hr = presentationDescriptor->GetStreamDescriptorCount(&streamCount);
  if (FAILED(hr)) return hr;
  std::vector<StreamEntry*> selected;
  for (DWORD index = 0; index < streamCount; ++index) {
    BOOL streamSelected = FALSE;
    ComPtr<IMFStreamDescriptor> streamDescriptor;
    if (FAILED(presentationDescriptor->GetStreamDescriptorByIndex(index, &streamSelected, &streamDescriptor))) {
      continue;
    }
    if (!streamSelected) {
      continue;
    }
    DWORD streamId = 0;
    if (FAILED(streamDescriptor->GetStreamIdentifier(&streamId))) {
      continue;
    }
    StreamEntry* entry = findStream(streamId);
    if (entry == nullptr || entry->stream == nullptr) {
      continue;
    }
    selected.push_back(entry);
    ComPtr<IUnknown> streamUnknown;
    hr = entry->stream->QueryInterface(IID_PPV_ARGS(&streamUnknown));
    if (FAILED(hr)) return hr;
    hr = events_->QueueEventParamUnk(entry->announced ? MEUpdatedStream : MENewStream, GUID_NULL, S_OK,
            streamUnknown.Get());
    if (FAILED(hr)) return hr;
    entry->announced = true;
    if (seek) {
      entry->stream->ResetEnded();
      hr = entry->stream->QueueSeekedEvent();
    } else {
      hr = entry->stream->QueueStartedEvent();
    }
    if (FAILED(hr)) return hr;
  }

  hr = seek ? events_->QueueEventParamVar(MESourceSeeked, GUID_NULL, S_OK, startPosition)
            : events_->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, startPosition);
  if (FAILED(hr)) return hr;
  state_ = State::Started;
  for (StreamEntry* entry: selected) {
    hr = entry->stream->RequestSample(nullptr);
    if (FAILED(hr)) return hr;
  }
  if (!selected.empty()) {
    bool allEnded = true;
    for (StreamEntry* entry: selected) {
      if (!entry->stream->Ended()) {
        allEnded = false;
        break;
      }
    }
    if (allEnded) {
      return events_->QueueEventParamVar(MEEndOfPresentation, GUID_NULL, S_OK, nullptr);
    }
  }
  return S_OK;
}

HRESULT WindowsSampleSource::Stop() {
  if (state_ == State::Stopped) return S_OK;
  state_ = State::Stopped;
  if (events_ == nullptr) return MF_E_SHUTDOWN;
  for (auto& entry : streams_) {
    if (entry.stream != nullptr) entry.stream->QueueStoppedEvent();
  }
  return events_->QueueEventParamVar(MESourceStopped, GUID_NULL, S_OK, nullptr);
}

HRESULT WindowsSampleSource::Pause() {
  if (state_ != State::Started) return S_OK;
  state_ = State::Paused;
  if (events_ == nullptr) return MF_E_SHUTDOWN;
  for (auto& entry : streams_) {
    if (entry.stream != nullptr) entry.stream->QueuePausedEvent();
  }
  return events_->QueueEventParamVar(MESourcePaused, GUID_NULL, S_OK, nullptr);
}

HRESULT WindowsSampleSource::Shutdown() {
  for (auto& entry : streams_) {
    if (entry.stream != nullptr) entry.stream->Shutdown();
  }
  reader_.Reset();
  descriptor_.Reset();
  sourceAttributes_.Reset();
  streamAttributes_.Reset();
  if (events_ != nullptr) {
    events_->Shutdown();
    events_.Reset();
  }
  return S_OK;
}

HRESULT WindowsSampleSource::GetEvent(DWORD flags, IMFMediaEvent** event) {
  return events_ != nullptr ? events_->GetEvent(flags, event) : MF_E_SHUTDOWN;
}
HRESULT WindowsSampleSource::BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) {
  return events_ != nullptr ? events_->BeginGetEvent(callback, state) : MF_E_SHUTDOWN;
}
HRESULT WindowsSampleSource::EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) {
  return events_ != nullptr ? events_->EndGetEvent(result, event) : MF_E_SHUTDOWN;
}
HRESULT WindowsSampleSource::QueueEvent(MediaEventType type, REFGUID extendedType, HRESULT status,
        const PROPVARIANT* value) {
  return events_ != nullptr ? events_->QueueEventParamVar(type, extendedType, status, value) : MF_E_SHUTDOWN;
}

HRESULT WindowsSampleSource::GetSourceAttributes(IMFAttributes** attributes) {
  if (attributes == nullptr) return E_POINTER;
  return sourceAttributes_ != nullptr ? sourceAttributes_.CopyTo(attributes) : MFCreateAttributes(attributes, 0);
}
HRESULT WindowsSampleSource::GetStreamAttributes(DWORD, IMFAttributes** attributes) {
  if (attributes == nullptr) return E_POINTER;
  return streamAttributes_ != nullptr ? streamAttributes_.CopyTo(attributes) : MFCreateAttributes(attributes, 0);
}
HRESULT WindowsSampleSource::SetD3DManager(IUnknown*) { return S_OK; }
HRESULT WindowsSampleSource::GetSlowestRate(MFRATE_DIRECTION direction, BOOL, float* rate) {
  if (rate == nullptr) return E_POINTER;
  if (direction == MFRATE_REVERSE) return MF_E_REVERSE_UNSUPPORTED;
  *rate = 0.0f;
  return S_OK;
}
HRESULT WindowsSampleSource::GetFastestRate(MFRATE_DIRECTION direction, BOOL, float* rate) {
  if (rate == nullptr) return E_POINTER;
  if (direction == MFRATE_REVERSE) return MF_E_REVERSE_UNSUPPORTED;
  *rate = 8.0f;
  return S_OK;
}
HRESULT WindowsSampleSource::IsRateSupported(BOOL thin, float rate, float* nearestRate) {
  if (thin) return MF_E_THINNING_UNSUPPORTED;
  if (rate < 0.0f) return MF_E_REVERSE_UNSUPPORTED;
  if (rate > 8.0f) return MF_E_UNSUPPORTED_RATE;
  if (nearestRate != nullptr) *nearestRate = rate;
  return S_OK;
}
HRESULT WindowsSampleSource::SetRate(BOOL thin, float rate) {
  if (events_ == nullptr) return MF_E_SHUTDOWN;
  HRESULT hr = IsRateSupported(thin, rate, nullptr);
  if (FAILED(hr)) return hr;
  currentRate_ = rate;
  PROPVARIANT value;
  PropVariantInit(&value);
  value.vt = VT_R4;
  value.fltVal = rate;
  const HRESULT queueHr = events_->QueueEventParamVar(MESourceRateChanged, GUID_NULL, S_OK, &value);
  PropVariantClear(&value);
  return queueHr;
}
HRESULT WindowsSampleSource::GetRate(BOOL* thin, float* rate) {
  if (thin != nullptr) *thin = FALSE;
  if (rate != nullptr) *rate = currentRate_;
  return S_OK;
}

HRESULT WindowsSampleSource::GetInputTrustAuthority(DWORD, REFIID, IUnknown**) { return MF_E_NOT_PROTECTED; }
HRESULT WindowsSampleSource::GetService(REFGUID service, REFIID riid, LPVOID* result) {
  if (result == nullptr) return E_POINTER;
  if (IsEqualGUID(service, MF_RATE_CONTROL_SERVICE)) {
    return QueryInterface(riid, result);
  }
  static_cast<void>(riid);
  return MF_E_UNSUPPORTED_SERVICE;
}

} // namespace coral
