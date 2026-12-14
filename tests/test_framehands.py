import importlib.machinery
import importlib.util
import io
from pathlib import Path
import struct
import tempfile
import time
import unittest
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[1]
loader = importlib.machinery.SourceFileLoader("framehands_cli", str(ROOT / "framehands"))
spec = importlib.util.spec_from_loader(loader.name, loader)
cli = importlib.util.module_from_spec(spec)
loader.exec_module(cli)


class FrameHandsTest(unittest.TestCase):
    def test_both_hands_and_stale_data(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(cli, "RUN", Path(tmp)):
            data = bytearray(64 + 2 * 272)
            data[:8] = b"FHHANDS1"
            struct.pack_into("<IIQQQII", data, 8, 2, len(data), 2,
                             time.monotonic_ns(), time.monotonic_ns(), 2, 0)
            struct.pack_into("<I", data, 64 + 4, 0)
            struct.pack_into("<I", data, 64 + 272 + 4, 1)
            path = Path(tmp) / "hands"
            path.write_bytes(data)
            self.assertEqual(cli.hands(), "left, right")
            struct.pack_into("<Q", data, 24, time.monotonic_ns() - 2_000_000_000)
            path.write_bytes(data)
            self.assertEqual(cli.hands(), "hand data stale")

    def test_torn_shared_frame_is_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "hands"
            data = bytearray(64 + 2 * 272)
            data[:8] = b"FHHANDS1"
            struct.pack_into("<Q", data, 16, 3)
            path.write_bytes(data)
            self.assertIsNone(cli.shared(path, b"FHHANDS1", len(data)))

    def test_both_sides_gestures_are_reported(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(cli, "RUN", Path(tmp)):
            data = bytearray(64 + 6 * 64)
            data[:8] = b"FHGEST01"
            struct.pack_into("<IIQQQ", data, 8, 3, len(data), 2,
                             time.monotonic_ns(), time.monotonic_ns())
            struct.pack_into("<IIII", data, 64, 3, 1, 1, 0)
            struct.pack_into("<IIII", data, 128, 3, 2, 1, 0)
            (Path(tmp) / "gestures").write_bytes(data)
            output = io.StringIO()
            with patch("sys.stdout", output):
                self.assertEqual(cli.gestures(), 0)
            self.assertIn("left pinch: held", output.getvalue())
            self.assertIn("right pinch: held", output.getvalue())

    def test_service_selection_is_isolated(self):
        with patch.object(cli, "config", return_value={"TRACKING": "1", "RENDER": "0"}):
            self.assertEqual(cli.selected(), cli.UNITS[:2])
        with patch.object(cli, "config", return_value={"TRACKING": "1", "RENDER": "0", "GESTURE_INPUT": "1"}):
            self.assertEqual(cli.selected(), cli.UNITS[:2] + ("framehands-input.service",))
        with patch.object(cli, "config", return_value={"TRACKING": "1", "RENDER": "0", "HANDS_TOUCH": "1"}):
            self.assertEqual(cli.selected(), cli.UNITS[:2] + ("framehands-input.service",))
        with patch.object(cli, "config", return_value={"TRACKING": "0"}):
            self.assertEqual(cli.selected(), ())

    def test_fresh_install_defaults_to_umetrack_quality_with_tracking_off(self):
        defaults = cli.read_config(ROOT / "config/default.conf")
        self.assertEqual(defaults["HANDS_BACKEND"], "umetrack")
        self.assertEqual(defaults["PERFORMANCE"], "quality")
        with patch.object(cli, "config", return_value=defaults):
            self.assertEqual(cli.selected(), ())
            self.assertEqual(cli.tracker_args(), ("--threads", "4", "--status", "60"))

    def test_performance_presets_keep_their_saved_behaviour(self):
        with patch.object(cli, "config", return_value={"PERFORMANCE": "balanced"}):
            self.assertEqual(cli.tracker_args(), ("--status", "60"))
        with patch.object(cli, "config", return_value={"PERFORMANCE": "power"}):
            self.assertIn("--int8", cli.tracker_args())

    def test_config_write_preserves_unrelated_settings(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(cli, "CONFIG", Path(tmp) / "config"):
            cli.CONFIG.write_text("HANDS_MODEL=stock\nAUTO_START=0\n")
            cli.set_config("AUTO_START", "1")
            self.assertEqual(cli.config(), {"HANDS_MODEL": "stock", "AUTO_START": "1"})

    def test_services_follow_steamvr_without_desktop_dependencies(self):
        for path in (ROOT / "services").glob("*.service"):
            unit = path.read_text().lower()
            self.assertIn("partof=steamvr.service", unit)
            self.assertIn("requisite=steamvr.service", unit)
            self.assertNotIn("frametop", unit)
            self.assertNotIn("desktop", unit)


    def test_dashboard_stays_enabled_when_tracking_is_off(self):
        from types import SimpleNamespace
        actions = []
        def fake_ctl(*args, **_kwargs):
            actions.append(args)
            return SimpleNamespace(returncode=0, stderr="")
        with patch.object(cli, "config", return_value={"TRACKING": "0", "AUTO_START": "0"}),              patch.object(cli, "ctl", side_effect=fake_ctl):
            cli.sync_enabled()
        self.assertIn(("enable", cli.DASHBOARD_UNIT), actions)
        self.assertTrue(any(cmd == "disable" and cli.UNITS[1] in units for cmd, *units in actions))


    def test_dashboard_is_registered_but_not_autolaunched(self):
        service = (ROOT / "services/framehands-dashboard.service").read_text()
        self.assertIn("Type=oneshot", service)
        self.assertIn("ExecStart=@ROOT@/framehands register-dashboard", service)
        self.assertNotIn("ExecStart=@ROOT@/framehands run-dashboard\n", service)
        self.assertIn("register-dashboard", (ROOT / "framehands").read_text())

    def test_dashboard_can_be_closed_without_disabling_tracking(self):
        cpp = (ROOT / "dashboard/framehands-dashboard.cpp").read_text()
        self.assertIn("vr::VREvent_OverlayClosed", cpp)
        self.assertIn("vr::VREvent_OverlayHidden && wasActive", cpp)
        self.assertIn("ShowDashboard(\"framehands.dashboard\")", cpp)
        self.assertIn("running = false", cpp)


if __name__ == "__main__":
    unittest.main()
