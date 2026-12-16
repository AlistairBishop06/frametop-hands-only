#include "quick_menu.h"
#include "touch_contact.h"
#include "touch_feedback.h"
#include "../../config/interaction_mode.h"
#include "../../config/quick_menu.h"
#include "../../renderer/panel_texture.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "../../dashboard/overlay_font.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <spawn.h>
#include <sys/wait.h>

extern char **environ;

namespace pointer_pose {
namespace {
using framehands::QuickControl;
constexpr int kWidth = 720, kHeader = 96, kRowHeight = 72, kFooter = 76, kPageSize = 5;
constexpr double kWidthMetres = 0.31;
constexpr int kBack = 10, kPrevious = 11, kNext = 12;
constexpr char kDashboardKey[] = "framehands.dashboard";

struct Row {
    std::string label, value;
    std::optional<QuickControl> control;
    const char *command = nullptr;
    bool selected = false;
};

struct RGB { uint8_t r, g, b; };
constexpr RGB kInk{244, 249, 248}, kMuted{173, 195, 195}, kTeal{119, 225, 201};

vr::HmdMatrix34_t Transform(const QuickMenuPlane &p) {
    return {{{float(p.right.x), float(p.up.x), float(p.normal.x), float(p.center.x)},
             {float(p.right.y), float(p.up.y), float(p.normal.y), float(p.center.y)},
             {float(p.right.z), float(p.up.z), float(p.normal.z), float(p.center.z)}}};
}
}  // namespace

struct QuickMenu::Panel {
    std::string cli, title, status;
    OverlayFont font;
    bool loaded = false, open = false, shown = false, dirty = true, returnToMain = false;
    int64_t lastAnchor = 0;
    int64_t nextDraw = 0;
    V filteredPalm{};
    vr::VROverlayHandle_t overlay = vr::k_ulOverlayHandleInvalid;
    unsigned items = 0;
    QuickMenuClick click;
    QuickMenuHover hoverFilter;
    PanelTexture texture;
    FingertipContact touch;
    TouchFeedback feedback{"framehands.quick-touch"};
    std::optional<TouchPoint> ripple;
    int64_t rippleAt = 0;
    std::optional<QuickControl> section;
    std::vector<Row> models, rows;
    std::vector<uint32_t> pixels;
    int page = 0, mainPage = 0, hover = -1, anchorSide = 1;
    pid_t child = 0;

    void ReadAssets() {
        std::error_code error;
        const auto exe = std::filesystem::read_symlink("/proc/self/exe", error);
        if (error) return;
        const auto root = exe.parent_path().parent_path().parent_path();
        cli = (root / "framehands").string();
        loaded = font.Load(root / "dashboard/assets/InterVariable.ttf");
        std::ifstream stream(root / "config/hand-models.tsv");
        models.clear();
        for (std::string line; std::getline(stream, line);) {
            const auto tab = line.find('\t');
            if (tab != std::string::npos) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                models.push_back({line.substr(tab + 1), line.substr(0, tab), {}, "hand-model"});
            }
        }
    }

    int First() const { return page * kPageSize; }
    int Count() const { return std::min(kPageSize, static_cast<int>(rows.size()) - First()); }
    int FooterY() const { return kHeader + std::max(1, Count()) * kRowHeight; }
    int Height() const { return FooterY() + kFooter; }

    void BuildRows() {
        using ft_conf::Setting;
        const auto mode = framehands::ReadInteractionMode();
        const bool render = Setting("RENDER", "1") != "0";
        const bool pause = Setting("PAUSE_IN_GAMES", "0") == "1";
        const auto smooth = std::clamp(std::atoi(Setting("HANDS_SMOOTHNESS", "50").c_str()), 0, 100);
        const auto colour = Setting("HANDS_VIEW_COLOUR", "white");
        const auto model = Setting("HANDS_VIEW_MODEL", "asset");
        const auto gaze = framehands::ReadGazeSource();
        rows.clear();
        title = "Quick menu";
        if (!section) {
            const auto modelRow = std::find_if(models.begin(), models.end(), [&](const Row &row) {
                return row.value == model;
            });
            const std::string values[] = {"", render ? "On" : "Off",
                mode == framehands::InteractionMode::Gaze ? "Gaze Assisted" :
                mode == framehands::InteractionMode::Touch ? "Direct Touch" : "Aim & Pinch",
                "", std::to_string(smooth) + "%", colour, modelRow == models.end() ? "" : modelRow->label,
                gaze == framehands::GazeSource::Eyes ? "Eyes" : "Headset", pause ? "On" : "Off", ""};
            for (const auto &option : framehands::kQuickOptions)
                if (items & framehands::QuickBit(option.control))
                    rows.push_back({option.label, values[static_cast<unsigned>(option.control)], option.control});
        } else {
            const auto &option = framehands::kQuickOptions[static_cast<unsigned>(*section)];
            title = option.label;
            switch (*section) {
                case QuickControl::Tracking:
                    rows = {{"Confirm turn off", "", {}, "disable"}};
                    break;
                case QuickControl::Interaction:
                    rows = {{"Aim & Pinch", "aim", {}, "interaction-mode", mode == framehands::InteractionMode::Aim},
                            {"Direct Touch", "touch", {}, "interaction-mode", mode == framehands::InteractionMode::Touch},
                            {"Gaze Assisted", "gaze", {}, "interaction-mode", mode == framehands::InteractionMode::Gaze}};
                    break;
                case QuickControl::Smoothness:
                    title += "  " + std::to_string(smooth) + "%";
                    rows = {{"Decrease by 5", std::to_string(std::max(0, smooth - 5)), {}, "smoothness", smooth == 0},
                            {"Increase by 5", std::to_string(std::min(100, smooth + 5)), {}, "smoothness", smooth == 100}};
                    break;
                case QuickControl::Colour:
                    for (const auto *name : {"Red", "Orange", "Yellow", "Green", "Blue", "Purple", "Black", "White"}) {
                        std::string id = name;
                        id[0] = char(id[0] - 'A' + 'a');
                        rows.push_back({name, id, {}, "colour", colour == id});
                    }
                    break;
                case QuickControl::Model:
                    rows = models;
                    for (auto &row : rows) row.selected = row.value == model;
                    break;
                case QuickControl::GazeSource:
                    rows = {{"Eye tracking", "eyes", {}, "gaze-source", gaze == framehands::GazeSource::Eyes},
                            {"Headset centre", "head", {}, "gaze-source", gaze == framehands::GazeSource::Head}};
                    break;
                default: break;
            }
        }
        page = std::clamp(page, 0, std::max(0, static_cast<int>(rows.size()) - 1) / kPageSize);
        hover = -1;
        hoverFilter = {};
        dirty = true;
    }

    void MainPage() {
        section.reset();
        page = mainPage;
        BuildRows();
    }

    void Hide() {
        if (shown) vr::VROverlay()->HideOverlay(overlay);
        shown = false;
        hover = -1;
        hoverFilter = {};
        click = {};
        touch = {};
        ripple.reset();
        feedback.Hide();
        dirty = true;
    }

    void Rect(int x, int y, int w, int h, RGB c) {
        const uint32_t rgba = 0xff000000u | (uint32_t(c.b) << 16) | (uint32_t(c.g) << 8) | c.r;
        for (int row = y; row < y + h; ++row)
            std::fill_n(pixels.begin() + row * kWidth + x, w, rgba);
    }

    void Text(int x, int y, std::string_view text, int size, RGB c) {
        font.Draw(x, y, text, size, [&](int px, int py, int alpha) {
            if (px < 0 || px >= kWidth || py < 0 || py >= Height()) return;
            auto &p = pixels[py * kWidth + px];
            const auto blend = [alpha](uint32_t old, uint8_t fresh) {
                return ((old & 255u) * (255 - alpha) + fresh * alpha) / 255;
            };
            p = 0xff000000u | (blend(p >> 16, c.b) << 16) | (blend(p >> 8, c.g) << 8) | blend(p, c.r);
        });
    }

    bool Draw() {
        pixels.resize(size_t(kWidth * Height()));
        Rect(0, 0, kWidth, Height(), {16, 22, 26});
        Rect(0, 0, kWidth, 4, kTeal);
        Text(24, 20, title, 42, kInk);
        const std::string tip = child ? "Applying setting..." : !status.empty() ? status :
            section == QuickControl::Tracking ? "Turn tracking back on from the FrameHands dashboard." :
            anchorSide == 1 ? "Use your left hand to select" : "Use your right hand to select";
        Text(24, 65, tip, 25, status.empty() ? kMuted : RGB{245, 186, 105});
        if (rows.empty()) Text(24, kHeader + 18, "Choose controls in Gestures > Quick menu options.", 27, kMuted);
        for (int i = 0; i < Count(); ++i) {
            const auto &row = rows[First() + i];
            const int y = kHeader + i * kRowHeight;
            Rect(16, y, kWidth - 32, kRowHeight - 6, hover == i ? RGB{42, 78, 75} : RGB{29, 41, 47});
            Text(32, y + 13, row.label, 35, row.selected ? kTeal : kInk);
            if (row.control) Text(462, y + 19, row.value, 26, kTeal);
            else if (row.selected && section != QuickControl::Smoothness) Text(560, y + 19, "Selected", 26, kTeal);
        }
        const auto button = [&](int x, int index, const char *caption) {
            Rect(x, FooterY() + 8, 196, 52, hover == index ? RGB{42, 78, 75} : RGB{29, 41, 47});
            Text(x + 16, FooterY() + 17, caption, 28, kInk);
        };
        if (section) button(16, kBack, "Back");
        if (page > 0) button(260, kPrevious, "Previous");
        if (First() + Count() < int(rows.size())) button(508, kNext, "Next");
        if (!section && page == 0 && int(rows.size()) <= kPageSize)
            Text(24, FooterY() + 19, "Hold both fists again to close", 26, kMuted);
        dirty = !texture.Present(overlay, pixels.data(), kWidth, Height());
        return !dirty;
    }

    int Hit(V uv) const {
        if (!QuickMenuPlane::Inside(uv)) return -1;
        const int x = int(uv.x * kWidth), y = int(uv.y * Height());
        if (x >= 16 && x < kWidth - 16 && y >= kHeader && y < kHeader + Count() * kRowHeight) {
            const int row = (y - kHeader) / kRowHeight;
            if ((y - kHeader) % kRowHeight < kRowHeight - 6) return row;
        }
        if (y < FooterY() + 8 || y >= FooterY() + 60) return -1;
        if (section && x >= 16 && x < 212) return kBack;
        if (page > 0 && x >= 260 && x < 456) return kPrevious;
        if (First() + Count() < int(rows.size()) && x >= 508 && x < 704) return kNext;
        return -1;
    }

    void Run(const char *command, const std::string &value = {}) {
        if (child) return;
        int error = 0;
        if (std::string_view(command) == "disable") {
            // The disable command stops this service. Run it in its own user unit.
            const char *args[] = {"systemd-run", "--user", "--collect", "--quiet", "--", cli.c_str(), command, nullptr};
            error = posix_spawnp(&child, args[0], nullptr, nullptr, const_cast<char **>(args), environ);
        } else {
            const char *args[] = {cli.c_str(), command, value.empty() ? nullptr : value.c_str(), nullptr};
            error = posix_spawn(&child, cli.c_str(), nullptr, nullptr, const_cast<char **>(args), environ);
        }
        returnToMain = section && section != QuickControl::Smoothness;
        if (error) {
            child = 0;
            status = "Could not apply the setting.";
        } else status.clear();
        dirty = true;
    }

    bool Activate(int hit) {
        if (hit < 0 || child) return false;
        dirty = true;
        status.clear();
        if (hit == kBack) MainPage();
        else if (hit == kPrevious || hit == kNext) {
            page += hit == kNext ? 1 : -1;
            BuildRows();
        } else {
            const auto &row = rows[First() + hit];
            if (!row.control) {
                if (row.command && !row.selected) Run(row.command, row.value);
                else if (section != QuickControl::Smoothness) MainPage();
                return false;
            }
            switch (*row.control) {
                case QuickControl::SteamVR: return true;
                case QuickControl::Overlay: Run(row.value == "On" ? "visuals-off" : "visuals-on"); break;
                case QuickControl::PauseGames: Run(row.value == "On" ? "games-off" : "games-on"); break;
                case QuickControl::Dashboard: {
                    vr::VROverlayHandle_t handle = vr::k_ulOverlayHandleInvalid;
                    if (vr::VROverlay()->FindOverlay(kDashboardKey, &handle) == vr::VROverlayError_None)
                        vr::VROverlay()->ShowDashboard(kDashboardKey);
                    else if (vr::VRApplications()->LaunchApplication(kDashboardKey) != vr::VRApplicationError_None) {
                        status = "Could not open the FrameHands dashboard.";
                        dirty = true;
                        break;
                    }
                    open = false;
                    Hide();
                    break;
                }
                default:
                    mainPage = page;
                    page = 0;
                    section = row.control;
                    BuildRows();
                    break;
            }
        }
        return false;
    }
};

QuickMenu::QuickMenu() : panel_(std::make_unique<Panel>()) {}
QuickMenu::~QuickMenu() = default;

bool QuickMenu::IsOpen() const { return panel_->open; }
int QuickMenu::AnchorSide() const { return panel_->anchorSide; }

bool QuickMenu::Open(int64_t now) {
    auto &p = *panel_;
    if (!p.loaded) {
        p.ReadAssets();
        if (!p.loaded) {
            std::fprintf(stderr, "fh-input: quick menu font unavailable\n");
            return false;
        }
    }
    if (p.overlay == vr::k_ulOverlayHandleInvalid) {
        auto *overlays = vr::VROverlay();
        if (overlays->CreateOverlay(kQuickOverlayKey, "FrameHands Quick Menu", &p.overlay) != vr::VROverlayError_None)
            return false;
        overlays->SetOverlayWidthInMeters(p.overlay, kWidthMetres);
        overlays->SetOverlayInputMethod(p.overlay, vr::VROverlayInputMethod_None);
        overlays->SetOverlaySortOrder(p.overlay, 145);
        overlays->SetOverlayFlag(p.overlay, vr::VROverlayFlags_NoBackside, true);
        overlays->SetOverlayFlag(p.overlay, vr::VROverlayFlags_VisibleInDashboard, true);
    }
    p.open = true;
    p.lastAnchor = now;
    p.mainPage = 0;
    p.status.clear();
    p.anchorSide = framehands::ReadQuickMenuAnchorSide();
    p.items = framehands::ReadQuickItems();
    p.MainPage();
    return true;
}

void QuickMenu::Close() {
    panel_->open = false;
    panel_->Hide();
}

void QuickMenu::Destroy() {
    Close();
    panel_->feedback.Destroy();
    if (panel_->overlay != vr::k_ulOverlayHandleInvalid)
        vr::VROverlay()->DestroyOverlay(panel_->overlay);
    panel_->texture.Reset();
}

void QuickMenu::RefreshSettings() {
    auto &p = *panel_;
    if (!p.open) return;
    const int anchorSide = framehands::ReadQuickMenuAnchorSide();
    if (p.anchorSide != anchorSide) {
        p.anchorSide = anchorSide;
        p.Hide();  // Reposition from the new hand instead of filtering across from the old one.
    }
    p.items = framehands::ReadQuickItems();
    if (p.section && !(p.items & framehands::QuickBit(*p.section))) p.MainPage();
    else p.BuildRows();
    p.click = {};
}

void QuickMenu::PollCommand() {
    auto &p = *panel_;
    if (!p.child) return;
    int status = 0;
    const pid_t done = waitpid(p.child, &status, WNOHANG);
    if (!done || (done < 0 && errno == EINTR)) return;
    p.child = 0;
    const bool success = done > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    if (!success) p.status = "Could not apply the setting.";
    if (success && p.returnToMain) p.MainPage();
    else p.BuildRows();
    p.click = {};
}

QuickMenuFrame QuickMenu::Step(std::optional<V> palm, V viewer, const QuickMenuPointer &pointer, int64_t now) {
    auto &p = *panel_;
    if (palm) {
        const double dt = std::clamp((now - p.lastAnchor) / 1e9, 0.0, 0.05);
        const double alpha = p.shown ? -std::expm1(-80 * dt) : 1.0;
        p.filteredPalm = p.filteredPalm + (*palm - p.filteredPalm) * alpha;
    }
    const auto plane = palm ? QuickMenuPlane::AtHand(p.filteredPalm, viewer, kWidthMetres,
        kWidthMetres * p.Height() / kWidth) : std::nullopt;
    if (!plane) {
        // A brief loss of the anchor is common when the other hand reaches across it.
        if (p.shown && now - p.lastAnchor < 180'000'000) return {};
        p.Hide();
        if (now - p.lastAnchor > 1'250'000'000) Close();
        return {};
    }
    p.lastAnchor = now;
    const auto transform = Transform(*plane);
    if (vr::VROverlay()->SetOverlayTransformAbsolute(p.overlay, vr::TrackingUniverseRawAndUncalibrated,
                                                      &transform) != vr::VROverlayError_None) {
        Close();
        return {};
    }

    const auto &ray = pointer.pinchRay ? pointer.pinchRay : pointer.ray;
    const auto depth = ray ? plane->Intersect(*ray) : std::nullopt;
    const int aimed = depth ? p.Hit(plane->Project(ray->origin + ray->direction * *depth)) : -1;
    std::optional<TouchPoint> point;
    if (pointer.fingertip) {
        const auto uv = plane->Project(*pointer.fingertip);
        point = TouchPoint{1, (uv.x - 0.5) * plane->width, (0.5 - uv.y) * plane->height,
                           uv.z, plane->width * 0.5, plane->height * 0.5};
    }
    const auto contact = p.touch.Step(pointer.hand, pointer.captureNs, now, point);
    const auto uv = [&](TouchPoint tip) { return V{0.5 + tip.u / plane->width, 0.5 - tip.v / plane->height, tip.gap}; };
    const auto marker = [&](std::optional<TouchPoint> tip) -> std::optional<ContactMarker> {
        if (!tip || !tip->Inside()) return std::nullopt;
        return ContactMarker{plane->center + plane->right * tip->u + plane->up * tip->v, plane->normal};
    };
    const int touching = contact.hover ? p.Hit(uv(*contact.hover)) : -1;
    const int hover = p.hoverFilter.Update(contact.hover ? touching : aimed, now);
    p.dirty = p.dirty || p.hover != hover;
    p.hover = hover;
    if (p.dirty && now >= p.nextDraw) {
        // A failed present leaves the last valid image visible and retries next tick.
        p.nextDraw = now + 20'000'000;
        p.Draw();
    }
    if (!p.shown) {
        if (p.dirty) return {};
        p.shown = vr::VROverlay()->ShowOverlay(p.overlay) == vr::VROverlayError_None;
        if (!p.shown) Close();
        return {};
    }
    const double range = Length(plane->center - viewer);
    p.feedback.Play(false);
    p.feedback.Hover(marker(contact.hover), contact.hover ? contact.hover->gap : 0, contact.down, range);
    p.feedback.Ripple(0, marker(p.ripple), now - p.rippleAt, range);
    int hit = p.click.Step(pointer.hand, pointer.pinching, aimed, pointer.pinchRay.has_value());
    if (contact.tap && !p.child) {
        hit = p.Hit(uv(*contact.tap));
        if (hit >= 0) {
            p.ripple = contact.tap;
            p.rippleAt = now;
            p.feedback.Play(pointer.touchSound);
        }
    }
    return {contact.hover ? std::nullopt : depth, p.Activate(hit)};
}

}  // namespace pointer_pose
