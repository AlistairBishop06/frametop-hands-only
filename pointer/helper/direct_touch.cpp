#include "direct_touch.h"
#include "pointer_device.h"
#include "../../config/dashboard_touch.h"

namespace pointer_pose {
namespace {
using Handle = vr::VROverlayHandle_t;
V Position(const vr::HmdMatrix34_t &m) { return {m.m[0][3], m.m[1][3], m.m[2][3]}; }
V Axis(const vr::HmdMatrix34_t &m, int i) { return {m.m[0][i], m.m[1][i], m.m[2][i]}; }
V Vector(const vr::HmdVector3_t &p) { return {p.v[0], p.v[1], p.v[2]}; }

struct TrackingSpace {
    vr::ETrackingUniverseOrigin origin = vr::TrackingUniverseRawAndUncalibrated;
    vr::HmdMatrix34_t raw{}, compositor{};

    static TrackingSpace Read(const vr::HmdMatrix34_t &head) {
        TrackingSpace s{vr::VRCompositor()->GetTrackingSpace(), head, head};
        vr::TrackedDevicePose_t pose{};
        vr::VRSystem()->GetDeviceToAbsoluteTrackingPose(s.origin, 0, &pose, 1);
        if (pose.bPoseIsValid) s.compositor = pose.mDeviceToAbsoluteTracking;
        else s.origin = vr::TrackingUniverseRawAndUncalibrated;
        return s;
    }

    V ToRaw(V p, bool direction = false) const {
        const auto delta = direction ? p : p - Position(compositor);
        return (direction ? V{} : Position(raw)) +
            Axis(raw, 0) * Dot(delta, Axis(compositor, 0)) +
            Axis(raw, 1) * Dot(delta, Axis(compositor, 1)) +
            Axis(raw, 2) * Dot(delta, Axis(compositor, 2));
    }

    V FromRaw(V p, bool direction = false) const {
        const auto delta = direction ? p : p - Position(raw);
        return (direction ? V{} : Position(compositor)) +
            Axis(compositor, 0) * Dot(delta, Axis(raw, 0)) +
            Axis(compositor, 1) * Dot(delta, Axis(raw, 1)) +
            Axis(compositor, 2) * Dot(delta, Axis(raw, 2));
    }
};

struct Surface {
    Handle handle;
    V center, right, up, normal;
    double width, height;
    bool dashboard, flat;

    ContactMarker PlaneMarker(TouchPoint p) const {
        return {center + right * p.u + up * p.v, normal};
    }

    std::optional<ContactMarker> Intersect(V p, const TrackingSpace &space) const {
        constexpr double approach = 0.27;
        const auto source = space.FromRaw(p + normal * approach);
        const auto direction = space.FromRaw(normal * -1, true);
        const vr::VROverlayIntersectionParams_t query{
            {{float(source.x), float(source.y), float(source.z)}},
            {{float(direction.x), float(direction.y), float(direction.z)}}, space.origin};
        vr::VROverlayIntersectionResults_t hit{};
        if (!vr::VROverlay()->ComputeOverlayIntersection(handle, &query, &hit)) return std::nullopt;
        auto n = space.ToRaw(Vector(hit.vNormal), true);
        const double len = Length(n);
        if (!std::isfinite(len) || len < 0.5) n = normal;
        else n = n * ((Dot(n, normal) < 0 ? -1.0 : 1.0) / len);
        return ContactMarker{space.ToRaw(Vector(hit.vPoint)), n};
    }

    std::optional<TouchPoint> Probe(V finger, const TrackingSpace &space) const {
        const V relative = finger - center;
        TouchPoint point{handle, Dot(relative, right), Dot(relative, up), Dot(relative, normal),
                         width * 0.5, height * 0.5};
        if (!point.Inside(0.025) || point.gap > 0.24 || point.gap < -0.19) return std::nullopt;
        if (!dashboard) {
            if (const auto hit = Intersect(finger, space)) point.gap = Dot(finger - hit->point, hit->normal);
            else if (!flat || point.Inside()) return std::nullopt;
        }
        return point;
    }

    std::optional<ContactMarker> Marker(TouchPoint p, const TrackingSpace &space) const {
        const auto point = PlaneMarker(p);
        return dashboard ? std::optional<ContactMarker>(point) : Intersect(point.point, space);
    }
};

std::optional<Surface> ReadSurface(Handle handle, bool dashboard, const TrackingSpace &space) {
    auto *api = vr::VROverlay();
    if (!api->IsOverlayVisible(handle)) return std::nullopt;
    vr::VROverlayInputMethod method{};
    if (api->GetOverlayInputMethod(handle, &method) != vr::VROverlayError_None ||
        method != vr::VROverlayInputMethod_Mouse) return std::nullopt;
    float width = 0, curve = 0;
    vr::HmdVector2_t scale{};
    if (api->GetOverlayWidthInMeters(handle, &width) != vr::VROverlayError_None || width <= 0 ||
        api->GetOverlayMouseScale(handle, &scale) != vr::VROverlayError_None || scale.v[0] <= 0 || scale.v[1] <= 0)
        return std::nullopt;
    if (scale.v[0] == 1 && scale.v[1] == 1) {
        uint32_t w = 0, h = 0;
        if (api->GetOverlayTextureSize(handle, &w, &h) == vr::VROverlayError_None && w && h)
            scale = {{float(w), float(h)}};
    }
    const float height = width * scale.v[1] / scale.v[0];
    vr::HmdMatrix34_t pose{};
    const vr::HmdVector2_t middle{{width * 0.5f, height * 0.5f}};
    if (api->GetTransformForOverlayCoordinates(handle, space.origin, middle, &pose) != vr::VROverlayError_None)
        return std::nullopt;
    const V center = space.ToRaw(Position(pose));
    const V normal = space.ToRaw(Axis(pose, 2) * -1, true);
    if (Dot(Position(space.raw) - center, normal) < 0.02) return std::nullopt;
    api->GetOverlayCurvature(handle, &curve);
    return Surface{handle, center, space.ToRaw(Axis(pose, 0), true), space.ToRaw(Axis(pose, 1), true),
                   normal, width, height, dashboard, curve < 0.001f};
}
}  // namespace

struct DirectTouch::State {
    struct Ripple { TouchPoint point; int64_t at = 0; };
    std::array<Ripple, 2> ripples{};
    unsigned nextRipple = 0;
    std::array<FingertipContact, 2> hands;
    std::vector<std::pair<Handle, bool>> handles;
    std::vector<Surface> surfaces;
    TrackingSpace space;
    TouchFeedback feedback{"framehands.touch"};
    std::optional<TouchPoint> focus, tap, nextTap, lastEvent;
    bool held = false, virtualShown = false, delivered = false, dashboard = false;
    int side = -1, virtualSide = -1;
    int64_t tapAt = 0, nextTapAt = 0, pressAt = 0, claimAt = 0, readyAt = 0;
    int64_t nextScan = 0, nextReport = 0, lastMessage = 0;

    const Surface *Find(Handle handle) const {
        for (const auto &surface : surfaces) if (surface.handle == handle) return &surface;
        return nullptr;
    }

    std::optional<ContactMarker> Marker(TouchPoint point) const {
        if (const auto *surface = Find(point.panel)) return surface->Marker(point, space);
        return std::nullopt;
    }

    void Refresh(const std::vector<std::string> &keys, const std::vector<std::string> &discovered,
                 const std::vector<Handle> &observed, int64_t now) {
        auto *api = vr::VROverlay();
        if (now >= nextScan) {
            nextScan = now + 160'000'000;
            handles.clear();
            Handle dashboard = 0;
            api->FindOverlay("framehands.dashboard", &dashboard);
            const auto add = [&](Handle handle) {
                if (handle && std::none_of(handles.begin(), handles.end(), [=](auto entry) { return entry.first == handle; }))
                    handles.emplace_back(handle, handle == dashboard);
            };
            const auto find = [&](const char *key) {
                Handle handle = 0;
                if (api->FindOverlay(key, &handle) == vr::VROverlayError_None) add(handle);
            };
            add(dashboard);
            for (const auto &key : keys) find(key.c_str());
            for (const auto &key : discovered) find(key.c_str());
            for (const auto key : {"system.dashboard", "system.desktop", "system.keyboard",
                                   "system.dashboard.nowplaying", "system.dashboard.quicklaunch",
                                   "valve.steam.gamepadui.main", "valve.steam.gamepadui.bar",
                                   "valve.steam.gamepadui.floatingfooter", "valve.steam.gamepadui.undock"}) find(key);
            for (const auto handle : observed) add(handle);
        }
        surfaces.clear();
        for (const auto &entry : handles)
            if (const auto surface = ReadSurface(entry.first, entry.second, space)) surfaces.push_back(*surface);
    }

    void Release(int fd) {
        if (!delivered) return;
        if (dashboard && lastEvent) DashboardEvent(fd, *lastEvent, dashboard_touch::Phase::Up);
        else Send(fd, "btn trigger 0");
        delivered = false;
    }

    void HideVirtual(int fd) {
        if (virtualShown) Send(fd, "hide");
        virtualShown = false;
        virtualSide = -1;
        claimAt = readyAt = 0;
    }

    static bool DashboardEvent(int fd, TouchPoint p, dashboard_touch::Phase phase) {
        return dashboard_touch::Send(fd, {phase,
            float(std::clamp(0.5 + p.u / (2 * p.halfWidth), 0.0, 1.0)),
            float(std::clamp(0.5 - p.v / (2 * p.halfHeight), 0.0, 1.0))});
    }
};

DirectTouch::DirectTouch() : state_(std::make_unique<State>()) {}
DirectTouch::~DirectTouch() = default;

bool DirectTouch::HasPress() const { return state_->tap.has_value(); }

bool DirectTouch::Update(const std::array<TouchFinger, 2> &fingers, const vr::HmdMatrix34_t &head,
                         const std::vector<std::string> &keys, const std::vector<std::string> &discovered,
                         const std::vector<Handle> &observed,
                         int64_t now, bool debug) {
    auto &s = *state_;
    if (fingers[0].hand || fingers[1].hand || s.focus || s.tap ||
        std::any_of(s.ripples.begin(), s.ripples.end(), [now](const auto &r) { return r.at && now - r.at < kTouchRippleNs; })) {
        s.space = TrackingSpace::Read(head);
        s.Refresh(keys, discovered, observed, now);
    } else s.surfaces.clear();

    std::array<TouchContact, 2> contacts{};
    for (int i = 0; i < 2; ++i) {
        const auto &f = fingers[i];
        auto &hand = s.hands[i];
        const auto previous = hand.Panel();
        std::optional<TouchPoint> best;
        double score = 0.26;
        if (f.hand) for (const auto &surface : s.surfaces) {
            if (hand.Down() && previous && surface.handle != previous) continue;
            const auto point = surface.Probe(f.tip, s.space);
            if (!point) continue;
            const double distance = std::abs(point->gap) + (point->Inside() ? 0.0 : 0.045) -
                                    (surface.handle == previous ? 0.02 : 0.0);
            if (distance < score) { score = distance; best = point; }
        }
        contacts[i] = hand.Step(f.hand, f.sample, now, best);
    }
    if (s.tap && contacts[s.side].tap && !s.nextTap) {
        s.nextTap = contacts[s.side].tap;
        s.nextTapAt = now;
    }
    if (!s.tap) {
        s.side = contacts[0].tap ? 0 : contacts[1].tap ? 1 :
            s.side >= 0 && contacts[s.side].hover ? s.side :
            contacts[0].hover && (!contacts[1].hover || std::abs(contacts[0].hover->gap) < std::abs(contacts[1].hover->gap)) ? 0 :
            contacts[1].hover ? 1 : -1;
        if (s.side >= 0 && contacts[s.side].tap) {
            s.tap = contacts[s.side].tap;
            s.tapAt = now;
        }
    }
    s.focus = s.side >= 0 ? contacts[s.side].hover : std::nullopt;
    s.held = s.tap && !s.nextTap && s.side >= 0 && contacts[s.side].down;
    if (s.tap && (!s.focus || s.focus->panel != s.tap->panel || !s.delivered || !s.held)) s.focus = s.tap;
    if (s.focus && !s.Find(s.focus->panel)) s.focus.reset();
    if (debug && now >= s.nextReport) {
        s.nextReport = now + 900'000'000;
        std::fprintf(stderr, "fh-input touch: panels=%zu hand=%d panel=%llu gap=%+.3fm queued=%d pressed=%d\n",
                     s.surfaces.size(), s.side, (unsigned long long)(s.focus ? s.focus->panel : 0),
                     s.focus ? s.focus->gap : 99.0, int(bool(s.tap)), int(s.delivered));
    }
    return bool(s.focus) || bool(s.tap);
}

void DirectTouch::Dispatch(int fd, int64_t now, bool sound) {
    auto &s = *state_;
    const V viewer = Position(s.space.raw);
    const auto marker = s.focus ? s.Marker(*s.focus) : std::nullopt;
    const auto range = [&](const auto &m) { return m ? Length(m->point - viewer) : 0.0; };
    s.feedback.Play(false);
    s.feedback.Hover(marker, s.focus ? s.focus->gap : 0.0, s.delivered, range(marker));
    for (unsigned i = 0; i < s.ripples.size(); ++i) {
        const auto &ring = s.ripples[i];
        const auto mark = ring.at && now - ring.at < kTouchRippleNs ? s.Marker(ring.point) : std::nullopt;
        s.feedback.Ripple(i, mark, now - ring.at, range(mark));
    }
    const auto *surface = s.focus ? s.Find(s.focus->panel) : nullptr;
    if (!surface || !marker || (s.tap && !s.delivered && now - s.tapAt > 450'000'000)) {
        s.Release(fd);
        s.HideVirtual(fd);
        if (!surface || (s.tap && now - s.tapAt > 450'000'000)) {
            s.tap.reset();
            s.nextTap.reset();
        }
        return;
    }
    if (!s.delivered) s.dashboard = surface->dashboard;
    if (s.dashboard) s.HideVirtual(fd);
    else {
        if (s.virtualSide != s.side) s.HideVirtual(fd);
        const auto q = AimRotation(marker->normal * -1);
        SendPoses(fd, {marker->point + marker->normal * 0.018, q}, {marker->point + marker->normal * 0.065, q});
        if (!s.virtualShown) {
            Send(fd, s.side ? "role right" : "role left");
            if (Send(fd, "show")) {
                s.virtualShown = true;
                s.virtualSide = s.side;
                s.claimAt = now + 160'000'000;
            }
        } else if (s.claimAt && now >= s.claimAt) {
            if (Send(fd, "btn a 1") && Send(fd, "btn a 0")) {
                s.claimAt = 0;
                s.readyAt = now + 24'000'000;
            }
        }
    }
    if (s.tap && !s.delivered) {
        if (s.dashboard ? State::DashboardEvent(fd, *s.tap, dashboard_touch::Phase::Down) :
            (s.virtualShown && s.readyAt && now >= s.readyAt && Send(fd, "btn trigger 1"))) {
            s.delivered = true;
            s.pressAt = now;
            s.lastMessage = now;
            s.lastEvent = s.tap;
            s.ripples[s.nextRipple] = {*s.tap, now};
            s.nextRipple = (s.nextRipple + 1) % s.ripples.size();
            s.feedback.Play(sound);
        }
    } else if (s.delivered) {
        if (!s.held && now - s.pressAt >= 28'000'000) {
            s.Release(fd);
            s.tap = s.nextTap;
            s.tapAt = s.nextTapAt;
            s.nextTap.reset();
        } else if (s.held && s.dashboard && (now - s.lastMessage > 95'000'000 || !s.lastEvent ||
                   std::hypot(s.lastEvent->u - s.focus->u, s.lastEvent->v - s.focus->v) > 0.001)) {
            if (State::DashboardEvent(fd, *s.focus, dashboard_touch::Phase::Move)) {
                s.lastEvent = s.focus;
                s.lastMessage = now;
            }
        }
    }
}

void DirectTouch::Reset(int fd) {
    auto &s = *state_;
    s.Release(fd);
    s.HideVirtual(fd);
    s.feedback.Hide();
    s.hands = {};
    s.ripples = {};
    s.focus.reset();
    s.tap.reset();
    s.nextTap.reset();
    s.side = -1;
}

void DirectTouch::Destroy(int fd) {
    Reset(fd);
    state_->feedback.Destroy();
}

}  // namespace pointer_pose
