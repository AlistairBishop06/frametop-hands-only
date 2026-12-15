#include "direct_touch.h"
#include "pointer_device.h"
#include "gaze_pointer.h"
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

    std::optional<TrackingSpace> At(vr::ETrackingUniverseOrigin other) const {
        if (other == origin) return *this;
        if (other == vr::TrackingUniverseRawAndUncalibrated) return TrackingSpace{other, raw, raw};
        vr::TrackedDevicePose_t pose{};
        vr::VRSystem()->GetDeviceToAbsoluteTrackingPose(other, 0, &pose, 1);
        if (!pose.bPoseIsValid) return std::nullopt;
        return TrackingSpace{other, raw, pose.mDeviceToAbsoluteTracking};
    }
};

bool KnownSteamPanel(std::string_view key) {
    return key.find("valve.steam.") == 0 || key.find("gamescope.") == 0 ||
           key == "system.dashboard" || key.find("system.dashboard.") == 0 ||
           key.find("system.desktop") == 0 || key.find("system.keyboard") == 0 || key == "system.settings" ||
           key.find("system.popup") == 0 || key.find("system.menu") == 0;
}

bool SteamChrome(std::string_view key) {
    return key.find("valve.steam.gamepadui.bar") == 0 || key.find("valve.steam.gamepadui.floatingfooter") == 0 ||
           key.find("valve.steam.gamepadui.undock") == 0;
}

struct Surface {
    Handle handle;
    V center, right, up, normal;
    double width, height;
    bool dashboard, flat, chrome, hovered = false;

    bool HasPlane() const { return width > 0 && height > 0; }

    ContactMarker PlaneMarker(TouchPoint p) const {
        return {center + right * p.u + up * p.v, normal};
    }

    std::optional<ContactMarker> Intersect(AimRay ray, const TrackingSpace &space) const {
        const auto source = space.FromRaw(ray.origin);
        const auto direction = space.FromRaw(ray.direction, true);
        const vr::VROverlayIntersectionParams_t query{
            {{float(source.x), float(source.y), float(source.z)}},
            {{float(direction.x), float(direction.y), float(direction.z)}}, space.origin};
        vr::VROverlayIntersectionResults_t hit{};
        if (!vr::VROverlay()->ComputeOverlayIntersection(handle, &query, &hit) ||
            !std::isfinite(hit.fDistance) || hit.fDistance <= 0) return std::nullopt;
        auto n = space.ToRaw(Vector(hit.vNormal), true);
        const double len = Length(n);
        if (!std::isfinite(len) || len < 0.5) n = ray.direction * -1;
        else n = n * ((Dot(n, ray.direction) > 0 ? -1.0 : 1.0) / len);
        return ContactMarker{space.ToRaw(Vector(hit.vPoint)), n};
    }

    std::optional<ContactMarker> Near(V p, const TrackingSpace &space) const {
        if (HasPlane()) {
            if (auto hit = Intersect({p + normal * 0.28, normal * -1}, space)) return hit;
        }
        const V head = Position(space.raw);
        const double range = Length(p - head);
        if (range < 0.12) return std::nullopt;
        const AimRay ray{head, (p - head) * (1 / range)};
        if (auto hit = Intersect(ray, space)) return hit;
        if (space.origin != vr::TrackingUniverseRawAndUncalibrated) {
            const auto raw = space.At(vr::TrackingUniverseRawAndUncalibrated);
            return Intersect(ray, *raw);
        }
        return std::nullopt;
    }

    std::optional<TouchPoint> Probe(V finger, const TrackingSpace &space) const {
        const V relative = finger - center;
        TouchPoint point{handle, Dot(relative, right), Dot(relative, up), Dot(relative, normal),
                         width * 0.5, height * 0.5};
        const bool nearPlane = HasPlane() && point.Inside(0.03) && point.gap <= 0.24 && point.gap >= -kTouchPenetration;
        if (dashboard && nearPlane) return point;
        if (const auto hit = Near(finger, space)) {
            const auto delta = finger - hit->point;
            const double gap = Dot(delta, hit->normal);
            // A grazing head ray can hit far from the finger even when its normal gap is tiny.
            if (Length(delta) > 0.24 || Length(delta - hit->normal * gap) > 0.035) return std::nullopt;
            if (nearPlane) {
                point.gap = gap;
                point.hit = AimRay{hit->point, hit->normal};
                point.right = right;
                return point;
            }
            // System overlays can return exact intersections while withholding their layout.
            return TouchPoint{handle, 0, 0, gap, 1, 1, AimRay{hit->point, hit->normal}, true};
        }
        if (nearPlane && flat && (chrome || !point.Inside())) return point;
        return std::nullopt;
    }

    std::optional<ContactMarker> Marker(TouchPoint p, const TrackingSpace &space) const {
        const auto point = PlaneMarker(p);
        if (dashboard) return point;
        if (HasPlane() && !p.worldOnly) {
            if (auto hit = Intersect({point.point + normal * 0.28, normal * -1}, space)) return hit;
            if (chrome && flat) return point;
        }
        if (p.hit) return ContactMarker{p.hit->origin, p.hit->direction};
        return std::nullopt;
    }
};

std::optional<Surface> ReadSurface(Handle handle, std::string_view key, const TrackingSpace &space) {
    auto *api = vr::VROverlay();
    if (!api->IsOverlayVisible(handle)) return std::nullopt;
    const bool dashboard = key == "framehands.dashboard";
    if (dashboard && !api->IsActiveDashboardOverlay(handle)) return std::nullopt;
    const bool hovered = api->IsHoverTargetOverlay(handle);
    vr::VROverlayInputMethod method{};
    if (!dashboard && !KnownSteamPanel(key) && !hovered &&
        (api->GetOverlayInputMethod(handle, &method) != vr::VROverlayError_None ||
         method != vr::VROverlayInputMethod_Mouse)) return std::nullopt;
    const auto intersectionOnly = Surface{handle, {}, {}, {}, {}, 0, 0, false, false, false, hovered};
    float width = 0, curve = 0;
    vr::HmdVector2_t scale{};
    if (api->GetOverlayWidthInMeters(handle, &width) != vr::VROverlayError_None || width <= 0) return intersectionOnly;
    api->GetOverlayMouseScale(handle, &scale);
    if (scale.v[0] <= 1 && scale.v[1] <= 1) {
        uint32_t w = 0, h = 0;
        if (api->GetOverlayTextureSize(handle, &w, &h) == vr::VROverlayError_None && w && h)
            scale = {{float(w), float(h)}};
        else return intersectionOnly;
    }
    if (scale.v[0] <= 0 || scale.v[1] <= 0) return intersectionOnly;
    const float height = width * scale.v[1] / scale.v[0];
    vr::HmdMatrix34_t pose{};
    auto poseSpace = space;
    const vr::HmdVector2_t middle{{width * 0.5f, height * 0.5f}};
    vr::ETrackingUniverseOrigin origin{};
    const auto absolute = api->GetOverlayTransformAbsolute(handle, &origin, &pose);
    if (!dashboard && absolute == vr::VROverlayError_None) {
        const auto transformed = space.At(origin);
        if (!transformed) return intersectionOnly;
        poseSpace = *transformed;
    } else if (api->GetTransformForOverlayCoordinates(handle, space.origin, middle, &pose) != vr::VROverlayError_None)
        return intersectionOnly;
    const V center = poseSpace.ToRaw(Position(pose));
    V normal = poseSpace.ToRaw(Axis(pose, 2), true);
    if (Length(normal) < 0.5) return intersectionOnly;
    if (Dot(Position(space.raw) - center, normal) < 0) normal = normal * -1;
    api->GetOverlayCurvature(handle, &curve);
    return Surface{handle, center, poseSpace.ToRaw(Axis(pose, 0), true), poseSpace.ToRaw(Axis(pose, 1), true),
                   normal, width, height, dashboard, curve < 0.001f, SteamChrome(key), hovered};
}
}  // namespace

struct DirectTouch::State {
    struct Ripple { TouchPoint point; int64_t at = 0; };
    struct ConfirmedHit { TouchPoint point; int64_t sample = 0; uint32_t hand = 0; };
    std::array<Ripple, 2> ripples{};
    std::array<ConfirmedHit, 2> confirmed{};
    unsigned nextRipple = 0;
    std::array<FingertipContact, 2> hands;
    std::vector<std::pair<Handle, std::string>> handles;
    std::vector<Surface> surfaces;
    std::array<Handle, 2> cursors{};
    TrackingSpace space;
    TouchFeedback feedback{"framehands.touch"};
    std::optional<TouchPoint> focus, tap, nextTap, lastEvent;
    TouchSwipe swipe;
    V nextTapTip{};
    TouchSwipe::Axes sentScroll{};
    bool held = false, virtualShown = false, delivered = false, dashboard = false;
    int side = -1, virtualSide = -1;
    int probeSide = -1;
    std::optional<AimRay> probe, lastProbe;
    int64_t lastProbeAt = 0, lastClaim = 0;
    std::optional<AimRay> pinchAim;
    int pinchSide = -1;
    int64_t pinchAimAt = 0;
    int64_t tapAt = 0, nextTapAt = 0, nextTapSample = 0, pressAt = 0, claimAt = 0, readyAt = 0;
    int64_t nextScan = 0, nextReport = 0, lastMessage = 0;

    const Surface *Find(Handle handle) const {
        for (const auto &surface : surfaces) if (surface.handle == handle) return &surface;
        return nullptr;
    }

    std::optional<ContactMarker> Marker(TouchPoint point) const {
        if (const auto *surface = Find(point.panel)) return surface->Marker(point, space);
        return std::nullopt;
    }

    bool PrimaryPointer() const {
        const auto device = vr::VROverlay()->GetPrimaryDashboardDevice();
        if (device == vr::k_unTrackedDeviceIndexInvalid) return false;
        char type[48]{};
        vr::VRSystem()->GetStringTrackedDeviceProperty(device, vr::Prop_ControllerType_String, type, sizeof type);
        return std::string_view(type) == "fh_pointer";
    }

    std::optional<TouchPoint> CursorPoint(AimRay ray, V tip, bool requireAligned) const {
        const V offset = tip - ray.origin;
        if (requireAligned && Length(offset - ray.direction * Dot(offset, ray.direction)) > 0.028)
            return std::nullopt;
        for (const auto handle : cursors) {
            if (!handle || !vr::VROverlay()->IsOverlayVisible(handle)) continue;
            vr::ETrackingUniverseOrigin origin{};
            vr::HmdMatrix34_t pose{};
            if (vr::VROverlay()->GetOverlayTransformAbsolute(handle, &origin, &pose) != vr::VROverlayError_None) continue;
            const auto transform = space.At(origin);
            if (!transform) continue;
            const V hit = transform->ToRaw(Position(pose));
            const V normal = ray.direction * -1;
            if (!GazeCursorDepth(ray, hit)) continue;
            if (auto point = ContinueTouchPlane({handle, 0, 0, 0, 1, 1, AimRay{hit, normal}, true},
                                                tip, requireAligned ? 0.04 : 0.027)) return point;
        }
        return std::nullopt;
    }

    void Refresh(const std::vector<std::string> &keys, const std::vector<std::string> &discovered,
                 const std::vector<Handle> &observed, int64_t now) {
        auto *api = vr::VROverlay();
        if (now >= nextScan) {
            nextScan = now + 90'000'000;
            handles.clear();
            const auto add = [&](Handle handle, std::string_view key) {
                if (handle && !key.empty() && (key.find("framehands.") != 0 || key == "framehands.dashboard") &&
                    key != "system.cursor" && key != "system.pointer" &&
                    std::none_of(handles.begin(), handles.end(), [=](const auto &entry) { return entry.first == handle; }))
                    handles.emplace_back(handle, key);
            };
            const auto find = [&](const char *key) {
                Handle handle = 0;
                if (api->FindOverlay(key, &handle) == vr::VROverlayError_None) add(handle, key);
            };
            find("framehands.dashboard");
            for (const auto &key : keys) find(key.c_str());
            for (const auto &key : discovered) find(key.c_str());
            for (const auto key : {"system.dashboard", "system.desktop", "system.keyboard",
                                   "system.dashboard.nowplaying", "system.dashboard.quicklaunch",
                                   "valve.steam.gamepadui.main", "valve.steam.gamepadui.bar",
                                   "valve.steam.gamepadui.floatingfooter", "valve.steam.gamepadui.undock"}) find(key);
            for (const auto handle : observed) {
                char key[vr::k_unVROverlayMaxKeyLength]{};
                if (api->GetOverlayKey(handle, key, sizeof key) == vr::VROverlayError_None) add(handle, key);
            }
            cursors = {};
            api->FindOverlay("system.cursor", &cursors[0]);
            api->FindOverlay("system.pointer", &cursors[1]);
        }
        surfaces.clear();
        for (const auto &entry : handles)
            if (const auto surface = ReadSurface(entry.first, entry.second, space)) surfaces.push_back(*surface);
        if (api->IsDashboardVisible()) for (const auto cursor : cursors)
            if (cursor && api->IsOverlayVisible(cursor)) surfaces.push_back({cursor, {}, {}, {}, {}, 0, 0, false, false, false});
    }

    void Release(int fd) {
        if (!delivered) return;
        if (dashboard && lastEvent) DashboardEvent(fd, *lastEvent, dashboard_touch::Phase::Up);
        else Send(fd, "btn trigger 0");
        delivered = false;
    }

    void Scroll(int fd, TouchSwipe::Axes value) {
        if (value == sentScroll) return;
        char command[64];
        std::snprintf(command, sizeof command, "scroll %.4f %.4f", value[0], value[1]);
        if (Send(fd, command)) sentScroll = value;
    }

    void HideVirtual(int fd) {
        if (virtualShown) {
            Scroll(fd, {});
            Send(fd, "hide");
        }
        virtualShown = false;
        virtualSide = -1;
        claimAt = readyAt = 0;
        lastProbe.reset();
    }

    void DriveVirtual(int fd, int hand, AimRay ray, int64_t now, bool dashboardVisible) {
        if (virtualSide != hand) HideVirtual(fd);
        const auto q = AimRotation(ray.direction);
        SendPoses(fd, {ray.origin, q}, {ray.origin - ray.direction * 0.05, q});
        if (!virtualShown) {
            Send(fd, hand ? "role right" : "role left");
            if (Send(fd, "show")) {
                virtualShown = true;
                virtualSide = hand;
                claimAt = now + 160'000'000;
            }
        } else if ((claimAt && now >= claimAt) ||
                           (dashboardVisible && readyAt && !PrimaryPointer() && now - lastClaim >= 140'000'000)) {
            if (Send(fd, "btn a 1") && Send(fd, "btn a 0")) {
                claimAt = 0;
                lastClaim = now;
                if (!readyAt) readyAt = now + 35'000'000;
            }
        }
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

bool DirectTouch::TakePointer(int side, int64_t claimAt, int64_t claimedAt, int64_t now) {
    auto &s = *state_;
    if (side < 0 || side != (s.focus || s.tap ? s.side : s.probeSide)) return false;
    s.virtualShown = true;
    s.virtualSide = side;
    s.claimAt = claimedAt ? 0 : (claimAt ? claimAt : now);
    s.lastClaim = claimedAt;
    s.readyAt = claimedAt ? std::max(now + 22'000'000, claimedAt + 35'000'000) : 0;
    return true;
}

void DirectTouch::RememberPinchAim(int side, AimRay ray, int64_t now) {
    state_->pinchAim = ray;
    state_->pinchSide = side;
    state_->pinchAimAt = now;
}

bool DirectTouch::Update(const std::array<TouchFinger, 2> &fingers, const vr::HmdMatrix34_t &head,
                         const std::vector<std::string> &keys, const std::vector<std::string> &discovered,
                         const std::vector<Handle> &observed,
                         int64_t now, bool debug) {
    auto &s = *state_;
    s.probe.reset();
    if (fingers[0].hand || fingers[1].hand || s.focus || s.tap ||
        std::any_of(s.ripples.begin(), s.ripples.end(), [now](const auto &r) { return r.at && now - r.at < kTouchRippleNs; })) {
        s.space = TrackingSpace::Read(head);
        s.Refresh(keys, discovered, observed, now);
    } else s.surfaces.clear();

    const bool nativeDashboard = vr::VROverlay()->IsDashboardVisible() &&
        std::none_of(s.surfaces.begin(), s.surfaces.end(), [](const Surface &panel) { return panel.dashboard; });
    const bool primary = nativeDashboard && (s.lastProbe || s.pinchAim) && s.PrimaryPointer();
    std::array<TouchContact, 2> contacts{};
    for (int i = 0; i < 2; ++i) {
        const auto &f = fingers[i];
        auto &hand = s.hands[i];
        auto &confirmed = s.confirmed[i];
        const auto previous = hand.Panel();
        std::optional<TouchPoint> best;
        double score = 0.26;
        if (f.hand) for (const auto &surface : s.surfaces) {
            if (surface.handle == s.cursors[0] || surface.handle == s.cursors[1]) continue;
            if (hand.Down() && previous && surface.handle != previous) continue;
            const auto point = surface.Probe(f.tip, s.space);
            if (!point) continue;
            const double distance = std::abs(point->gap) + (point->Inside() ? 0.0 : 0.045) -
                                    (surface.hovered ? 0.023 : 0.0) - (surface.handle == previous ? 0.009 : 0.0);
            if (distance < score) { score = distance; best = point; }
        }
        if (f.hand && primary) {
            std::optional<TouchPoint> cursor;
            if (s.virtualShown && s.virtualSide == i && s.lastProbe && now - s.lastProbeAt <= 85'000'000)
                cursor = s.CursorPoint(*s.lastProbe, f.tip, true);
            else if (s.pinchSide == i && s.pinchAim && now - s.pinchAimAt <= 85'000'000)
                cursor = s.CursorPoint(*s.pinchAim, f.tip, false);
            if (cursor && (!hand.Down() || previous == cursor->panel) &&
                (!best || previous == cursor->panel || std::abs(cursor->gap) + 0.02 < std::abs(best->gap))) best = cursor;
        }
        const bool recentHit = f.hand && confirmed.hand == f.hand && now - confirmed.sample < 120'000'000 &&
            s.Find(confirmed.point.panel);
        if (best && best->hit && best->Inside()) {
            if (f.sample > confirmed.sample || f.hand != confirmed.hand) confirmed = {*best, f.sample, f.hand};
        } else if (recentHit && (!best || best->panel == confirmed.point.panel)) {
            if (const auto continuation = ContinueTouchPlane(confirmed.point, f.tip, 0.04)) best = continuation;
        }
        if (!best && f.hand && hand.Down() && s.tap && s.side == i && s.tap->worldOnly && s.Find(s.tap->panel)) {
            // Keep the verified target during a swipe even when the native cursor stays at the press point.
            best = ContinueTouchPlane(*s.tap, f.tip, 0.24);
        }
        const bool near = best && best->Inside() && (best->hit ?
            NearTouchSurface(f.tip, best->hit->origin, best->hit->direction) : best->gap >= -0.045 && best->gap <= 0.10);
        if (nativeDashboard && f.hand && f.pointing && near && (!s.probe || s.virtualSide == i)) {
            const V direction = f.tip - Position(head);
            const auto range = Length(direction);
            const V forward = Axis(head, 2) * -1;
            if (range > 0.24 && Dot(direction, forward) > range * 0.68) {
                const auto aim = direction * (1 / range);
                s.probe = AimRay{f.tip - aim * 0.16, aim};
                s.probeSide = i;
            }
        }
        contacts[i] = hand.Step(f.hand, f.sample, now, best);
    }
    if (s.tap && contacts[s.side].tap && !s.nextTap) {
        s.nextTap = contacts[s.side].tap;
        s.nextTapAt = now;
        s.nextTapTip = fingers[s.side].tip;
        s.nextTapSample = fingers[s.side].sample;
    }
    if (!s.tap) {
        s.side = contacts[0].tap ? 0 : contacts[1].tap ? 1 :
            s.side >= 0 && contacts[s.side].hover ? s.side :
            contacts[0].hover && (!contacts[1].hover || std::abs(contacts[0].hover->gap) < std::abs(contacts[1].hover->gap)) ? 0 :
            contacts[1].hover ? 1 : -1;
        if (s.side >= 0 && contacts[s.side].tap) {
            s.tap = contacts[s.side].tap;
            s.tapAt = now;
            s.swipe.Begin(*s.tap, fingers[s.side].tip, fingers[s.side].sample);
        }
    }
    s.focus = s.side >= 0 ? contacts[s.side].hover : std::nullopt;
    s.held = s.tap && !s.nextTap && s.side >= 0 && contacts[s.side].down;
    if (s.held && !s.delivered && contacts[s.side].motion) {
        const auto *panel = s.Find(s.tap->panel);
        if (panel && !panel->dashboard)
            s.swipe.Move(*contacts[s.side].motion, fingers[s.side].tip, fingers[s.side].sample);
    }
    if (s.tap && (!s.focus || s.focus->panel != s.tap->panel || !s.delivered || !s.held)) s.focus = s.tap;
    if (s.focus && !s.Find(s.focus->panel)) s.focus.reset();
    if (debug && now >= s.nextReport) {
        s.nextReport = now + 900'000'000;
        std::fprintf(stderr, "fh-input touch: panels=%zu hand=%d panel=%llu gap=%+.3fm queued=%d pressed=%d\n",
                     s.surfaces.size(), s.side, (unsigned long long)(s.focus ? s.focus->panel : 0),
                     s.focus ? s.focus->gap : 99.0, int(bool(s.tap)), int(s.delivered));
    }
    return bool(s.focus) || bool(s.tap) || bool(s.probe);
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
    if ((!surface || !marker) && s.probe && !s.tap) {
        s.DriveVirtual(fd, s.probeSide, *s.probe, now, true);
        s.lastProbe = s.probe;
        s.lastProbeAt = now;
        return;
    }
    if (!surface || !marker || (s.tap && !s.delivered && !s.swipe.Scrolling() && now - s.tapAt > 650'000'000)) {
        s.Release(fd);
        s.HideVirtual(fd);
        if (!surface || (s.tap && now - s.tapAt > 650'000'000)) {
            s.tap.reset();
            s.nextTap.reset();
        }
        return;
    }
    if (!s.delivered) {
        struct stat st{};
        const auto socket = hand_calibration::Runtime() / "dashboard-touch.sock";
        s.dashboard = surface->dashboard && lstat(socket.c_str(), &st) == 0 && S_ISSOCK(st.st_mode);
    }
    if (s.dashboard) s.HideVirtual(fd);
    else {
        const bool cursor = surface->handle == s.cursors[0] || surface->handle == s.cursors[1];
        const bool follow = !s.tap || (s.delivered && s.held && now - s.pressAt >= 45'000'000);
        const bool dashboardVisible = vr::VROverlay()->IsDashboardVisible();
        // Leave room for native subviews drawn in front of the parent panel.
        const double setback = dashboardVisible ? 0.10 : 0.025;
        const AimRay ray = cursor && follow && s.probe && s.probeSide == s.side ? *s.probe :
            AimRay{marker->point + marker->normal * setback, marker->normal * -1};
        s.DriveVirtual(fd, s.side, ray, now, dashboardVisible);
        s.lastProbe = dashboardVisible ? std::optional<AimRay>(ray) : std::nullopt;
        s.lastProbeAt = now;
    }
    const bool virtualReady = s.virtualShown && s.readyAt && now >= s.readyAt &&
        (!vr::VROverlay()->IsDashboardVisible() || s.PrimaryPointer() ||
         vr::VROverlay()->IsHoverTargetOverlay(surface->handle));
    const auto advanceTap = [&] {
        s.tap = s.nextTap;
        s.tapAt = s.nextTapAt;
        s.nextTap.reset();
        s.swipe = {};
        if (s.tap) s.swipe.Begin(*s.tap, s.nextTapTip, s.nextTapSample);
    };
    if (s.tap && s.swipe.Scrolling()) {
        s.Scroll(fd, s.held && virtualReady ? s.swipe.Output(now) : TouchSwipe::Axes{});
        if (!s.held) advanceTap();
        return;
    }
    if (s.tap && !s.delivered) {
        // A short touch clicks on lift. Leave a small window to distinguish a
        // swipe before sending a mouse-down; a stationary hold can still drag.
        const bool clickReady = now - s.tapAt >= 22'000'000 && s.swipe.PressReady(s.held, now - s.tapAt);
        if (s.dashboard ? State::DashboardEvent(fd, *s.tap, dashboard_touch::Phase::Down) :
            (clickReady && virtualReady && Send(fd, "btn trigger 1"))) {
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
            advanceTap();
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
    s.confirmed = {};
    s.ripples = {};
    s.focus.reset();
    s.probe.reset();
    s.pinchAim.reset();
    s.tap.reset();
    s.nextTap.reset();
    s.swipe = {};
    s.side = -1;
}

void DirectTouch::Destroy(int fd) {
    Reset(fd);
    state_->feedback.Destroy();
}

}  // namespace pointer_pose
