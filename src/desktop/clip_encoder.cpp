#include "clip_encoder.hpp"
#include "engine/audio_desktop.hpp"
#include <Windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <stdexcept>
#include <thread>
#include <vector>

namespace engine {
namespace {
using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;
using Byte = std::uint8_t;

constexpr unsigned Width = ClipRecordingWidth;
constexpr unsigned Height = ClipRecordingHeight;
constexpr unsigned Fps = ClipRecordingFramesPerSecond;
constexpr unsigned AudioRate = 48000;
constexpr unsigned AudioPacketFrames = 1024;
constexpr unsigned FramesPerSlot = AudioRate / Fps;
constexpr auto MaxSlots = static_cast<unsigned>(ClipRecordingMaxSeconds * Fps);
constexpr auto MaxAudioFrames = static_cast<unsigned>(ClipRecordingMaxSeconds * AudioRate);
constexpr std::size_t LumaBytes = std::size_t(Width) * Height;
constexpr std::size_t Nv12Bytes = LumaBytes * 3 / 2;
constexpr std::uint64_t MaxSnapshotPixels = 3840ull * 2160;
constexpr LONGLONG TicksPerSecond = 10000000;
static_assert(AudioRate % Fps == 0 && Width % 2 == 0 && Height % 2 == 0);

enum class State { Recording, Finalizing, Publishing, Saved, Failed, Cancelled };

void check(HRESULT hr, const char* operation) {
    if (FAILED(hr))
        throw std::runtime_error(std::string(operation) + " failed (" +
                                 std::to_string(static_cast<unsigned long>(hr)) + ")");
}

struct Com {
    Com() { check(CoInitializeEx(nullptr, COINIT_MULTITHREADED), "Initialize recording COM"); }
    ~Com() { CoUninitialize(); }
};

struct Foundation {
    Foundation() { check(MFStartup(MF_VERSION, MFSTARTUP_FULL), "Start recording Media Foundation"); }
    ~Foundation() { MFShutdown(); }
};

std::filesystem::path resolveDestination(const std::filesystem::path& path) {
    auto extension = path.extension().wstring();
    std::ranges::transform(extension, extension.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    if (path.empty() || extension != L".mp4" || path.native().find(L'\0') != std::wstring::npos)
        throw std::invalid_argument("Recording requires a destination with an .mp4 extension");
    auto destination = std::filesystem::absolute(path).lexically_normal();
    if (!std::filesystem::is_directory(destination.parent_path()))
        throw std::invalid_argument("Recording destination folder does not exist");
    if (std::filesystem::exists(destination))
        throw std::invalid_argument("Recording destination already exists");
    return destination;
}

class TemporaryFile {
public:
    explicit TemporaryFile(const std::filesystem::path& directory) {
        GUID id{};
        check(CoCreateGuid(&id), "Choose recording temporary file");
        std::array<wchar_t, 39> name{};
        if (!StringFromGUID2(id, name.data(), static_cast<int>(name.size())))
            throw std::runtime_error("Could not name recording temporary file");
        path_ = directory / (std::wstring(L".webengine-clip-") + name.data() + L".tmp");
        check(MFCreateFile(MF_ACCESSMODE_READWRITE, MF_OPENMODE_FAIL_IF_EXIST, MF_FILEFLAGS_NONE,
                           path_.c_str(), &stream),
              "Open recording temporary file");
    }

    ~TemporaryFile() {
        stream.Reset();
        if (!path_.empty()) DeleteFileW(path_.c_str());
    }

    void publish(const std::filesystem::path& destination) {
        // The MP4 sink closes its byte stream during Finalize.
        stream.Reset();
        if (!MoveFileExW(path_.c_str(), destination.c_str(), MOVEFILE_WRITE_THROUGH))
            check(HRESULT_FROM_WIN32(GetLastError()), "Publish recording");
        path_.clear();
    }

    ComPtr<IMFByteStream> stream;

private:
    std::filesystem::path path_;
};

ComPtr<IMFMediaType> videoFormat(const GUID& subtype) {
    ComPtr<IMFMediaType> type;
    check(MFCreateMediaType(&type), "Create recording video format");
    check(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video), "Set video major type");
    check(type->SetGUID(MF_MT_SUBTYPE, subtype), "Set video subtype");
    check(MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, Width, Height), "Set video size");
    check(MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, Fps, 1), "Set video frame rate");
    check(MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1), "Set video aspect ratio");
    check(type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive), "Set progressive video");
    check(type->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709), "Set video primaries");
    check(type->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709), "Set video transfer function");
    check(type->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709), "Set video color matrix");
    check(type->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235), "Set video color range");
    return type;
}

ComPtr<IMFMediaType> audioFormat(const GUID& subtype, UINT32 bytesPerSecond, UINT32 alignment) {
    ComPtr<IMFMediaType> type;
    check(MFCreateMediaType(&type), "Create recording audio format");
    check(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio), "Set audio major type");
    check(type->SetGUID(MF_MT_SUBTYPE, subtype), "Set audio subtype");
    check(type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2), "Set stereo audio");
    check(type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, AudioRate), "Set audio sample rate");
    check(type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16), "Set audio bit depth");
    check(type->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, bytesPerSecond), "Set audio byte rate");
    check(type->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, alignment), "Set audio block alignment");
    return type;
}

class Writer {
public:
    Writer(IMFByteStream& file, bool audioEnabled) {
        ComPtr<IMFAttributes> settings;
        check(MFCreateAttributes(&settings, 1), "Create recording writer settings");
        check(settings->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4),
              "Select MP4 recording");
        check(MFCreateSinkWriterFromURL(nullptr, &file, settings.Get(), &sink_), "Create MP4 writer");
        auto encodedVideo = videoFormat(MFVideoFormat_H264);
        check(encodedVideo->SetUINT32(MF_MT_AVG_BITRATE, 6000000), "Set H.264 bit rate");
        check(sink_->AddStream(encodedVideo.Get(), &video_), "Add H.264 track");
        if (audioEnabled) {
            auto encodedAudio = audioFormat(MFAudioFormat_AAC, 16000, 1);
            check(sink_->AddStream(encodedAudio.Get(), &audio_), "Add AAC track");
            auto pcm = audioFormat(MFAudioFormat_PCM, AudioRate * 4, 4);
            check(sink_->SetInputMediaType(audio_, pcm.Get(), nullptr), "Connect PCM to AAC encoder");
        }
        auto nv12 = videoFormat(MFVideoFormat_NV12);
        check(nv12->SetUINT32(MF_MT_DEFAULT_STRIDE, Width), "Set NV12 stride");
        check(sink_->SetInputMediaType(video_, nv12.Get(), nullptr), "Connect NV12 to H.264 encoder");
        check(sink_->BeginWriting(), "Begin MP4 recording");
    }

    void video(std::span<const Byte> bytes, unsigned first, unsigned last) {
        write(video_, std::as_bytes(bytes), first, last, Fps);
    }

    void audio(std::span<const std::int16_t> samples, unsigned first) {
        write(audio_, std::as_bytes(samples), first, first + static_cast<unsigned>(samples.size() / 2),
              AudioRate);
    }

    void finish() {
        check(sink_->Finalize(), "Finalize MP4 recording");
        sink_.Reset();
    }

private:
    ComPtr<IMFSinkWriter> sink_;
    DWORD video_ = 0;
    DWORD audio_ = 0;

    void write(DWORD stream, std::span<const std::byte> bytes, unsigned first, unsigned last,
               unsigned rate) {
        ComPtr<IMFMediaBuffer> buffer;
        const auto size = static_cast<DWORD>(bytes.size());
        check(MFCreateMemoryBuffer(size, &buffer), "Allocate encoder input buffer");
        BYTE* data = nullptr;
        check(buffer->Lock(&data, nullptr, nullptr), "Map encoder input buffer");
        std::memcpy(data, bytes.data(), size);
        check(buffer->Unlock(), "Unmap encoder input buffer");
        check(buffer->SetCurrentLength(size), "Set encoder input size");
        ComPtr<IMFSample> sample;
        check(MFCreateSample(&sample), "Create encoder sample");
        check(sample->AddBuffer(buffer.Get()), "Attach encoder input");
        const auto start = first * TicksPerSecond / rate;
        const auto end = last * TicksPerSecond / rate;
        check(sample->SetSampleTime(start), "Timestamp encoder sample");
        check(sample->SetSampleDuration(end - start), "Set encoder sample duration");
        check(sink_->WriteSample(stream, sample.Get()), "Encode recording sample");
    }
};

template<class T, std::size_t Capacity>
class Queue {
public:
    T* reserve() noexcept {
        const auto index = submitted_.load(std::memory_order_relaxed);
        if (index - completed_.load(std::memory_order_acquire) >= Capacity) return nullptr;
        return &slots_[index % Capacity];
    }

    void push() noexcept { submitted_.fetch_add(1, std::memory_order_release); }

    const T* front() const noexcept {
        const auto index = completed_.load(std::memory_order_relaxed);
        if (index == submitted_.load(std::memory_order_acquire)) return nullptr;
        return &slots_[index % Capacity];
    }

    void pop() noexcept { completed_.fetch_add(1, std::memory_order_release); }

private:
    std::array<T, Capacity> slots_{};
    std::atomic<std::uint64_t> submitted_{0};
    std::atomic<std::uint64_t> completed_{0};
};

struct VideoPacket {
    std::vector<Byte> pixels;
    unsigned width = 0;
    unsigned height = 0;
    unsigned slot = 0;
    bool bgra = false;
};

struct AudioPacket {
    std::array<float, AudioPacketFrames * 2> samples{};
    unsigned first = 0;
    unsigned count = 0;
};

bool copyFrame(VideoPacket& packet, ClipFrameView frame) {
    if (!frame.width || !frame.height || std::uint64_t(frame.width) * 4 > frame.rowPitch ||
        std::uint64_t(frame.rowPitch) * (frame.height - 1) + std::uint64_t(frame.width) * 4 >
            frame.pixels.size())
        return false;

    // Bound the queue even when a consumer selects an unusually large backbuffer.
    unsigned step = 1;
    unsigned width = frame.width;
    unsigned height = frame.height;
    while (std::uint64_t(width) * height > MaxSnapshotPixels) {
        step *= 2;
        width = (frame.width - 1) / step + 1;
        height = (frame.height - 1) / step + 1;
    }
    packet.pixels.resize(std::size_t(width) * height * 4);
    packet.width = width;
    packet.height = height;
    packet.bgra = frame.bgra;
    for (unsigned y = 0; y < height; ++y) {
        const auto* source = frame.pixels.data() + std::size_t(y * step) * frame.rowPitch;
        auto* dest = packet.pixels.data() + std::size_t(y) * width * 4;
        if (step == 1) {
            std::memcpy(dest, source, std::size_t(width) * 4);
        } else {
            for (unsigned x = 0; x < width; ++x)
                std::memcpy(dest + std::size_t(x) * 4, source + std::size_t(x) * step * 4, 4);
        }
    }
    return true;
}

void toNv12(const VideoPacket& packet, std::span<Byte> target) {
    const auto scale = std::min(double(Width) / packet.width, double(Height) / packet.height);
    // Align placement and size to the 4:2:0 chroma grid.
    const unsigned width = std::clamp(static_cast<unsigned>(std::lround(packet.width * scale)) & ~1u,
                                      2u, Width);
    const unsigned height = std::clamp(static_cast<unsigned>(std::lround(packet.height * scale)) & ~1u,
                                       2u, Height);
    const auto left = ((Width - width) / 2) & ~1u;
    const auto top = ((Height - height) / 2) & ~1u;
    std::fill_n(target.begin(), LumaBytes, Byte(16));
    std::fill(target.begin() + LumaBytes, target.end(), Byte(128));
    std::array<unsigned, Width> xOffsets{};
    for (unsigned x = 0; x < width; ++x)
        xOffsets[x] = static_cast<unsigned>((std::uint64_t(x) * 2 + 1) * packet.width / (2 * width)) * 4;

    const unsigned red = packet.bgra ? 2 : 0;
    const unsigned blue = packet.bgra ? 0 : 2;
    for (unsigned y = 0; y < height; y += 2) {
        const auto row = [&](unsigned sy) {
            return packet.pixels.data() + std::size_t((std::uint64_t(sy) * 2 + 1) * packet.height /
                                                       (2 * height)) * packet.width * 4;
        };
        const std::array source{row(y), row(y + 1)};
        auto* luma = target.data() + (top + y) * Width + left;
        auto* chroma = target.data() + LumaBytes + (top + y) / 2 * Width + left;
        for (unsigned x = 0; x < width; x += 2) {
            int rSum = 0;
            int gSum = 0;
            int bSum = 0;
            for (unsigned dy = 0; dy < 2; ++dy) {
                for (unsigned dx = 0; dx < 2; ++dx) {
                    const auto* pixel = source[dy] + xOffsets[x + dx];
                    const int r = pixel[red], g = pixel[1], b = pixel[blue];
                    luma[dy * Width + x + dx] = static_cast<Byte>(16 + ((47 * r + 157 * g + 16 * b + 128) >> 8));
                    rSum += r;
                    gSum += g;
                    bSum += b;
                }
            }
            chroma[x] = static_cast<Byte>(128 + ((-26 * rSum - 86 * gSum + 112 * bSum + 512) >> 10));
            chroma[x + 1] = static_cast<Byte>(128 + ((112 * rSum - 102 * gSum - 10 * bSum + 512) >> 10));
        }
    }
}

class AudioWriter {
public:
    explicit AudioWriter(Writer& writer) : writer_(writer) {}

    void append(const AudioPacket& packet, unsigned until) {
        silence(std::min(packet.first, until));
        const auto end = std::min(packet.first + packet.count, until);
        while (cursor_ < end) {
            const auto input = std::size_t(cursor_ - packet.first) * 2;
            const auto output = std::size_t(cursor_ % AudioPacketFrames) * 2;
            samples_[output] = pcm(packet.samples[input]);
            samples_[output + 1] = pcm(packet.samples[input + 1]);
            advance(1);
        }
    }

    void finish(unsigned until) {
        const auto end = (until + AudioPacketFrames - 1) / AudioPacketFrames * AudioPacketFrames;
        silence(end);
    }

    bool catchUp(unsigned until) {
        constexpr auto GraceFrames = AudioRate / 4;
        if (until <= cursor_ + GraceFrames) return false;
        silence(until - GraceFrames);
        return true;
    }

private:
    Writer& writer_;
    std::array<std::int16_t, AudioPacketFrames * 2> samples_{};
    unsigned cursor_ = 0;

    static std::int16_t pcm(float sample) noexcept {
        if (!std::isfinite(sample)) return 0;
        return static_cast<std::int16_t>(std::lround(std::clamp(sample, -1.f, 1.f) * 32767));
    }

    void advance(unsigned count) {
        cursor_ += count;
        if (cursor_ % AudioPacketFrames == 0)
            writer_.audio(samples_, cursor_ - AudioPacketFrames);
    }

    void silence(unsigned until) {
        while (cursor_ < until) {
            const unsigned offset = cursor_ % AudioPacketFrames;
            const unsigned count = std::min(until - cursor_, AudioPacketFrames - offset);
            std::fill_n(samples_.begin() + 2 * offset, 2 * count, std::int16_t(0));
            advance(count);
        }
    }
};
}

struct ClipEncoder::Impl {
    std::filesystem::path destination;
    const bool audioEnabled;
    Queue<VideoPacket, 3> video;
    Queue<AudioPacket, 192> audio;
    std::atomic<State> state{State::Recording};
    std::atomic<std::uint64_t> changed{0};
    mutable std::mutex errorMutex;
    std::string error;
    std::shared_ptr<ClipAudioTap> tap;
    unsigned lastVideoSlot = 0;
    unsigned endSlot = 0;
    unsigned nextAudioFrame = 0;
    bool submittedVideo = false;
    std::uint64_t droppedVideoFrames = 0;
    double elapsed = 0;
    std::jthread worker;

    Impl(std::filesystem::path output, bool audioEnabled)
        : destination(std::move(output)), audioEnabled(audioEnabled), worker([this] { run(); }) {}

    void notify() noexcept {
        changed.fetch_add(1, std::memory_order_release);
        changed.notify_one();
    }

    void fail(const char* message) noexcept {
        try {
            std::lock_guard lock(errorMutex);
            error = message;
        } catch (...) {}
        auto current = state.load(std::memory_order_relaxed);
        while (current != State::Cancelled && current != State::Saved && current != State::Failed &&
               !state.compare_exchange_weak(current, State::Failed, std::memory_order_acq_rel)) {}
        notify();
    }

    void run() noexcept {
        try {
            if (state.load() == State::Cancelled) return;
            Com com;
            Foundation foundation;
            TemporaryFile output(destination.parent_path());
            Writer writer(*output.stream.Get(), audioEnabled);
            AudioWriter audioWriter(writer);
            std::vector<Byte> pending(Nv12Bytes);
            bool haveFrame = false;
            unsigned previousSlot = 0;
            unsigned audioLimit = 0;
            for (;;) {
                const auto epoch = changed.load(std::memory_order_acquire);
                const auto current = state.load(std::memory_order_acquire);
                if (current == State::Cancelled || current == State::Failed) return;
                if (const auto* packet = video.front()) {
                    if (haveFrame) {
                        writer.video(pending, previousSlot, packet->slot);
                        audioLimit = packet->slot * FramesPerSlot;
                    }
                    toNv12(*packet, pending);
                    previousSlot = packet->slot;
                    haveFrame = true;
                    video.pop();
                } else if (current == State::Finalizing) {
                    if (!haveFrame) throw std::runtime_error("Recording contains no rendered frames");
                    writer.video(pending, previousSlot, endSlot);
                    if (audioEnabled) {
                        audioLimit = endSlot * FramesPerSlot;
                        while (const auto* audioPacket = audio.front()) {
                            if (state.load() == State::Cancelled) return;
                            audioWriter.append(*audioPacket, audioLimit);
                            audio.pop();
                        }
                        audioWriter.finish(audioLimit);
                    }
                    writer.finish();
                    auto expected = State::Finalizing;
                    if (!state.compare_exchange_strong(expected, State::Publishing)) return;
                    output.publish(destination);
                    state.store(State::Saved, std::memory_order_release);
                    return;
                } else if (!audioEnabled || !drainAudio(audioWriter, audioLimit)) {
                    changed.wait(epoch, std::memory_order_acquire);
                    continue;
                }
                if (audioEnabled) drainAudio(audioWriter, audioLimit);
            }
        } catch (const std::exception& exception) {
            fail(exception.what());
        } catch (...) {
            fail("Recording encoder failed unexpectedly");
        }
    }

    bool drainAudio(AudioWriter& writer, unsigned until) {
        if (const auto* packet = audio.front(); packet && packet->first + packet->count <= until) {
            writer.append(*packet, until);
            audio.pop();
            return true;
        }
        return writer.catchUp(until);
    }
};

ClipEncoder::ClipEncoder(const std::filesystem::path& destination, bool audioEnabled)
    : impl_(std::make_unique<Impl>(resolveDestination(destination), audioEnabled)) {}

ClipEncoder::~ClipEncoder() {
    if (impl_->state.load(std::memory_order_acquire) == State::Recording) {
        cancel();
    } else if (impl_->tap) {
        impl_->tap->detach(*this);
    }
}

void ClipEncoder::connectAudio(DesktopAudioBackend& audio, Clock::time_point clipStart) {
    auto& self = *impl_;
    if (!self.audioEnabled || self.tap || self.state.load() != State::Recording)
        throw std::logic_error("Recording cannot attach an audio device in this state");
    auto tap = audio.clipAudioTap();
    tap->attach(*this, clipStart);
    self.tap = std::move(tap);
}

bool ClipEncoder::submitVideo(ClipFrameView frame, double elapsedSeconds) {
    auto& self = *impl_;
    if (self.state.load(std::memory_order_acquire) != State::Recording) return false;
    if (!std::isfinite(elapsedSeconds) || elapsedSeconds < 0 ||
        elapsedSeconds >= ClipRecordingMaxSeconds) {
        ++self.droppedVideoFrames;
        return false;
    }
    self.elapsed = std::max(self.elapsed, elapsedSeconds);
    const auto slot = self.submittedVideo ? std::min(MaxSlots - 1, static_cast<unsigned>(
        std::floor(elapsedSeconds * Fps + 1e-8))) : 0;
    if (self.submittedVideo && slot <= self.lastVideoSlot) {
        ++self.droppedVideoFrames;
        return false;
    }
    try {
        auto* packet = self.video.reserve();
        if (!packet || !copyFrame(*packet, frame)) {
            ++self.droppedVideoFrames;
            return false;
        }
        packet->slot = slot;
        self.lastVideoSlot = slot;
        self.submittedVideo = true;
        self.video.push();
        self.notify();
        return true;
    } catch (const std::exception& exception) {
        self.fail(exception.what());
        return false;
    }
}

void ClipEncoder::submitAudio(std::span<const float> stereo, double elapsedSeconds) noexcept {
    auto& self = *impl_;
    if (!self.audioEnabled || self.state.load(std::memory_order_acquire) != State::Recording ||
        stereo.empty() || stereo.size() % 2 || stereo.size() > AudioPacketFrames * 2 ||
        !std::isfinite(elapsedSeconds) || elapsedSeconds < -1 ||
        elapsedSeconds >= ClipRecordingMaxSeconds) return;

    const auto clockFrame = std::lround(elapsedSeconds * AudioRate);
    const auto skip = static_cast<unsigned>(std::max(0l, -clockFrame));
    const auto sourceCount = static_cast<unsigned>(stereo.size() / 2);
    if (skip >= sourceCount) return;
    const auto clockFirst = static_cast<unsigned>(std::max(0l, clockFrame));
    // Preserve sample continuity through normal SDL callback and device-buffer jitter.
    // A larger interruption resumes on the wall clock and leaves a silent gap.
    constexpr auto JitterTolerance = AudioRate / 25;
    const auto first = !self.nextAudioFrame || clockFirst > self.nextAudioFrame + JitterTolerance
        ? clockFirst : self.nextAudioFrame;
    const auto count = std::min(sourceCount - skip, MaxAudioFrames - first);
    self.nextAudioFrame = first + count;
    if (!count) return;
    if (auto* packet = self.audio.reserve()) {
        packet->first = first;
        packet->count = count;
        std::copy_n(stereo.begin() + 2 * skip, count * 2, packet->samples.begin());
        self.audio.push();
        self.notify();
    }
}

void ClipEncoder::stop(double elapsedSeconds) {
    auto& self = *impl_;
    if (!std::isfinite(elapsedSeconds) || elapsedSeconds < 0)
        throw std::invalid_argument("Invalid recording duration");
    if (self.tap) self.tap->detach(*this);
    if (self.state.load(std::memory_order_acquire) != State::Recording) return;
    self.elapsed = std::clamp(std::max(self.elapsed, elapsedSeconds), 0., double(ClipRecordingMaxSeconds));
    self.endSlot = std::max(self.lastVideoSlot + 1,
                            static_cast<unsigned>(std::ceil(self.elapsed * Fps)));
    auto expected = State::Recording;
    self.state.compare_exchange_strong(expected, State::Finalizing);
    self.notify();
}

void ClipEncoder::cancel() noexcept {
    auto& self = *impl_;
    if (self.tap) self.tap->detach(*this);
    auto state = self.state.load(std::memory_order_acquire);
    while (state == State::Recording || state == State::Finalizing) {
        if (self.state.compare_exchange_weak(state, State::Cancelled)) {
            self.notify();
            break;
        }
    }
}

ClipRecordingStatus ClipEncoder::status() const {
    const auto& self = *impl_;
    auto state = ClipRecordingState::Recording;
    switch (self.state.load(std::memory_order_acquire)) {
    case State::Recording: break;
    case State::Finalizing:
    case State::Publishing: state = ClipRecordingState::Finalizing; break;
    case State::Saved: state = ClipRecordingState::Saved; break;
    case State::Failed: state = ClipRecordingState::Failed; break;
    case State::Cancelled: state = ClipRecordingState::Cancelled; break;
    }
    std::lock_guard lock(self.errorMutex);
    return {state, self.elapsed, self.droppedVideoFrames, self.error};
}

void ClipAudioTap::attach(ClipEncoder& encoder, Clock::time_point clipStart) {
    std::lock_guard lock(mutex_);
    if (encoder_) throw std::logic_error("Audio device already has an active recording");
    start_ = clipStart;
    encoder_ = &encoder;
    active_.store(true, std::memory_order_release);
}

void ClipAudioTap::detach(ClipEncoder& encoder) noexcept {
    std::lock_guard lock(mutex_);
    if (encoder_ == &encoder) {
        encoder_ = nullptr;
        active_.store(false, std::memory_order_release);
    }
}

void ClipAudioTap::submit(std::span<const float> stereo, Clock::time_point at) noexcept {
    std::unique_lock lock(mutex_, std::try_to_lock);
    if (lock && encoder_)
        encoder_->submitAudio(stereo, std::chrono::duration<double>(at - start_).count());
}
}
