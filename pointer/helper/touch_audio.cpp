#include "touch_feedback.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <unistd.h>

namespace pointer_pose {
namespace {
// The small public libpulse-simple ABI is loaded on demand. Touch stays
// available on systems without the PulseAudio compatibility library.
struct PulseStream;
struct SampleSpec { int format; uint32_t rate; uint8_t channels; };
struct BufferAttr { uint32_t maxlength, tlength, prebuf, minreq, fragsize; };
constexpr int kS16LE = 3, kPlayback = 1;
constexpr uint32_t kRate = 24'000;

bool PlayPulse(const std::string &wav) {
    std::ifstream file(wav, std::ios::binary);
    std::array<char, 44> header{};
    if (!file.read(header.data(), header.size()) || std::memcmp(header.data(), "RIFF", 4) ||
        std::memcmp(header.data() + 8, "WAVEfmt ", 8) || std::memcmp(header.data() + 36, "data", 4))
        return false;
    std::array<char, kRate / 5> samples{}; // Up to 100 ms of mono 16-bit PCM.
    file.read(samples.data(), samples.size());
    const auto bytes = file.gcount();
    if (bytes <= 0 || bytes == ssize_t(samples.size()) || bytes % 2) return false;
    if (void *lib = dlopen("libpulse-simple.so.0", RTLD_NOW | RTLD_LOCAL)) {
        const auto open = reinterpret_cast<PulseStream *(*)(const char *, const char *, int, const char *,
            const char *, const SampleSpec *, const void *, const BufferAttr *, int *)>(dlsym(lib, "pa_simple_new"));
        const auto write = reinterpret_cast<int (*)(PulseStream *, const void *, size_t, int *)>(dlsym(lib, "pa_simple_write"));
        const auto drain = reinterpret_cast<int (*)(PulseStream *, int *)>(dlsym(lib, "pa_simple_drain"));
        const auto free = reinterpret_cast<void (*)(PulseStream *)>(dlsym(lib, "pa_simple_free"));
        constexpr SampleSpec spec{kS16LE, kRate, 1};
        constexpr BufferAttr attr{UINT32_MAX, kRate / 10, 0, UINT32_MAX, UINT32_MAX};
        int error = 0;
        bool played = false;
        if (open && write && drain && free) {
            if (auto *stream = open(nullptr, "FrameHands", kPlayback, nullptr, "Touch feedback", &spec, nullptr, &attr, &error)) {
                played = write(stream, samples.data(), size_t(bytes), &error) == 0 && drain(stream, &error) == 0;
                free(stream);
            }
        }
        dlclose(lib);
        if (!played) std::fprintf(stderr, "fh-input: tap sound could not play through PulseAudio (%d)\n", error);
        return played;
    }
    return false;
}
}  // namespace

int PlayTouchSound() {
    std::error_code error;
    const auto exe = std::filesystem::read_symlink("/proc/self/exe", error);
    if (error) return 1;
    const auto wav = (exe.parent_path() / "touch.wav").string();
    if (!std::filesystem::is_regular_file(wav, error)) {
        std::fprintf(stderr, "fh-input: bundled tap sound is missing: %s\n", wav.c_str());
        return 1;
    }
    if (!std::getenv("XDG_RUNTIME_DIR")) {
        const auto runtime = "/run/user/" + std::to_string(getuid());
        setenv("XDG_RUNTIME_DIR", runtime.c_str(), 0);
    }
    if (PlayPulse(wav)) return 0;
    execlp("pw-play", "pw-play", "--latency=40ms", wav.c_str(), static_cast<char *>(nullptr));
    execlp("paplay", "paplay", "--latency-msec=40", wav.c_str(), static_cast<char *>(nullptr));
    std::fputs("fh-input: no session audio player is available for the tap sound\n", stderr);
    return 1;
}

}  // namespace pointer_pose
