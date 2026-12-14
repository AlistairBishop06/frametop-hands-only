#include "touch_feedback.h"

#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <sys/wait.h>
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

bool SilentSink(const std::string &name) {
    return name == "auto_null" || name == "null" || name == "dummy" || name.find("null-sink") != std::string::npos;
}

std::string SessionSink() {
    std::array<char, 512> line{};
    std::string sink;
    if (FILE *query = popen("timeout 0.3s pactl get-default-sink 2>/dev/null", "r")) {
        if (std::fgets(line.data(), line.size(), query)) {
            sink = line.data();
            if (const auto eol = sink.find_first_of("\r\n"); eol != std::string::npos) sink.resize(eol);
        }
        if (pclose(query) != 0) sink.clear();
    }
    if (!SilentSink(sink)) return sink;

    sink.clear();
    if (FILE *query = popen("LC_ALL=C timeout 0.3s pactl list short sinks 2>/dev/null", "r")) {
        while (std::fgets(line.data(), line.size(), query)) {
            std::istringstream row(line.data());
            std::string id, name, driver, format, channels, rate, state;
            if (!(row >> id >> name >> driver >> format >> channels >> rate >> state) ||
                (name.find("alsa_output.") != 0 && name.find("bluez_output.") != 0)) continue;
            if (sink.empty()) sink = name;
            if (state == "RUNNING") sink = name;
        }
        if (pclose(query) != 0) sink.clear();
    }
    return sink;
}

bool PlayPulse(const std::string &wav, const std::string &sink) {
    std::ifstream file(wav, std::ios::binary);
    std::array<char, 44> header{};
    if (!file.read(header.data(), header.size()) || std::memcmp(header.data(), "RIFF", 4) ||
        std::memcmp(header.data() + 8, "WAVEfmt ", 8) || std::memcmp(header.data() + 36, "data", 4))
        return false;
    std::array<char, kRate * 2 / 5> samples{}; // Up to 200 ms of mono 16-bit PCM.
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
            const auto *device = sink.empty() ? nullptr : sink.c_str();
            if (auto *stream = open(nullptr, "FrameHands", kPlayback, device, "Touch feedback", &spec, nullptr, &attr, &error)) {
                played = write(stream, samples.data(), size_t(bytes), &error) == 0 && drain(stream, &error) == 0;
                free(stream);
            }
        }
        dlclose(lib);
        return played;
    }
    return false;
}

bool PlayWith(const char *player, const char *latency, const std::string &target, const std::string &wav) {
    const pid_t child = fork();
    if (child < 0) return false;
    if (child == 0) {
        const char *args[] = {"timeout", "-k", "0.2s", "0.8s", player, latency,
                              target.empty() ? wav.c_str() : target.c_str(),
                              target.empty() ? nullptr : wav.c_str(), nullptr};
        execvp(args[0], const_cast<char **>(args));
        _exit(127);
    }
    int status = 0;
    pid_t result;
    do { result = waitpid(child, &status, 0); } while (result < 0 && errno == EINTR);
    return result == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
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
    const char *runtimeDir = std::getenv("XDG_RUNTIME_DIR");
    if (!runtimeDir || !*runtimeDir) {
        const auto runtime = "/run/user/" + std::to_string(getuid());
        setenv("XDG_RUNTIME_DIR", runtime.c_str(), 1);
    }
    const auto sink = SessionSink();
    if (PlayPulse(wav, sink) ||
        PlayWith("pw-play", "--latency=30ms", sink.empty() ? "" : "--target=" + sink, wav) ||
        PlayWith("paplay", "--latency-msec=30", sink.empty() ? "" : "--device=" + sink, wav)) return 0;
    std::fputs("fh-input: tap sound failed on the SteamOS user audio session\n", stderr);
    return 1;
}

}  // namespace pointer_pose
