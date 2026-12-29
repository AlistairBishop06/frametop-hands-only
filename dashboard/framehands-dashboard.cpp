// On-demand SteamVR dashboard overlay, launched from the + menu.
// A separate oneshot systemd unit registers the app; this UI is never auto-started.
// Closing the UI destroys the overlay but does NOT change hand-tracking settings.
#include <openvr.h>
#include "../config/hand_calibration.h"
#include "../config/tracking_rate.h"
#include "../config/interaction_mode.h"
#include "../config/quick_menu.h"
#include "../config/dashboard_touch.h"
#include "../renderer/panel_texture.h"
#include "advanced_options.h"
#include "game_scene.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#define STB_TRUETYPE_IMPLEMENTATION
#include "overlay_font.h"

namespace {
using framehands::InteractionMode;
using framehands::GazeSource;
using framehands::ReadGazeSource;
using framehands::ReadInteractionMode;
using framehands::TwoFistMenuEnabled;
constexpr int W = 1280, H = 1580;
struct RGB { uint8_t r, g, b; };
struct Box {
    int x0, y0, x1, y1;
    bool Contains(float x, float y) const { return x >= x0 && x < x1 && y >= y0 && y < y1; }
};
constexpr Box kClose{1144, 56, 1224, 136};
constexpr Box kTracking{56, 184, 1224, 376};
constexpr Box kCalibration{886, 395, 1224, 449};
constexpr Box kGestures{662, 395, 870, 449};
constexpr Box kAdvanced{374, 395, 646, 449};
constexpr Box kAdvancedReset{56, 1462, 422, 1542};
constexpr Box kAdvancedCancel{740, 1462, 956, 1542};
constexpr Box kAdvancedSave{972, 1462, 1224, 1542};
constexpr Box kGazeField{768, 572, 1192, 612};
constexpr Box kGazeHead{768, 616, 1192, 670};
constexpr Box kGazeEyes{768, 670, 1192, 724};
constexpr Box kTwoFistMenu{56, 190, 1224, 408};
constexpr Box kQuickMenuOptions{56, 432, 1224, 526};
constexpr Box kCalibrationStart{88, 820, 550, 900};
constexpr Box kCalibrationReset{624, 820, 1192, 900};
constexpr Box kCalibrationCard{56, 184, 1224, 934};
constexpr Box kVisuals{56, 460, 1224, 566};
constexpr Box kGamePause{56, 672, 1224, 778};
struct InteractionOption {
    InteractionMode mode;
    const char *value;
    const char *label;
    Box box;
};
constexpr InteractionOption kInteractionOptions[] = {
    {InteractionMode::Aim, "aim", "Aim & Pinch", {88, 616, 446, 661}},
    {InteractionMode::Touch, "touch", "Direct Touch", {460, 616, 818, 661}},
    {InteractionMode::Gaze, "gaze", "Gaze Assisted", {832, 616, 1192, 661}},
};
constexpr Box kSlider{88, 936, 1192, 990};
constexpr Box kColour{80, 1102, 1200, 1182};
constexpr Box kHandModels{744, 1048, 1192, 1098};
constexpr Box kStable{780, 1306, 982, 1370};
constexpr Box kDev{986, 1306, 1188, 1370};
constexpr Box kUpdate{844, 1425, 1192, 1501};
constexpr auto kUpdateCheckInterval = std::chrono::minutes(15);
constexpr int kSliderLeft = 88, kSliderRight = 1192;
std::optional<Box> touchButton;
int touchPage = -1;
std::vector<uint8_t> pixels(W * H * 4);
std::string updateStatus = "CHECK FOR UPDATES";
bool automaticUpdateStatus = false;
std::string handColour = "white";
std::string handModel = "asset";
bool modelGalleryOpen = false;
struct HandModelCard { std::string id, label; };
std::vector<HandModelCard> handModels;
std::vector<uint8_t> modelPreviews;
constexpr int kModelPreviewW = 160, kModelPreviewH = 150;
std::string updateChannel = "stable";
constexpr const char *kColourNames[] = {"red", "orange", "yellow", "green", "blue", "purple", "black", "white"};
constexpr RGB kColourSwatches[] = {{226, 98, 93}, {240, 159, 80}, {235, 207, 95}, {109, 185, 131},
                                   {101, 159, 223}, {171, 128, 203}, {11, 17, 19}, {241, 245, 245}};

OverlayFont font;
void LoadFont() {
    const auto path = std::filesystem::read_symlink("/proc/self/exe")
        .parent_path().parent_path() / "assets/InterVariable.ttf";
    if (!font.Load(path)) std::cerr << "framehands-dashboard: Inter font unavailable: " << path << '\n';
}
// Retained only as a fallback if the packaged font is unavailable.
const uint8_t *Glyph(char c) {
    static const uint8_t font[39][7] = {
        {14,17,17,31,17,17,17}, // A
        {30,17,17,30,17,17,30}, // B
        {15,16,16,16,16,16,15}, // C
        {30,17,17,17,17,17,30}, // D
        {31,16,16,30,16,16,31}, // E
        {31,16,16,30,16,16,16}, // F
        {15,16,16,23,17,17,15}, // G
        {17,17,17,31,17,17,17}, // H
        {31,4,4,4,4,4,31},       // I
        {7,2,2,2,18,18,12},     // J
        {17,18,20,24,20,18,17}, // K
        {16,16,16,16,16,16,31}, // L
        {17,27,21,21,17,17,17}, // M
        {17,25,21,19,17,17,17}, // N
        {14,17,17,17,17,17,14}, // O
        {30,17,17,30,16,16,16}, // P
        {14,17,17,17,21,18,13}, // Q
        {30,17,17,30,20,18,17}, // R
        {15,16,16,14,1,1,30},   // S
        {31,4,4,4,4,4,4},       // T
        {17,17,17,17,17,17,14}, // U
        {17,17,17,17,17,10,4},  // V
        {17,17,17,21,21,21,10}, // W
        {17,17,10,4,10,17,17},  // X
        {17,17,10,4,4,4,4},     // Y
        {31,1,2,4,8,16,31},    // Z
        {14,17,19,21,25,17,14}, // 0
        {4,12,4,4,4,4,14},     // 1
        {14,17,1,2,4,8,31},    // 2
        {30,1,1,14,1,1,30},    // 3
        {2,6,10,18,31,2,2},    // 4
        {31,16,16,30,1,1,30},  // 5
        {14,16,16,30,17,17,14},// 6
        {31,1,2,4,8,8,8},      // 7
        {14,17,17,14,17,17,14},// 8
        {14,17,17,15,1,1,14},  // 9
        {0,4,4,0,4,4,0},      // :
        {0,0,0,31,0,0,0},     // -
        {0,0,0,0,0,0,0},      // space
    };
    if (c >= 'A' && c <= 'Z') return font[c - 'A'];
    if (c >= '0' && c <= '9') return font[26 + c - '0'];
    return font[c == ':' ? 36 : c == '-' ? 37 : 38];
}
void Rect(int x0, int y0, int x1, int y1, RGB c) {
    for (int y = std::max(0, y0); y < std::min(H, y1); ++y)
        for (int x = std::max(0, x0); x < std::min(W, x1); ++x) {
            auto i = size_t((y * W + x) * 4);
            pixels[i] = c.r; pixels[i+1] = c.g; pixels[i+2] = c.b; pixels[i+3] = 255;
        }
}
void RoundRect(Box b, int radius, RGB c) {
    for (int y = std::max(0, b.y0); y < std::min(H, b.y1); ++y)
        for (int x = std::max(0, b.x0); x < std::min(W, b.x1); ++x) {
            const int dx = x < b.x0 + radius ? b.x0 + radius - x - 1 :
                           x >= b.x1 - radius ? x - (b.x1 - radius) : 0;
            const int dy = y < b.y0 + radius ? b.y0 + radius - y - 1 :
                           y >= b.y1 - radius ? y - (b.y1 - radius) : 0;
            if (dx * dx + dy * dy > radius * radius) continue;
            const auto i = size_t((y * W + x) * 4);
            pixels[i] = c.r; pixels[i+1] = c.g; pixels[i+2] = c.b; pixels[i+3] = 255;
        }
}
void Circle(int cx, int cy, int radius, RGB c) {
    for (int y = std::max(0, cy-radius); y < std::min(H, cy+radius+1); ++y)
        for (int x = std::max(0, cx-radius); x < std::min(W, cx+radius+1); ++x)
            if ((x-cx)*(x-cx) + (y-cy)*(y-cy) <= radius*radius) {
                const auto i = size_t((y * W + x) * 4);
                pixels[i] = c.r; pixels[i+1] = c.g; pixels[i+2] = c.b; pixels[i+3] = 255;
            }
}
void TextAt(int x0, int y, const std::string &s, int size, RGB c) {
    if (font.Draw(x0, y, s, size, [&](int x, int y, int alpha) {
        if (x < 0 || x >= W || y < 0 || y >= H) return;
        const auto at = size_t((y * W + x) * 4);
        pixels[at] = uint8_t((pixels[at] * (255 - alpha) + c.r * alpha) / 255);
        pixels[at + 1] = uint8_t((pixels[at + 1] * (255 - alpha) + c.g * alpha) / 255);
        pixels[at + 2] = uint8_t((pixels[at + 2] * (255 - alpha) + c.b * alpha) / 255);
    })) return;
    for (size_t k = 0; k < s.size(); ++k) {
        const uint8_t *p = Glyph(s[k]);
        for (int r = 0; r < 7; ++r)
            for (int col = 0; col < 5; ++col)
                if (p[r] & (16 >> col))
                    Rect(x0 + int(k)*6*size + col*size, y+r*size,
                         x0 + int(k)*6*size + (col+1)*size, y+(r+1)*size, c);
    }
}
void Toggle(int x, int y, bool on) {
    RoundRect({x, y, x+136, y+64}, 32, on ? RGB{113,215,197} : RGB{71,86,93});
    Circle(x + (on ? 104 : 32), y+32, 26, {11,32,30});
}

std::filesystem::path AppRoot() {
    // $app/dashboard/build/framehands-dashboard -> $app
    return std::filesystem::read_symlink("/proc/self/exe").parent_path().parent_path().parent_path();
}
std::filesystem::path Manifest() { return AppRoot() / "dashboard/framehands.vrmanifest"; }
std::filesystem::path Cli() { return AppRoot() / "framehands"; }
std::filesystem::path Updater() { return AppRoot() / "scripts/framehands-updater.py"; }

void LoadHandModels() {
    std::ifstream entries(AppRoot() / "config/hand-models.tsv");
    for (std::string line; std::getline(entries, line) && handModels.size() < 16;) {
        const auto split = line.find('\t');
        if (split != std::string::npos) handModels.push_back({line.substr(0, split), line.substr(split + 1)});
    }
    const auto bytes = handModels.size() * kModelPreviewW * kModelPreviewH * 3;
    modelPreviews.resize(bytes);
    std::ifstream previews(AppRoot() / "dashboard/assets/hand-model-previews.rgb", std::ios::binary);
    if (!previews.read(reinterpret_cast<char *>(modelPreviews.data()), std::streamsize(bytes)))
        modelPreviews.clear();
}

std::string HandModel() {
    const auto name = ft_conf::Setting("HANDS_VIEW_MODEL", "asset");
    const auto model = std::find_if(handModels.begin(), handModels.end(), [&](const auto &m) { return m.id == name; });
    return model != handModels.end() ? name : "asset";
}

Box HandModelBox(size_t i) {
    const int x = 56 + int(i % 4) * 296, y = 176 + int(i / 4) * 342;
    return {x, y, x + 280, y + 320};
}

void PaintHandModels(bool busy, bool failed) {
    const RGB ink{241,245,245}, teal{113,215,197}, muted{171,185,189};
    TextAt(56, 49, "Hand models", 46, ink);
    TextAt(56, 113, busy ? "Applying hand model..." : failed ? "Could not save the hand model. Try again." :
                                                          "Select a model to use it.", 25, muted);
    RoundRect(kClose, 20, {39,49,55});
    TextAt(1172, 65, "x", 48, ink);
    for (size_t i = 0; i < handModels.size(); ++i) {
        const auto &model = handModels[i];
        const auto box = HandModelBox(i);
        const bool selected = model.id == handModel;
        RoundRect(box, 18, selected ? teal : RGB{51,64,71});
        RoundRect({box.x0+2, box.y0+2, box.x1-2, box.y1-2}, 16, {28,39,46});
        if (!modelPreviews.empty()) {
            constexpr int w = 256, h = 240;
            const auto start = i * kModelPreviewW * kModelPreviewH * 3;
            for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
                const auto src = start + (y * kModelPreviewH / h * kModelPreviewW + x * kModelPreviewW / w) * 3;
                const auto dst = ((box.y0 + 11 + y) * W + box.x0 + 12 + x) * 4;
                std::copy_n(modelPreviews.data() + src, 3, pixels.data() + dst);
            }
        }
        if (selected) Circle(box.x1 - 26, box.y0 + 27, 7, teal);
        TextAt(box.x0 + 16, box.y0 + 269, model.label, 26, selected ? teal : ink);
    }
}
std::filesystem::path UpdateStatusFile() {
    return hand_calibration::Runtime() / "update-status";
}
void ReadUpdateStatus() {
    std::ifstream in(UpdateStatusFile());
    std::string line;
    if (std::getline(in, line) && !line.empty()) updateStatus = line;
}

pid_t CheckForNewRelease(const std::string &channel, int &output) {
    const std::string updater = Updater().string();
    int result[2];
    if (pipe2(result, O_CLOEXEC) != 0) return -1;
    const pid_t child = fork();
    if (child == 0) {
        close(result[0]);
        if (result[1] == STDOUT_FILENO) {
            if (fcntl(STDOUT_FILENO, F_SETFD, 0) < 0) _exit(127);
        } else {
            if (dup2(result[1], STDOUT_FILENO) < 0) _exit(127);
            close(result[1]);
        }
        execlp("python3", "python3", updater.c_str(), "notify", channel.c_str(), (char *)nullptr);
        _exit(127);
    }
    close(result[1]);
    if (child > 0) output = result[0];
    else close(result[0]);
    return child;
}

bool Enabled() {
    const char *home = std::getenv("HOME");
    if (!home) return false;
    std::ifstream in(std::filesystem::path(home) / ".config/framehands/config");
    std::string line;
    bool track = true, autostart = true;
    while (std::getline(in, line)) {
        if (line == "TRACKING=0") track = false;
        if (line == "TRACKING=1") track = true;
        if (line == "AUTO_START=0") autostart = false;
        if (line == "AUTO_START=1") autostart = true;
    }
    return track && autostart;
}
bool VisualsEnabled() {
    const char *home = std::getenv("HOME");
    if (!home) return true;
    std::ifstream f(std::filesystem::path(home) / ".config/framehands/config");
    std::string line; bool enabled = true;
    while (std::getline(f, line))
        if (line == "RENDER=1") enabled = true;
        else if (line == "RENDER=0") enabled = false;
    return enabled;
}
bool GamePauseEnabled() {
    const char *home = std::getenv("HOME");
    if (!home) return false;
    std::ifstream f(std::filesystem::path(home) / ".config/framehands/config");
    std::string line; bool enabled = false;
    while (std::getline(f, line))
        if (line == "PAUSE_IN_GAMES=1") enabled = true;
        else if (line == "PAUSE_IN_GAMES=0") enabled = false;
    return enabled;
}
bool GamePaused() {
    const char *runtime = std::getenv("XDG_RUNTIME_DIR");
    return runtime && std::filesystem::exists(std::filesystem::path(runtime) / "framehands/game-paused");
}
int Smoothness() {
    const char *home = std::getenv("HOME");
    if (!home) return 50;
    std::ifstream f(std::filesystem::path(home) / ".config/framehands/config");
    std::string line; int level = 50;
    while (std::getline(f, line)) if (line.rfind("HANDS_SMOOTHNESS=", 0) == 0) {
        try { level = std::stoi(line.substr(17)); } catch (...) {}
    }
    return std::clamp(level, 0, 100);
}
std::string HandColour() {
    const char *home = std::getenv("HOME");
    if (!home) return "white";
    std::ifstream f(std::filesystem::path(home) / ".config/framehands/config");
    std::string line, colour = "white";
    while (std::getline(f, line)) if (line.rfind("HANDS_VIEW_COLOUR=", 0) == 0)
        colour = line.substr(18);
    for (const char *name : kColourNames) if (colour == name) return colour;
    return "white";
}
std::string UpdateChannel() {
    const char *home = std::getenv("HOME");
    if (!home) return "stable";
    std::ifstream f(std::filesystem::path(home) / ".config/framehands/config");
    std::string line, channel = "stable";
    while (std::getline(f, line)) {
        if (line == "UPDATE_CHANNEL=dev") channel = "dev";
        else if (line == "UPDATE_CHANNEL=stable") channel = "stable";
    }
    return channel;
}

struct CalibrationPanel {
    bool open = false;
    uint64_t token = 0, rightRequestedAt = 0;
    std::string state = "ready";
    int progress = 0;
    std::filesystem::path request = hand_calibration::Runtime() / "hand-calibration-request";
    std::filesystem::path status = hand_calibration::Runtime() / "hand-calibration-status";

    bool HasProfile() const {
        std::error_code error;
        return std::filesystem::exists(hand_calibration::Profile(), error);
    }

    void End() {
        if (token) unlink(request.c_str());
        token = 0;
    }

    void Start(const char *command) {
        progress = 0;
        const auto now = hand_calibration::Now();
        if (hand_calibration::Write(request, std::to_string(now) + " " + command + " " + std::to_string(getpid()) + "\n")) {
            token = now;
            state = "waiting";
        } else state = "error";
    }

    void ContinueRight() {
        if (hand_calibration::Write(request, std::to_string(token) + " right " + std::to_string(getpid()) + "\n")) {
            rightRequestedAt = hand_calibration::Now();
            state = "continuing";
        } else {
            End();
            state = "error";
        }
    }

    bool Refresh() {
        if (!token) return false;
        std::ifstream in(status);
        uint64_t id = 0;
        std::string next;
        int percent = 0;
        if (!(in >> id >> next >> percent) || id != token) next.clear();
        const uint64_t now = hand_calibration::Now(), elapsed = now - token;
        if (next.empty() && state == "waiting" && elapsed >= 8'000'000'000) next = "unavailable";
        if ((next.empty() || hand_calibration::ActiveStage(next)) &&
            elapsed >= hand_calibration::kTimeoutNs) next = "timeout";
        if (state == "continuing" && (next.empty() || next == "switch")) {
            if (now - rightRequestedAt < 8'000'000'000) return false;
            next = "unavailable";
        }
        if (next.empty() || (next == state && percent == progress)) return false;
        state = next;
        progress = std::clamp(percent, 0, 100);
        if (!hand_calibration::ActiveStage(state)) End();
        return true;
    }
} calibration;

bool gesturesOpen = false, twoFistMenu = false, quickOptionsOpen = false;
unsigned quickItems = 0;
bool gazeDropdown = false;
GazeSource gazeSource = GazeSource::Eyes;
AdvancedOptions advanced;
std::optional<int> advancedRate;

enum class TutorialStep { Off, Welcome, Tracking, Calibration, Options, Smoothness, Colour, Models, QuickMenu, Done };
TutorialStep tutorial = TutorialStep::Off;
size_t advancedScroll = 0;
bool advancedScrollDrag = false;
constexpr size_t kAdvancedVisibleRows = 10;
constexpr Box kAdvancedScrollTrack{1232, 253, 1244, 1395};

size_t AdvancedMaxScroll(size_t rows) {
    return rows > kAdvancedVisibleRows ? rows - kAdvancedVisibleRows : 0;
}

void ClampAdvancedScroll(size_t rows) {
    advancedScroll = std::min(advancedScroll, AdvancedMaxScroll(rows));
}

std::filesystem::path TutorialMarker() {
    const auto configDir = hand_calibration::Profile().parent_path();
    return configDir.empty() ? configDir : configDir / "tutorial-complete";
}

void FinishTutorial() {
    if (!hand_calibration::Write(TutorialMarker(), "1\n"))
        std::cerr << "framehands-dashboard: could not save tutorial completion\n";
    tutorial = TutorialStep::Off;
}

Box AdvancedTabBox(size_t tab) {
    const int x = 56 + int(tab) * 235;
    return {x, 171, x + 228, 233};
}

Box AdvancedValueBox(size_t row) {
    const int y = 253 + int(row) * 110;
    return {677, y + 22, 1192, y + 82};
}

std::optional<Box> ReplayTutorialBox(size_t rows) {
    if (advanced.tab < advanced.tabs.size() && advanced.tabs[advanced.tab] == "Other")
        return AdvancedValueBox(rows);
    return std::nullopt;
}

constexpr int kRateStart = 703, kRateEnd = 1037;
int RateAt(float x) {
    const float t = std::clamp((x - kRateStart) / (kRateEnd - kRateStart), 0.0f, 1.0f);
    return framehands::kMinTrackingHz + int(std::lround(t * (framehands::kMaxTrackingHz - framehands::kMinTrackingHz)));
}

void PaintAdvanced() {
    const RGB ink{241,245,245}, muted{171,185,189}, teal{113,215,197}, button{39,49,55};
    TextAt(56, 49, "Advanced Options", 46, ink);
    TextAt(56, 113, "Changes preview as you edit. Some tracking settings briefly reload the tracker.", 25, muted);
    RoundRect(kClose, 20, button);
    TextAt(1172, 65, "x", 48, ink);
    for (size_t i = 0; i < advanced.tabs.size(); ++i) {
        const Box box = AdvancedTabBox(i);
        RoundRect(box, 16, i == advanced.tab ? RGB{49,78,74} : button);
        TextAt(box.x0 + 21, box.y0 + 16, advanced.tabs[i], 27, i == advanced.tab ? teal : ink);
    }
    const auto rows = advanced.Rows();
    ClampAdvancedScroll(rows.size());
    for (size_t i = advancedScroll; i < std::min(rows.size(), advancedScroll + kAdvancedVisibleRows); ++i) {
        const auto &option = *rows[i];
        const auto box = AdvancedValueBox(i - advancedScroll);
        const auto choices = option.Choices();
        RoundRect({56, box.y0 - 19, 1224, box.y1 + 21}, 18, {26,34,39});
        TextAt(84, box.y0 + 13, option.label, 27, ink);
        RoundRect(box, 14, button);
        std::string value = advanced.Value(option);
        if (option.key == framehands::kTrackingRateKey) {
            const int hz = advancedRate.value_or(framehands::TrackingHz(value));
            TextAt(84, box.y0 + 48, "Mono cameras run at about 30 Hz. Mercury Color can reach 60 Hz.", 20, muted);
            const int x = kRateStart + (kRateEnd - kRateStart) * (hz - framehands::kMinTrackingHz) /
                                      (framehands::kMaxTrackingHz - framehands::kMinTrackingHz);
            const int y = (box.y0 + box.y1) / 2;
            RoundRect({kRateStart, y - 3, kRateEnd, y + 3}, 3, {71,86,93});
            if (x > kRateStart) RoundRect({kRateStart, y - 3, x, y + 3}, 3, teal);
            RoundRect({x - 9, y - 9, x + 9, y + 9}, 9, teal);
            TextAt(1065, box.y0 + 13, std::to_string(hz) + " Hz", 26, teal);
            continue;
        }
        if (option.key == "HANDS_BACKEND") {
            TextAt(84, box.y0 + 48, "UmeTrack is included. Quest 3 uses local model files.", 20, muted);
            if (value == "auto") value = "Automatic";
            if (value == "quest3") value = "Quest 3";
            if (value == "umetrack") value = "UmeTrack";
            if (value == "mediapipe") value = "MediaPipe";
            if (value == "mercury") value = "Mercury";
            if (value == "legacy") value = "Legacy";
        }
        if (option.key == "PERFORMANCE" && !value.empty())
            value[0] = char(std::toupper(static_cast<unsigned char>(value[0])));
        if (option.key == framehands::kAimStyleKey) {
            TextAt(84, box.y0 + 48, "Move your hand or tilt your wrist to aim.", 20, muted);
            value = value == "point" ? "Point with hand" : "Move hand";
        }
        if (option.key == framehands::kInteractionEnabledKey) {
            TextAt(84, box.y0 + 48, "Show tracked hands without responding to gestures.", 20, muted);
            value = value == "0" ? "Disabled" : "Enabled";
        }
        if (option.key == framehands::kTrackedHandsKey) {
            TextAt(84, box.y0 + 48, "Choose which hand overlays and gestures are active.", 20, muted);
            value = value == "left" ? "Left hand" : value == "right" ? "Right hand" : "Both hands";
        }
        if (option.key == framehands::kQuickMenuHandKey) {
            TextAt(84, box.y0 + 48, "Use your other hand to select.", 20, muted);
            value = framehands::QuickMenuAnchorSide(value) == 0 ? "Left hand" : "Right hand";
        }
        if (value.empty()) value = "Default";
        if (choices.size() == 2 && (value == "0" || value == "1")) value = value == "1" ? "On" : "Off";
        if (value.size() > 30) value = value.substr(0, 27) + "...";
        if (choices.empty()) {
            TextAt(box.x0 + 22, box.y0 + 14, value, 26, teal);
            TextAt(box.x1 - 67, box.y0 + 14, "Edit", 24, ink);
        } else {
            Rect(box.x0 + 65, box.y0 + 12, box.x0 + 66, box.y1 - 12, {71,86,93});
            Rect(box.x1 - 65, box.y0 + 12, box.x1 - 64, box.y1 - 12, {71,86,93});
            TextAt(box.x0 + 22, box.y0 + 13, "<", 26, ink);
            TextAt(box.x1 - 42, box.y0 + 13, ">", 26, ink);
            TextAt(box.x0 + 87, box.y0 + 14, value, 26, teal);
        }
    }
    if (rows.size() >= advancedScroll && rows.size() - advancedScroll < kAdvancedVisibleRows)
    if (const auto box = ReplayTutorialBox(rows.size() - advancedScroll)) {
        RoundRect({56, box->y0 - 19, 1224, box->y1 + 21}, 18, {26,34,39});
        TextAt(84, box->y0, "Replay tutorial", 27, ink);
        TextAt(84, box->y0 + 40, "Save any changes you want to keep before replaying.", 21, muted);
        RoundRect(*box, 14, button);
        TextAt(box->x0 + 22, box->y0 + 13, "Replay", 26, teal);
    }
    if (AdvancedMaxScroll(rows.size())) {
        RoundRect(kAdvancedScrollTrack, 6, {47,59,65});
        const int trackHeight = kAdvancedScrollTrack.y1 - kAdvancedScrollTrack.y0;
        const int thumbHeight = std::max(74, int(trackHeight * float(kAdvancedVisibleRows) / float(rows.size())));
        const int travel = trackHeight - thumbHeight;
        const int top = kAdvancedScrollTrack.y0 + int(travel * advancedScroll / AdvancedMaxScroll(rows.size()));
        RoundRect({kAdvancedScrollTrack.x0, top, kAdvancedScrollTrack.x1, top + thumbHeight}, 6, teal);
    }
    const std::string status = !advanced.pending.empty() ? "Applying settings..." :
        advanced.HasQueuedPreview() ? "Preview queued..." :
        !advanced.error.empty() ? advanced.error : advanced.savedMessage;
    TextAt(56, 1547, status.substr(0, 97), 23, advanced.error.empty() ? muted : RGB{244,190,105});
    RoundRect(kAdvancedReset, 16, button);
    RoundRect(kAdvancedCancel, 16, button);
    RoundRect(kAdvancedSave, 16, advanced.Connected() && advanced.pending.empty() ? RGB{49,78,74} : button);
    TextAt(82, kAdvancedReset.y0 + 20, "Reset to Default", 28, ink);
    TextAt(799, kAdvancedCancel.y0 + 20, "Cancel", 28, ink);
    TextAt(1050, kAdvancedSave.y0 + 20, "Save", 28, teal);
}

void PaintGestures(bool failed) {
    const RGB ink{241,245,245}, muted{171,185,189}, teal{113,215,197};
    TextAt(56, 49, "Gestures", 46, ink);
    RoundRect(kClose, 20, {39,49,55});
    TextAt(1172, 65, "x", 48, ink);
    RoundRect(kTwoFistMenu, 24, {26,34,39});
    TextAt(88, 218, "Two-fist quick menu", 32, ink);
    TextAt(88, 272, "Make a fist with both hands and hold for around 1 second.", 25, muted);
    TextAt(88, 307, framehands::ReadQuickMenuAnchorSide() == 0
        ? "The menu follows your left hand. Use your right hand to select."
        : "The menu follows your right hand. Use your left hand to select.", 25, muted);
    TextAt(88, 342, "Open both hands, then repeat the gesture to close the menu.", 25, muted);
    Toggle(1048, 213, twoFistMenu);
    RoundRect(kQuickMenuOptions, 20, {39,49,55});
    TextAt(88, 456, "Quick menu options", 32, ink);
    TextAt(1156, 454, ">", 36, teal);
    if (failed) TextAt(56, 550, "Could not change the gesture setting.", 26, {244,190,105});
}

Box QuickOptionBox(size_t row) {
    const int y = 186 + static_cast<int>(row) * 112;
    return {56, y, 1224, y + 98};
}

void PaintQuickOptions(bool failed) {
    const RGB ink{241,245,245}, muted{171,185,189}, teal{113,215,197};
    TextAt(56, 49, "Quick menu options", 46, ink);
    TextAt(56, 112, "Choose which controls appear in the quick menu.", 26, muted);
    RoundRect(kClose, 20, {39,49,55});
    TextAt(1168, 74, "<", 38, teal);
    for (size_t i = 0; i < std::size(framehands::kQuickOptions); ++i) {
        const auto &option = framehands::kQuickOptions[i];
        const Box box = QuickOptionBox(i);
        RoundRect(box, 18, {26,34,39});
        TextAt(88, box.y0 + 12, option.label, 30, ink);
        TextAt(88, box.y0 + 52, option.description, 23, muted);
        Toggle(1048, box.y0 + 17, quickItems & framehands::QuickBit(option.control));
    }
    if (failed) TextAt(56, 1320, "Could not save the quick menu options.", 26, {244,190,105});
}

void PaintCalibration(bool tracking, bool paused) {
    const RGB ink{241,245,245}, muted{171,185,189}, teal{113,215,197};
    TextAt(56, 49, "Calibrate hands", 46, ink);
    TextAt(56, 113, "Measure each hand from two angles.", 24, muted);
    RoundRect(kClose, 20, {39,49,55});
    TextAt(1172, 65, "x", 48, ink);
    RoundRect(kCalibrationCard, 24, {26,34,39});

    const auto &stage = calibration.state;
    const bool measuring = hand_calibration::Measuring(stage);
    const bool turn = stage == "left_turn" || stage == "right_turn";
    const bool preparing = stage == "left_prepare" || stage == "right_prepare";
    const bool switching = stage == "switch" || stage == "continuing";
    const bool right = stage.rfind("right_", 0) == 0;
    const bool complete = stage == "saved";
    RoundRect({88, 216, 618, 276}, 14, (right || switching || complete) ? RGB{49,78,74} : RGB{39,49,55});
    RoundRect({632, 216, 1192, 276}, 14, right || complete ? RGB{49,78,74} : RGB{39,49,55});
    TextAt(111, 229, right || switching || complete ? "Left hand complete" : "1. Left hand", 25, ink);
    TextAt(655, 229, complete ? "Right hand complete" : "2. Right hand", 25, ink);

    std::string title = "Get ready";
    std::string first = "Use a well-lit space and show one hand at a time.";
    std::string second = "Hold it 30 to 50 cm ahead with all fingers visible.";
    std::string third = "You will show an open palm, then tilt it slightly.";
    if (measuring) {
        title = turn ? "Tilt your palm slightly" : (right ? "Open your right hand" : "Open your left hand");
        first = turn ? "Slowly turn your wrist a little to either side." : "Face your palm toward the headset and hold it steady.";
        second = "Keep your fingers comfortably spread and the other hand lowered.";
        third = turn ? "After progress rises, adjust your hand so every finger is visible." :
                       "Keep your palm close to the centre of your view.";
    } else if (preparing) {
        title = right ? "Get your right hand ready" : "Get your left hand ready";
        first = right ? "Lower your left hand and raise your open right hand." :
                        "Raise your open left hand. Keep your right hand lowered.";
        second = "Face your palm toward the headset.";
        third = "Starting in " + std::to_string(calibration.progress) + "...";
    } else if (switching) {
        title = "Switch hands";
        first = "Left hand measurements are complete. Lower your left hand.";
        second = "Select Continue, then put only your right hand in view.";
        third = "A three-second countdown gives you time to get ready.";
    } else if (stage == "waiting") {
        title = "Waiting for hand tracking";
        first = "Keep the dashboard open.";
        second.clear();
        third.clear();
    } else if (complete) {
        title = "Hand calibration saved";
        first = "Try pointing and pinching with each hand.";
        second = "FrameHands will reuse this fit when tracking starts.";
        third.clear();
    } else if (stage == "reset") {
        title = "Automatic calibration restored";
        first = "FrameHands will learn your hand shape as you use it.";
        second.clear();
        third.clear();
    } else if (stage == "timeout") {
        title = "Calibration timed out";
        first = "Try again with each hand clearly in front of you.";
        second = "Try brighter lighting if your fingers are hard to see.";
        third.clear();
    } else if (stage == "unavailable") {
        title = "The hand tracker did not respond";
        first = "Check that hand tracking is running and try again.";
        second.clear();
        third.clear();
    } else if (stage == "error") {
        title = "Could not finish calibration";
        first = "Try again.";
        second.clear();
        third.clear();
    }
    if ((!tracking || paused) && !calibration.token) {
        first = paused ? "Calibration is unavailable while tracking is paused for a game." :
                         "Turn on hand tracking before starting.";
        second.clear();
        third.clear();
    }

    TextAt(88, 330, title, 43, ink);
    TextAt(88, 430, first, 27, muted);
    TextAt(88, 476, second, 27, muted);
    TextAt(88, 538, third, preparing ? 33 : 25, preparing ? teal : muted);
    if (measuring) {
        RoundRect({88, 643, 1040, 665}, 10, {71,86,93});
        const int fill = 952 * calibration.progress / 100;
        if (fill > 0) RoundRect({88, 643, 88 + fill, 665}, 10, teal);
        TextAt(1080, 631, std::to_string(calibration.progress) + "%", 30, teal);
    }
    if (!complete || tutorial == TutorialStep::Off) {
        RoundRect(kCalibrationStart, 16, (tracking && !paused) || calibration.token ? RGB{44,73,69} : RGB{39,49,55});
        TextAt(120, 843, calibration.token ? "Cancel" : "Start calibration", 29, ink);
    }
    if (calibration.token && stage != "waiting")
        TextAt(88, 741, "Hand input is paused. Use a controller for Continue or Cancel.", 25, muted);
    else if (tracking && !paused && stage == "ready")
        TextAt(88, 741, "Keep a controller nearby for Continue and Cancel.", 25, muted);
    if (switching) {
        RoundRect(kCalibrationReset, 16, {44,73,69});
        TextAt(655, 843, stage == "switch" ? "Continue with right hand" : "Getting ready...", 28, teal);
    } else if (tutorial == TutorialStep::Off && !calibration.token && calibration.HasProfile()) {
        RoundRect(kCalibrationReset, 16, {39,49,55});
        TextAt(655, 843, "Restore automatic calibration", 28, ink);
    }
}

void PaintDashboard(bool enabled, bool visuals, InteractionMode mode, bool gamePause, int smoothness, bool busy, bool failed) {
    const RGB ink{241,245,245}, muted{171,185,189}, teal{113,215,197};
    Rect(0, 0, W, H, {17,21,23});
    if (modelGalleryOpen) {
        PaintHandModels(busy, failed);
        return;
    }
    if (advanced.open) {
        PaintAdvanced();
        return;
    }
    if (calibration.open) {
        PaintCalibration(enabled, GamePaused());
        return;
    }
    if (gesturesOpen) {
        if (quickOptionsOpen) PaintQuickOptions(failed);
        else PaintGestures(failed);
        return;
    }
    TextAt(56, 49, "FrameHands", 46, ink);
    TextAt(56, 113, "Hand tracking for Steam Frame", 24, muted);
    const bool available = updateStatus.rfind("AVAILABLE ", 0) == 0;
    if (available && automaticUpdateStatus) {
        RoundRect({832, 68, 1118, 124}, 16, {39,69,64});
        Circle(858, 96, 5, teal);
        TextAt(876, 80, "Update available", 24, teal);
    }
    RoundRect(kClose, 20, {39,49,55});
    TextAt(1172, 65, "x", 48, ink);

    const bool paused = gamePause && GamePaused();
    RoundRect(kTracking, 24, {59,112,104});
    RoundRect({58,186,1222,374}, 22, {25,45,45});
    TextAt(92, 214, "Hand Tracking", 36, ink);
    Circle(100, 300, 6, paused ? RGB{244,190,105} : teal);
    TextAt(122, 278, paused ? "Paused for VR game" : failed ? "Check logs" :
           busy ? "Applying change" : enabled ? "Tracking active" : "Tracking off",
           26, paused ? RGB{244,190,105} : teal);
    Toggle(1044, 240, enabled);

    TextAt(56, 408, "Interaction", 26, muted);
    RoundRect(kAdvanced, 14, {39,49,55});
    TextAt(410, 407, "Advanced Options", 25, ink);
    RoundRect(kGestures, 14, {39,49,55});
    TextAt(711, 407, "Gestures", 25, ink);
    RoundRect(kCalibration, 14, {39,49,55});
    TextAt(923, 407, "Calibrate hands", 25, ink);
    RoundRect({56,460,1224,778}, 24, {52,65,71});
    RoundRect({58,462,1222,776}, 22, {26,34,39});
    Rect(88, 566, 1192, 567, {52,65,71});
    Rect(88, 672, 1192, 673, {52,65,71});
    TextAt(88, 480, "Hand Visuals", 28, ink);
    TextAt(88, 524, "Show the hand overlay.", 22, muted);
    Toggle(1048, 473, visuals);
    TextAt(88, 576, "Interaction Mode", 28, ink);
    if (mode == InteractionMode::Gaze) {
        RoundRect(kGazeField, 10, {39,49,55});
        TextAt(786, 578, gazeSource == GazeSource::Head ? "Gaze source: Headset centre" :
                                                        "Gaze source: Eye tracking", 23, ink);
        TextAt(1163, 578, gazeDropdown ? "^" : "v", 22, teal);
    }
    for (const auto &option : kInteractionOptions) {
        const bool selected = mode == option.mode;
        RoundRect(option.box, 12, selected ? RGB{49,78,74} : RGB{39,49,55});
        TextAt(option.box.x0 + 20, option.box.y0 + 8, option.label, 24, selected ? teal : ink);
    }
    TextAt(88, 692, "Pause During VR Games", 28, ink);
    TextAt(88, 736, "Pause tracking while a VR game is running.", 22, muted);
    Toggle(1048, 685, gamePause);

    TextAt(56, 810, "Appearance", 26, muted);
    RoundRect({56,862,1224,1194}, 24, {52,65,71});
    RoundRect({58,864,1222,1192}, 22, {26,34,39});
    TextAt(88, 883, "Smoothness", 28, ink);
    TextAt(1115, 880, std::to_string(smoothness), 32, teal);
    RoundRect({88,962,1192,970}, 4, {71,86,93});
    const int knob = kSliderLeft + (kSliderRight-kSliderLeft) * std::clamp(smoothness, 0, 100) / 100;
    if (knob > kSliderLeft) RoundRect({88,962,knob,970}, 4, teal);
    Circle(knob, 966, 24, teal);
    Circle(knob, 966, 20, {241,245,245});
    TextAt(88, 990, "0", 22, muted);
    TextAt(1150, 990, "100", 22, muted);
    Rect(88, 1036, 1192, 1037, {52,65,71});
    TextAt(88, 1055, "Hand Colour", 28, ink);
    std::string colour = handColour;
    if (!colour.empty()) colour[0] = char(std::toupper(static_cast<unsigned char>(colour[0])));
    TextAt(280, 1058, colour, 24, muted);
    if (!handModels.empty()) {
        RoundRect(kHandModels, 12, {39,49,55});
        TextAt(765, 1060, "Hand models", 24, ink);
        const auto picked = std::find_if(handModels.begin(), handModels.end(), [](const auto &m) { return m.id == handModel; });
        if (picked != handModels.end()) TextAt(947, 1063, picked->label, 20, teal);
    }
    for (int i = 0; i < 8; ++i) {
        const int cx = 142 + 140 * i;
        if (handColour == kColourNames[i]) Circle(cx, 1142, 39, teal);
        Circle(cx, 1142, 30, kColourSwatches[i]);
        if (i == 6) { Circle(cx, 1142, 29, {11,17,19}); }
    }

    TextAt(56, 1226, "Updates", 26, muted);
    RoundRect({56,1278,1224,1532}, 24, {52,65,71});
    RoundRect({58,1280,1222,1530}, 22, {26,34,39});
    TextAt(88, 1312, "Release channel", 28, ink);
    RoundRect({776,1302,1192,1374}, 18, {16,23,27});
    RoundRect(updateChannel == "dev" ? kDev : kStable, 14, {49,78,74});
    TextAt(837, 1318, "Stable", 28, updateChannel == "stable" ? ink : muted);
    TextAt(1052, 1318, "Dev", 28, updateChannel == "dev" ? ink : muted);
    Rect(88, 1396, 1192, 1397, {52,65,71});
    const std::string title = failed ? "Update failed" : available ? "Update available" :
        updateStatus == "CHECKING" ? "Checking for updates" :
        updateStatus == "DOWNLOADING" ? "Downloading update" :
        updateStatus == "INSTALLING" ? "Installing update" :
        updateStatus.rfind("ERROR", 0) == 0 ? "Update check failed" :
        updateStatus == "RESTART HEADSET" ? "Restart headset" : "No update available";
    TextAt(88, 1423, title, 28, ink);
    std::string detail = available ? updateStatus.substr(10) :
        updateStatus == "CHECK FOR UPDATES" ? "Check for the latest release." :
        updateStatus == "UP TO DATE" ? "You're on the latest " + updateChannel + " version." :
        updateStatus;
    if (detail.size() > 45) detail.resize(45);
    TextAt(88, 1468, detail, 22, muted);
    RoundRect(kUpdate, 16, {82,120,111});
    RoundRect({846,1427,1190,1499}, 14, {44,73,69});
    TextAt(available ? 954 : 895, 1447, available ? "Download" : "Check for Updates", 26, ink);
    if (mode == InteractionMode::Gaze && gazeDropdown) {
        RoundRect({763, 613, 1197, 729}, 14, {13,24,27});
        RoundRect(kGazeHead, 10, gazeSource == GazeSource::Head ? RGB{49,78,74} : RGB{39,49,55});
        RoundRect(kGazeEyes, 10, gazeSource == GazeSource::Eyes ? RGB{49,78,74} : RGB{39,49,55});
        TextAt(791, 628, "Headset centre", 25, ink);
        TextAt(791, 682, "Eye tracking", 25, ink);
    }
}
struct TutorialCard {
    int y;
    std::optional<Box> focus;
    const char *title, *first, *second;
    const char *action = "Continue";

    Box Primary() const { return {794, y + 209, 1132, y + 273}; }
    Box Skip() const { return {148, y + 209, 396, y + 273}; }
};

std::optional<TutorialCard> TutorialContent(bool enabled, bool busy, bool failed) {
    switch (tutorial) {
        case TutorialStep::Off: return std::nullopt;
        case TutorialStep::Welcome:
            return TutorialCard{616, {}, "Welcome to FrameHands",
                "Set up your hands and get to know the dashboard.",
                "Use a Steam Frame controller for setup and calibration."};
        case TutorialStep::Tracking:
            return TutorialCard{434, kTracking, "Turn on hand tracking",
                failed ? "Tracking could not start. Select the toggle to try again." :
                busy ? "Starting hand tracking..." : enabled ? "Hand tracking is already on." :
                "Select the highlighted toggle to start tracking.",
                "Once tracking starts, you can aim and pinch to select.",
                enabled && !busy && !failed ? "Continue" : nullptr};
        case TutorialStep::Calibration:
            if (!calibration.open)
                return TutorialCard{507, kCalibration, "Calibrate your hands",
                    "Open Calibrate hands to measure the shape of each hand.",
                    "Keep a controller nearby. Hand input pauses during capture.", "Skip calibration"};
            return TutorialCard{986, kCalibrationCard, "Calibrate your hands",
                calibration.state == "saved" ? "Both hands are calibrated and your fit is saved." :
                "Follow the instructions above for your left hand, then your right.",
                calibration.state == "saved" ? "Return to the dashboard to try the controls." :
                "Use a controller to continue when prompted, or to cancel.",
                calibration.state == "saved" ? "Back to dashboard" : "Skip calibration"};
        case TutorialStep::Options:
            return TutorialCard{837, Box{56, 460, 1224, 778}, "Choose how to interact",
                "Aim & Pinch points with your hand. Direct Touch taps supported panels.",
                "In Gaze Assisted, look at what you want to select and pinch."};
        case TutorialStep::Smoothness:
            return TutorialCard{492, Box{56, 862, 1224, 1035}, "Adjust smoothness",
                "Drag the slider right for steadier hand visuals and pointing.",
                "Drag it left for a quicker response to movement."};
        case TutorialStep::Colour:
            return TutorialCard{728, kColour, "Pick a hand colour",
                "Select any swatch to change the colour of your hand overlay.",
                "Hand Visuals controls whether the overlay is visible."};
        case TutorialStep::Models:
            if (modelGalleryOpen) return std::nullopt;
            return TutorialCard{690, handModels.empty() ? std::nullopt : std::optional<Box>(kHandModels),
                "Choose a hand model",
                handModels.empty() ? "The model gallery is unavailable." :
                "Open Hand models to preview the styles. Select one to apply it.",
                "You can change the model and colour whenever you like."};
        case TutorialStep::QuickMenu:
            if (quickOptionsOpen) return std::nullopt;
            if (!gesturesOpen)
                return TutorialCard{510, kGestures, "Keep controls on your hand",
                    "Open Gestures to turn on the two-fist quick menu.",
                    "Choose which hand holds the menu in Advanced Options > Pointer."};
            return TutorialCard{580, Box{56, 190, 1224, 526}, "Try the two-fist quick menu",
                "Hold both fists for a second, then select with your free hand.",
                "Open both hands, then hold both fists again to close the menu."};
        case TutorialStep::Done:
            return TutorialCard{623, {}, "You're ready",
                "Explore Gestures for shortcuts and Advanced Options for finer control.",
                "To see this guide again, open Advanced Options and select Other.", "Done"};
    }
    return std::nullopt;
}

void PaintTutorial(const TutorialCard &card) {
    const RGB ink{241,245,245}, teal{113,215,197}, muted{192,210,213};
    if (tutorial != TutorialStep::Done) {
        auto dim = [](int x0, int y0, int x1, int y1) {
            for (int y = y0; y < y1; ++y) {
                auto pixel = pixels.begin() + (y * W + x0) * 4;
                for (int x = x0; x < x1; ++x, pixel += 4)
                    for (int c = 0; c < 3; ++c) pixel[c] = uint8_t(pixel[c] * 3 / 10);
            }
        };
        if (card.focus) {
            const auto &b = *card.focus;
            dim(0, 0, W, b.y0);
            dim(0, b.y0, b.x0, b.y1);
            dim(b.x1, b.y0, W, b.y1);
            dim(0, b.y1, W, H);
            Rect(b.x0 - 3, b.y0 - 3, b.x1 + 3, b.y0, teal);
            Rect(b.x0 - 3, b.y1, b.x1 + 3, b.y1 + 3, teal);
            Rect(b.x0 - 3, b.y0, b.x0, b.y1, teal);
            Rect(b.x1, b.y0, b.x1 + 3, b.y1, teal);
        } else dim(0, 0, W, H);
    }
    const int y = card.y;
    RoundRect({108, y, 1172, y + 310}, 24, {82,120,111});
    RoundRect({111, y + 3, 1169, y + 307}, 21, {22,34,38});
    const std::string label = tutorial == TutorialStep::Welcome || tutorial == TutorialStep::Done ? "GETTING STARTED" :
        "STEP " + std::to_string(int(tutorial) - int(TutorialStep::Tracking) + 1) +
        " OF " + std::to_string(int(TutorialStep::Done) - int(TutorialStep::Tracking));
    TextAt(148, y + 25, label, 21, teal);
    TextAt(148, y + 61, card.title, 41, ink);
    TextAt(148, y + 122, card.first, 26, muted);
    TextAt(148, y + 163, card.second, 26, muted);
    if (tutorial != TutorialStep::Done) {
        RoundRect(card.Skip(), 14, {39,49,55});
        TextAt(170, y + 226, "Skip tutorial", 24, muted);
    }
    if (card.action) {
        const bool skippingCalibration = tutorial == TutorialStep::Calibration &&
                                         (!calibration.open || calibration.state != "saved");
        RoundRect(card.Primary(), 14, skippingCalibration ? RGB{39,49,55} : RGB{44,73,69});
        TextAt(818, y + 225, card.action, 26, ink);
    }
}

int TouchPage() {
    return (int(tutorial) << 8) | (modelGalleryOpen ? 1 : advanced.open ? 16 + int(advanced.tab) :
        calibration.open ? 2 : quickOptionsOpen ? 3 : gesturesOpen ? 4 : 0);
}

void Paint(bool enabled, bool visuals, InteractionMode mode, bool gamePause, int smoothness, bool busy, bool failed) {
    PaintDashboard(enabled, visuals, mode, gamePause, smoothness, busy, failed);
    if (auto card = TutorialContent(enabled, busy, failed)) PaintTutorial(*card);
    if (touchButton && touchPage == TouchPage()) {
        const auto b = *touchButton;
        for (int y = b.y0 + 3; y < b.y1 - 3; ++y) for (int x = b.x0 + 3; x < b.x1 - 3; ++x) {
            const auto i = size_t((y * W + x) * 4);
            for (int c = 0; c < 3; ++c) pixels[i + c] = uint8_t(pixels[i + c] * 0.85f);
        }
        RoundRect({b.x0 + 12, b.y1 - 6, b.x1 - 12, b.y1 - 3}, 2, {113,215,197});
    }
}

std::optional<Box> TouchButtonAt(float x, float y, bool enabled, bool failed) {
    if (auto card = TutorialContent(enabled, false, failed)) {
        if (card->Primary().Contains(x, y)) return card->Primary();
        if (card->Skip().Contains(x, y)) return card->Skip();
        if (!card->focus || !card->focus->Contains(x, y)) return {};
    }
    if (kClose.Contains(x, y)) return kClose;
    if (modelGalleryOpen) {
        for (size_t i = 0; i < handModels.size(); ++i) if (HandModelBox(i).Contains(x, y)) return HandModelBox(i);
        return {};
    }
    if (gesturesOpen) {
        if (quickOptionsOpen) {
            for (size_t i = 0; i < std::size(framehands::kQuickOptions); ++i)
                if (QuickOptionBox(i).Contains(x, y)) return QuickOptionBox(i);
        } else for (auto box : {kTwoFistMenu, kQuickMenuOptions}) if (box.Contains(x, y)) return box;
        return {};
    }
    if (calibration.open) {
        for (auto box : {kCalibrationStart, kCalibrationReset}) if (box.Contains(x, y)) return box;
        return {};
    }
    if (advanced.open) {
        for (auto box : {kAdvancedReset, kAdvancedCancel, kAdvancedSave}) if (box.Contains(x, y)) return box;
        const auto rows = advanced.Rows();
        ClampAdvancedScroll(rows.size());
        for (size_t i = advancedScroll; i < std::min(rows.size(), advancedScroll + kAdvancedVisibleRows); ++i)
            if (AdvancedValueBox(i - advancedScroll).Contains(x, y)) return AdvancedValueBox(i - advancedScroll);
        if (AdvancedMaxScroll(rows.size()) && kAdvancedScrollTrack.Contains(x, y)) return kAdvancedScrollTrack;
        return {};
    }
    for (auto box : {kTracking, kVisuals, kGamePause, kAdvanced, kCalibration, kGestures, kHandModels, kStable, kDev, kUpdate})
        if (box.Contains(x, y)) return box;
    for (const auto &option : kInteractionOptions) if (option.box.Contains(x, y)) return option.box;
    return {};
}

enum class TutorialClick { Pass, Ignore, Redraw };

TutorialClick HandleTutorialClick(float x, float y, bool enabled, bool sliding, bool &failed) {
    const auto card = TutorialContent(enabled, false, failed);
    if (!card) return TutorialClick::Pass;
    if (sliding) return TutorialClick::Ignore;

    const bool skip = tutorial != TutorialStep::Done && card->Skip().Contains(x, y);
    if (skip || (card->action && card->Primary().Contains(x, y))) {
        calibration.End();
        calibration.open = false;
        gesturesOpen = quickOptionsOpen = false;
        gazeDropdown = false;
        failed = false;
        if (skip || tutorial == TutorialStep::Done) FinishTutorial();
        else tutorial = static_cast<TutorialStep>(int(tutorial) + 1);
        return TutorialClick::Redraw;
    }

    if (!card->focus || !card->focus->Contains(x, y)) return TutorialClick::Ignore;
    if (tutorial == TutorialStep::Tracking && enabled && !failed) return TutorialClick::Ignore;
    if (tutorial == TutorialStep::Calibration && calibration.open && calibration.state == "saved")
        return TutorialClick::Ignore;
    return TutorialClick::Pass;
}

int SmoothnessAt(float x) {
    return std::clamp(int(std::lround((x - kSliderLeft) * 100.0f / (kSliderRight-kSliderLeft))), 0, 100);
}

int RegisterManifest(bool remove) {
    vr::EVRInitError error = vr::VRInitError_None;
    vr::VR_Init(&error, vr::VRApplication_Utility);
    if (error != vr::VRInitError_None) return 1;
    const std::string path = Manifest().string();
    const vr::EVRApplicationError result = remove
        ? vr::VRApplications()->RemoveApplicationManifest(path.c_str())
        : vr::VRApplications()->AddApplicationManifest(path.c_str(), false);
    vr::VR_Shutdown();
    return result == vr::VRApplicationError_None ? 0 : 1;
}
int GameMonitor() {
    vr::EVRInitError error = vr::VRInitError_None;
    vr::VR_Init(&error, vr::VRApplication_Background);
    if (error != vr::VRInitError_None) return 1;
    bool paused = GamePaused();
    int gameTicks = 0, idleTicks = 0;
    std::string lastKey = "<initial>";
    while (true) {
        const uint32_t scenePid = vr::VRApplications()->GetCurrentSceneProcessId();
        char appKey[256] = {};
        const bool identified = scenePid &&
            vr::VRApplications()->GetApplicationKeyByProcessId(scenePid, appKey, sizeof appKey) == vr::VRApplicationError_None;
        const std::string key = identified ? appKey : "";
        if (key != lastKey) {
            std::cerr << "framehands game monitor: scene pid=" << scenePid
                      << " key=" << (key.empty() ? "unidentified" : key) << '\n';
            lastKey = key;
        }
        const bool game = IsGameScene(key);
        gameTicks = game ? std::min(gameTicks + 1, 4) : 0;
        idleTicks = game ? 0 : std::min(idleTicks + 1, 4);
        if ((gameTicks >= 2 && !paused) || (idleTicks >= 4 && paused)) {
            const char *command = game ? "game-pause" : "game-resume";
            const pid_t child = fork();
            if (child == 0) {
                const std::string cli = Cli().string();
                execl(cli.c_str(), cli.c_str(), command, (char *)nullptr);
                _exit(127);
            }
            int status = 0;
            if (child > 0 && waitpid(child, &status, 0) == child &&
                WIFEXITED(status) && WEXITSTATUS(status) == 0) {
                paused = game;
                std::cerr << "framehands game monitor: " << (paused ? "paused" : "resumed") << '\n';
            } else {
                std::cerr << "framehands game monitor: " << command << " failed\n";
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
}
}

int main(int argc, char **argv) {
    if (argc == 2 && !std::strcmp(argv[1], "--monitor-games")) return GameMonitor();
    if (argc == 2 && !std::strcmp(argv[1], "--unregister")) return RegisterManifest(true);
    if (argc == 2 && !std::strcmp(argv[1], "--register")) return RegisterManifest(false);
    LoadFont();
    vr::EVRInitError error = vr::VRInitError_None;
    vr::VR_Init(&error, vr::VRApplication_Overlay);
    if (error != vr::VRInitError_None) {
        std::cerr << "framehands-dashboard: " << vr::VR_GetVRInitErrorAsEnglishDescription(error) << '\n';
        return 1;
    }
    const std::string manifest = Manifest().string();
    const auto registered = vr::VRApplications()->AddApplicationManifest(manifest.c_str(), false);
    if (registered != vr::VRApplicationError_None)
        std::cerr << "framehands-dashboard: registration returned " << int(registered) << '\n';
    vr::VROverlayHandle_t mainOverlay = vr::k_ulOverlayHandleInvalid;
    vr::VROverlayHandle_t thumb = vr::k_ulOverlayHandleInvalid;
    const vr::EVROverlayError created = vr::VROverlay()->CreateDashboardOverlay(
        "framehands.dashboard", "FrameHands", &mainOverlay, &thumb);
    if (created != vr::VROverlayError_None) {
        std::cerr << "framehands-dashboard: CreateDashboardOverlay failed: " << int(created) << '\n';
        vr::VR_Shutdown();
        return 1;
    }
    vr::VROverlay()->SetOverlayWidthInMeters(mainOverlay, 1.8f);
    vr::VROverlay()->SetOverlayInputMethod(mainOverlay, vr::VROverlayInputMethod_Mouse);
    vr::VROverlay()->SetOverlayFlag(mainOverlay, vr::VROverlayFlags_SendVRDiscreteScrollEvents, true);
    vr::VROverlay()->SetOverlayFlag(mainOverlay, vr::VROverlayFlags_SendVRSmoothScrollEvents, true);
    const auto clickStabilization = vr::VROverlay()->SetOverlayFlag(
        mainOverlay, vr::VROverlayFlags_EnableClickStabilization, true);
    if (clickStabilization != vr::VROverlayError_None)
        std::cerr << "framehands-dashboard: click stabilization unavailable: "
                  << int(clickStabilization) << '\n';
    vr::HmdVector2_t mouseScale{}; mouseScale.v[0] = W; mouseScale.v[1] = H;
    vr::VROverlay()->SetOverlayMouseScale(mainOverlay, &mouseScale);
    dashboard_touch::Receiver touchInput;
    // Match the panel's hand mark without an external image dependency.
    std::array<uint8_t, 64*64*4> thumbnail{};
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) {
        const int i = (y*64+x)*4;
        const bool palm = x >= 23 && x < 45 && y >= 33 && y < 51;
        const bool fingers = (x >= 23 && x < 28 && y >= 22 && y < 39) ||
                             (x >= 29 && x < 34 && y >= 15 && y < 39) ||
                             (x >= 35 && x < 40 && y >= 19 && y < 39) ||
                             (x >= 41 && x < 46 && y >= 25 && y < 39);
        const bool thumb = x >= 17 && x < 26 && y >= 36 && y < 46;
        const bool hand = palm || fingers || thumb;
        thumbnail[i] = hand ? 236 : 20;
        thumbnail[i+1] = hand ? 250 : 55;
        thumbnail[i+2] = hand ? 250 : 72;
        thumbnail[i+3] = 255;
    }
    vr::VROverlay()->SetOverlayRaw(thumb, thumbnail.data(), 64, 64, 4);
    bool enabled = Enabled(), visuals = VisualsEnabled();
    InteractionMode mode = ReadInteractionMode();
    gazeSource = ReadGazeSource();
    twoFistMenu = TwoFistMenuEnabled();
    quickItems = framehands::ReadQuickItems();
    bool gamePause = GamePauseEnabled(), pausedState = GamePaused(), busy = false, failed = false;
    int smoothness = Smoothness();
    handColour = HandColour();
    LoadHandModels();
    handModel = HandModel();
    updateChannel = UpdateChannel();
    bool sliding = false, updateChild = false, modelChild = false;
    bool replayAfterCancel = false;
    std::error_code markerError;
    if (!std::filesystem::exists(TutorialMarker(), markerError)) tutorial = TutorialStep::Welcome;
    pid_t child = -1;
    pid_t updateCheck = -1;
    int checkOutput = -1;
    std::string checkChannel;
    auto next = std::chrono::steady_clock::now();
    auto nextSliderDraw = next;
    auto nextUpdateCheck = next;
    ReadUpdateStatus();
    bool waitingForUpdate = updateStatus == "DOWNLOADING" || updateStatus == "INSTALLING";
    auto refreshUpdateChannel = [&](const std::string &channel) {
        if (channel == updateChannel) return;
        updateChannel = channel;
        checkChannel.clear();
        nextUpdateCheck = std::chrono::steady_clock::now();
        automaticUpdateStatus = false;
        if (updateStatus != "RESTART HEADSET") updateStatus = "CHECK FOR UPDATES";
    };
    PanelTexture panelTexture;
    bool redrawPending = true;
    auto redraw = [&] { redrawPending = true; };
    auto present = [&] {
        if (!redrawPending) return;
        Paint(enabled, visuals, mode, gamePause, smoothness, busy, failed);
        redrawPending = !panelTexture.Present(mainOverlay, pixels.data(), W, H);
    };
    present();
    // Opening FrameHands from + selects this panel immediately.
    vr::VROverlay()->ShowDashboard("framehands.dashboard");
    bool running = true;
    bool wasActive = false;
    std::optional<std::chrono::steady_clock::time_point> hiddenSince;
    bool directPressed = false;
    float lastDirectX = 0, lastDirectY = 0;
    auto lastDirectEvent = next;
    auto releaseFeedback = next;
    auto pollTouch = [&](vr::VREvent_t &event) {
        dashboard_touch::Event contact{};
        while (touchInput.Read(contact)) {
            if (!vr::VROverlay()->IsActiveDashboardOverlay(mainOverlay) || mode != InteractionMode::Touch ||
                hand_calibration::InputPaused(hand_calibration::Runtime() / "hand-calibration-request",
                                              hand_calibration::Runtime() / "hand-calibration-status",
                                              hand_calibration::Now())) continue;
            if (contact.phase == dashboard_touch::Phase::Down && directPressed) continue;
            if (contact.phase != dashboard_touch::Phase::Down && !directPressed) continue;
            lastDirectEvent = std::chrono::steady_clock::now();
            lastDirectX = contact.x * W;
            lastDirectY = (1 - contact.y) * H;
            directPressed = contact.phase != dashboard_touch::Phase::Up;
            event = {};
            event.eventType = contact.phase == dashboard_touch::Phase::Down ? vr::VREvent_MouseButtonDown :
                contact.phase == dashboard_touch::Phase::Up ? vr::VREvent_MouseButtonUp : vr::VREvent_MouseMove;
            event.data.mouse = {lastDirectX, lastDirectY, vr::VRMouseButton_Left, 0};
            return true;
        }
        if (directPressed && std::chrono::steady_clock::now() - lastDirectEvent > std::chrono::milliseconds(280)) {
            directPressed = false;
            event = {};
            event.eventType = vr::VREvent_MouseButtonUp;
            event.data.mouse = {lastDirectX, lastDirectY, vr::VRMouseButton_Left, 0};
            return true;
        }
        return false;
    };
    auto keyboardEvent = [&](uint32_t type) {
        if (advanced.editing.empty()) return;
        if (type == vr::VREvent_KeyboardDone) {
            char value[513]{};
            const auto length = vr::VROverlay()->GetKeyboardText(value, sizeof value);
            value[sizeof value - 1] = 0;
            if (length <= sizeof value && !std::strpbrk(value, "\r\n\t"))
                advanced.QueuePreview(advanced.editing, value);
            else
                advanced.error = "Enter a single line of up to 512 characters.";
        }
        advanced.editing.clear();
        redraw();
    };
    while (running) {
        vr::VREvent_t event{};
        bool directEvent = false;
        while (running && ((directEvent = pollTouch(event)) ||
                           vr::VROverlay()->PollNextOverlayEvent(mainOverlay, &event, sizeof event))) {
            if (event.eventType == vr::VREvent_KeyboardDone ||
                event.eventType == vr::VREvent_KeyboardClosed ||
                event.eventType == vr::VREvent_KeyboardClosed_Global) {
                keyboardEvent(event.eventType);
                continue;
            }
            if (event.eventType == vr::VREvent_OverlayClosed ||
                event.eventType == vr::VREvent_Quit) {
                running = false;
                break;
            }
            if (event.eventType == vr::VREvent_OverlayHidden && wasActive) {
                if (!hiddenSince) hiddenSince = std::chrono::steady_clock::now();
                continue;
            }
            if (advanced.open && (event.eventType == vr::VREvent_ScrollDiscrete ||
                                  event.eventType == vr::VREvent_ScrollSmooth)) {
                const auto rows = advanced.Rows();
                ClampAdvancedScroll(rows.size());
                const float delta = event.data.scroll.ydelta;
                if (delta) {
                    const size_t step = std::max<size_t>(1, size_t(std::ceil(std::abs(delta))));
                    if (delta > 0) advancedScroll = advancedScroll > step ? advancedScroll - step : 0;
                    else advancedScroll = std::min(AdvancedMaxScroll(rows.size()), advancedScroll + step);
                    redraw();
                }
                continue;
            }
            if (advancedScrollDrag && event.eventType == vr::VREvent_MouseMove) {
                const auto rows = advanced.Rows();
                const float y = H - event.data.mouse.y;
                const float t = std::clamp((y - kAdvancedScrollTrack.y0) /
                    float(kAdvancedScrollTrack.y1 - kAdvancedScrollTrack.y0), 0.0f, 1.0f);
                advancedScroll = size_t(std::lround(t * AdvancedMaxScroll(rows.size())));
                redraw();
                continue;
            }
            if (advancedScrollDrag && event.eventType == vr::VREvent_MouseButtonUp) {
                advancedScrollDrag = false;
                continue;
            }
            if (advancedRate && event.eventType == vr::VREvent_MouseMove) {
                const int value = RateAt(event.data.mouse.x);
                if (value != *advancedRate && std::chrono::steady_clock::now() >= nextSliderDraw) {
                    advancedRate = value;
                    nextSliderDraw = std::chrono::steady_clock::now() + std::chrono::milliseconds(80);
                    redraw();
                }
            }
            if (advancedRate && event.eventType == vr::VREvent_MouseButtonUp) {
                advanced.QueuePreview(framehands::kTrackingRateKey, std::to_string(RateAt(event.data.mouse.x)));
                advancedRate.reset();
                redraw();
                continue;
            }
            if (event.eventType == vr::VREvent_MouseMove && sliding) {
                const int value = SmoothnessAt(event.data.mouse.x);
                if (value != smoothness) {
                    smoothness = value;
                    if (std::chrono::steady_clock::now() >= nextSliderDraw) {
                        nextSliderDraw = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
                        redraw();
                    }
                }
            }
            if (event.eventType == vr::VREvent_MouseButtonUp && sliding) {
                sliding = false;
                child = fork();
                if (child == 0) {
                    const std::string cli = Cli().string();
                    const std::string level = std::to_string(smoothness);
                    execl(cli.c_str(), cli.c_str(), "smoothness", level.c_str(), (char *)nullptr);
                    _exit(127);
                }
                busy = child > 0; failed = child < 0;
                redraw();
            }
            if (event.eventType == vr::VREvent_MouseButtonDown && !busy) {
                const float x = event.data.mouse.x;
                const float y = H - event.data.mouse.y; // GL mouse coordinates are bottom-left.
                if (directEvent) {
                    touchButton = TouchButtonAt(x, y, enabled, failed);
                    touchPage = TouchPage();
                    if (touchButton) {
                        releaseFeedback = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
                        redraw();
                    }
                }
                const auto tutorialClick = HandleTutorialClick(x, y, enabled, sliding, failed);
                if (tutorialClick == TutorialClick::Redraw) redraw();
                if (tutorialClick != TutorialClick::Pass) continue;
                if (modelGalleryOpen) {
                    if (kClose.Contains(x, y)) modelGalleryOpen = false;
                    else for (size_t i = 0; i < handModels.size(); ++i) {
                        if (!HandModelBox(i).Contains(x, y)) continue;
                        if (handModels[i].id == handModel) modelGalleryOpen = false;
                        else {
                            child = fork();
                            if (child == 0) {
                                const auto cli = Cli().string();
                                execl(cli.c_str(), cli.c_str(), "hand-model", handModels[i].id.c_str(), (char *)nullptr);
                                _exit(127);
                            }
                            modelChild = busy = child > 0;
                            failed = child < 0;
                        }
                        break;
                    }
                    redraw();
                    continue;
                }
                if (advanced.open) {
                    if (advancedRate || !advanced.pending.empty() || !advanced.editing.empty()) continue;
                    const auto rows = advanced.Rows();
                    ClampAdvancedScroll(rows.size());
                    const auto replay = rows.size() >= advancedScroll && rows.size() - advancedScroll < kAdvancedVisibleRows
                        ? ReplayTutorialBox(rows.size() - advancedScroll) : std::nullopt;
                    if (replay && replay->Contains(x, y)) {
                        replayAfterCancel = true;
                        advanced.Cancel();
                    } else if (kClose.Contains(x, y) || kAdvancedCancel.Contains(x, y)) advanced.Cancel();
                    else if (kAdvancedReset.Contains(x, y)) advanced.Reset();
                    else if (kAdvancedSave.Contains(x, y)) advanced.Save();
                    else if (AdvancedMaxScroll(rows.size()) && kAdvancedScrollTrack.Contains(x, y)) {
                        advancedScrollDrag = true;
                        const float t = std::clamp((y - kAdvancedScrollTrack.y0) /
                            float(kAdvancedScrollTrack.y1 - kAdvancedScrollTrack.y0), 0.0f, 1.0f);
                        advancedScroll = size_t(std::lround(t * AdvancedMaxScroll(rows.size())));
                    }
                    else {
                        for (size_t i = 0; i < advanced.tabs.size(); ++i)
                            if (AdvancedTabBox(i).Contains(x, y) && advanced.tab != i) advanced.tab = i, advancedScroll = 0;
                        for (size_t i = advancedScroll; i < std::min(rows.size(), advancedScroll + kAdvancedVisibleRows) && advanced.Connected(); ++i) {
                            const Box box = AdvancedValueBox(i - advancedScroll);
                            if (!box.Contains(x, y)) continue;
                            const auto &option = *rows[i];
                            if (option.key == framehands::kTrackingRateKey) {
                                advancedRate = RateAt(x);
                                break;
                            }
                            const auto value = advanced.Value(option);
                            const auto choices = option.Choices();
                            if (choices.empty()) {
                                const auto shown = vr::VROverlay()->ShowKeyboardForOverlay(
                                    mainOverlay, vr::k_EGamepadTextInputModeNormal, vr::k_EGamepadTextInputLineModeSingleLine,
                                    vr::KeyboardFlag_Modal, option.label.c_str(), 512, value.c_str(), 0);
                                if (shown == vr::VROverlayError_None) advanced.editing = option.key;
                                else advanced.error = "Could not open the keyboard.";
                            } else {
                                const auto current = std::find(choices.begin(), choices.end(), value);
                                const int size = int(choices.size());
                                const int index = current == choices.end() ? 0 : int(current - choices.begin());
                                const int step = x < box.x0 + 65 ? -1 : x >= box.x1 - 65 ? 1 : 0;
                                if (step || size == 2)
                                    advanced.QueuePreview(option.key, choices[(index + size + (step ? step : 1)) % size]);
                            }
                            break;
                        }
                    }
                    redraw();
                    continue;
                }
                if (gesturesOpen || (!calibration.open && kGestures.Contains(x, y))) {
                    if (!gesturesOpen) gesturesOpen = true, failed = false;
                    else if (quickOptionsOpen) {
                        if (kClose.Contains(x, y)) quickOptionsOpen = false, failed = false;
                        else for (size_t i = 0; i < std::size(framehands::kQuickOptions); ++i) {
                            if (!QuickOptionBox(i).Contains(x, y)) continue;
                            const auto &option = framehands::kQuickOptions[i];
                            const auto value = framehands::SerializeQuickItems(quickItems ^ framehands::QuickBit(option.control));
                            child = fork();
                            if (child == 0) {
                                const auto cli = Cli().string();
                                execl(cli.c_str(), cli.c_str(), "quick-menu-items", value.c_str(), (char *)nullptr);
                                _exit(127);
                            }
                            busy = child > 0;
                            failed = child < 0;
                            break;
                        }
                    } else if (kClose.Contains(x, y)) gesturesOpen = false, failed = false;
                    else if (kQuickMenuOptions.Contains(x, y)) quickOptionsOpen = true, failed = false;
                    else if (kTwoFistMenu.Contains(x, y)) {
                        child = fork();
                        if (child == 0) {
                            const std::string cli = Cli().string();
                            execl(cli.c_str(), cli.c_str(), "two-fist-menu", twoFistMenu ? "off" : "on", (char *)nullptr);
                            _exit(127);
                        }
                        busy = child > 0;
                        failed = child < 0;
                    }
                    redraw();
                    continue;
                }
                if (calibration.open || kCalibration.Contains(x, y)) {
                    if (!calibration.open) calibration.open = true, calibration.state = "ready";
                    else if (kClose.Contains(x, y)) calibration.End(), calibration.open = false;
                    else if (kCalibrationStart.Contains(x, y)) {
                        if (calibration.token) calibration.End(), calibration.state = "ready";
                        else if (enabled && !GamePaused()) calibration.Start("capture");
                    } else if (kCalibrationReset.Contains(x, y) && enabled && !GamePaused()) {
                        if (calibration.token && calibration.state == "switch") calibration.ContinueRight();
                        else if (tutorial == TutorialStep::Off && !calibration.token && calibration.HasProfile())
                            calibration.Start("reset");
                    }
                    redraw();
                    continue;
                }
                if (kAdvanced.Contains(x, y) && advanced.StartingAllowed()) {
                    gazeDropdown = false;
                    advancedScroll = 0;
                    advanced.Open(AppRoot(), Cli().string());
                    redraw();
                    continue;
                }
                if (mode == InteractionMode::Gaze && (gazeDropdown || kGazeField.Contains(x, y))) {
                    if (gazeDropdown && (kGazeHead.Contains(x, y) || kGazeEyes.Contains(x, y))) {
                        const bool head = kGazeHead.Contains(x, y);
                        if (head != (gazeSource == GazeSource::Head)) {
                            child = fork();
                            if (child == 0) {
                                const std::string cli = Cli().string();
                                execl(cli.c_str(), cli.c_str(), "gaze-source", head ? "head" : "eyes", (char *)nullptr);
                                _exit(127);
                            }
                            busy = child > 0;
                            failed = child < 0;
                        }
                    }
                    gazeDropdown = !gazeDropdown;
                    redraw();
                    continue;
                }
                if (kClose.Contains(x, y)) {
                    running = false;
                    break;
                }
                if (!handModels.empty() && kHandModels.Contains(x, y)) {
                    modelGalleryOpen = true;
                    failed = false;
                    redraw();
                    continue;
                }
                if (kColour.Contains(x, y)) {
                    const int slot = std::clamp((int(x) - 72) / 140, 0, 7);
                    if (y >= 1102 && y < 1182) {
                        child = fork();
                        if (child == 0) {
                            const std::string cli = Cli().string();
                            execl(cli.c_str(), cli.c_str(), "colour", kColourNames[slot], (char *)nullptr);
                            _exit(127);
                        }
                        busy = child > 0; failed = child < 0;
                        redraw();
                    }
                    continue;
                }
                if (kStable.Contains(x, y) || kDev.Contains(x, y)) {
                    const std::string target = kDev.Contains(x, y) ? "dev" : "stable";
                    if (target != updateChannel) {
                        child = fork();
                        if (child == 0) {
                            const std::string cli = Cli().string();
                            execl(cli.c_str(), cli.c_str(), "update-channel", target.c_str(), (char *)nullptr);
                            _exit(127);
                        }
                        busy = child > 0; failed = child < 0;
                        redraw();
                    }
                    continue;
                }
                if (kUpdate.Contains(x, y)) {
                    checkChannel.clear();
                    automaticUpdateStatus = false;
                    nextUpdateCheck = std::chrono::steady_clock::now() + kUpdateCheckInterval;
                    const bool install = updateStatus.rfind("AVAILABLE ", 0) == 0;
                    const std::string version = install ? updateStatus.substr(10) : "";
                    updateStatus = install ? "DOWNLOADING" : "CHECKING";
                    child = fork();
                    if (child == 0) {
                        const std::string updater = Updater().string();
                        // The installer replaces and stops the dashboard. Its own unit survives that stop.
                        if (install)
                            execlp("systemd-run", "systemd-run", "--user", "--quiet", "--wait", "--collect",
                                   "--unit=framehands-update.service", "python3", updater.c_str(), "install",
                                   version.c_str(), (char *)nullptr);
                        else execlp("python3", "python3", updater.c_str(), "check", (char *)nullptr);
                        _exit(127);
                    }
                    updateChild = child > 0;
                    busy = child > 0; failed = child < 0;
                    redraw();
                    continue;
                }
                // Slider changes are committed on mouse-up, not on every move.
                if (kSlider.Contains(x, y)) {
                    sliding = true;
                    smoothness = SmoothnessAt(x);
                    nextSliderDraw = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
                    redraw();
                    continue;
                }
                if (kVisuals.Contains(x, y)) {
                    const bool toEnable = !visuals;
                    child = fork();
                    if (child == 0) {
                        const std::string cli = Cli().string();
                        execl(cli.c_str(), cli.c_str(), toEnable ? "visuals-on" : "visuals-off", (char *)nullptr);
                        _exit(127);
                    }
                    busy = child > 0; failed = child < 0;
                    redraw();
                    continue;
                }
                const auto interaction = std::find_if(std::begin(kInteractionOptions), std::end(kInteractionOptions),
                    [x, y](const InteractionOption &option) { return option.box.Contains(x, y); });
                if (interaction != std::end(kInteractionOptions)) {
                    child = fork();
                    if (child == 0) {
                        const std::string cli = Cli().string();
                        execl(cli.c_str(), cli.c_str(), "interaction-mode", interaction->value, (char *)nullptr);
                        _exit(127);
                    }
                    busy = child > 0; failed = child < 0;
                    redraw();
                    continue;
                }
                if (kGamePause.Contains(x, y)) {
                    child = fork();
                    if (child == 0) {
                        const std::string cli = Cli().string();
                        execl(cli.c_str(), cli.c_str(), gamePause ? "games-off" : "games-on", (char *)nullptr);
                        _exit(127);
                    }
                    busy = child > 0; failed = child < 0;
                    redraw();
                    continue;
                }
                if (!kTracking.Contains(x, y)) continue;
                const bool toEnable = tutorial == TutorialStep::Tracking || !enabled;
                child = fork();
                if (child == 0) {
                    const std::string cli = Cli().string();
                    execl(cli.c_str(), cli.c_str(), toEnable ? "enable" : "disable", (char *)nullptr);
                    _exit(127);
                }
                busy = child > 0;
                failed = child < 0;
                redraw();
            }
        }
        while (vr::VRSystem()->PollNextEvent(&event, sizeof event)) {
            if (event.eventType == vr::VREvent_KeyboardDone ||
                event.eventType == vr::VREvent_KeyboardClosed ||
                event.eventType == vr::VREvent_KeyboardClosed_Global) keyboardEvent(event.eventType);
            if (event.eventType == vr::VREvent_Quit ||
                event.eventType == vr::VREvent_OverlayClosed) running = false;
        }
        if (vr::VROverlay()->IsActiveDashboardOverlay(mainOverlay)) wasActive = true;
        if (hiddenSince && vr::VROverlay()->IsOverlayVisible(mainOverlay)) hiddenSince.reset();
        if (!running || (hiddenSince && std::chrono::steady_clock::now() - *hiddenSince >=
                         std::chrono::milliseconds(160))) break;
        if (touchButton && std::chrono::steady_clock::now() >= releaseFeedback) {
            touchButton.reset();
            redraw();
        }
        const bool advancedChanged = advanced.Poll();
        if (replayAfterCancel && advanced.pending.empty()) {
            replayAfterCancel = false;
            if (!advanced.open) {
                tutorial = TutorialStep::Welcome;
                enabled = Enabled();
                failed = false;
                redraw();
            }
        }
        if (advancedChanged) redraw();
        if (child > 0) {
            int status = 0;
            const pid_t done = waitpid(child, &status, WNOHANG);
            if (done == child || done < 0) {
                child = -1;
                busy = false;
                failed = done < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0;
                if (updateChild) {
                    ReadUpdateStatus();
                    updateChild = false;
                }
                if (modelChild) {
                    if (!failed) modelGalleryOpen = false;
                    modelChild = false;
                }
                enabled = Enabled();
                if (tutorial == TutorialStep::Tracking && enabled && !failed)
                    tutorial = TutorialStep::Calibration;
                visuals = VisualsEnabled();
                mode = ReadInteractionMode();
                gazeSource = ReadGazeSource();
                if (mode != InteractionMode::Gaze) gazeDropdown = false;
                twoFistMenu = TwoFistMenuEnabled();
                quickItems = framehands::ReadQuickItems();
                gamePause = GamePauseEnabled();
                pausedState = GamePaused();
                smoothness = Smoothness();
                handColour = HandColour();
                handModel = HandModel();
                refreshUpdateChannel(UpdateChannel());
                redraw();
            }
        }
        if (std::chrono::steady_clock::now() >= next && !busy) {
            next = std::chrono::steady_clock::now() + std::chrono::milliseconds(800);
            const bool current = Enabled(), currentVisuals = VisualsEnabled();
            const auto currentMode = ReadInteractionMode();
            const auto currentSource = ReadGazeSource();
            const bool currentTwoFistMenu = TwoFistMenuEnabled();
            const auto currentQuickItems = framehands::ReadQuickItems();
            const bool currentGamePause = GamePauseEnabled(), currentPaused = GamePaused();
            const int currentSmooth = Smoothness();
            const std::string currentColour = HandColour();
            const std::string currentModel = HandModel();
            const std::string currentChannel = UpdateChannel();
            const bool calibrationChanged = calibration.open && calibration.Refresh();
            if (!sliding && (calibrationChanged || current != enabled || currentVisuals != visuals || currentMode != mode ||
                             currentSource != gazeSource ||
                             currentTwoFistMenu != twoFistMenu || currentQuickItems != quickItems ||
                             currentGamePause != gamePause || currentPaused != pausedState || currentSmooth != smoothness ||
                             currentColour != handColour || currentModel != handModel || currentChannel != updateChannel)) {
                enabled = current; visuals = currentVisuals; mode = currentMode;
                gazeSource = currentSource;
                quickItems = currentQuickItems;
                if (mode != InteractionMode::Gaze) gazeDropdown = false;
                twoFistMenu = currentTwoFistMenu;
                gamePause = currentGamePause; pausedState = currentPaused; smoothness = currentSmooth;
                handColour = currentColour;
                handModel = currentModel;
                refreshUpdateChannel(currentChannel);
                redraw();
            }
        }
        if (updateCheck > 0) {
            int status = 0;
            const pid_t done = waitpid(updateCheck, &status, WNOHANG);
            if (done > 0 || (done < 0 && errno != EINTR)) {
                if (done > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0 &&
                    checkChannel == updateChannel && checkChannel == UpdateChannel()) {
                    char buffer[128];
                    const ssize_t count = read(checkOutput, buffer, sizeof buffer);
                    if (count > 0 && buffer[count - 1] == '\n') {
                        const std::string result(buffer, count - 1);
                        if (result.rfind("AVAILABLE ", 0) == 0 ||
                            (result == "UP TO DATE" &&
                             (automaticUpdateStatus || updateStatus == "CHECK FOR UPDATES"))) {
                            updateStatus = result;
                            automaticUpdateStatus = true;
                            redraw();
                        }
                    }
                }
                close(checkOutput);
                updateCheck = -1;
            }
        }
        if (wasActive && waitingForUpdate) {
            const auto previous = updateStatus;
            ReadUpdateStatus();
            waitingForUpdate = updateStatus == "DOWNLOADING" || updateStatus == "INSTALLING";
            if (previous != updateStatus) redraw();
        }
        if (wasActive && updateCheck < 0 && !busy && !waitingForUpdate && updateStatus != "RESTART HEADSET" &&
            std::chrono::steady_clock::now() >= nextUpdateCheck) {
            checkChannel = updateChannel;
            updateCheck = CheckForNewRelease(checkChannel, checkOutput);
            nextUpdateCheck = std::chrono::steady_clock::now() + kUpdateCheckInterval;
        }
        present();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    if (updateCheck > 0) {
        kill(updateCheck, SIGTERM);
        close(checkOutput);
    }
    calibration.End();
    vr::VROverlay()->DestroyOverlay(mainOverlay);
    vr::VROverlay()->DestroyOverlay(thumb);
    panelTexture.Reset();
    vr::VR_Shutdown();
    return 0;
}
