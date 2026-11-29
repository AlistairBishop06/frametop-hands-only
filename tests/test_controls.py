import importlib.machinery
import importlib.util
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[1]
loader = importlib.machinery.SourceFileLoader("framehands_controls_cli", str(ROOT / "framehands"))
spec = importlib.util.spec_from_loader(loader.name, loader)
cli = importlib.util.module_from_spec(spec)
loader.exec_module(cli)

class ControlTests(unittest.TestCase):
    def test_gaze_source_is_saved_without_restarting_input(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(cli, "CONFIG", Path(temp) / "config"), \
             patch.object(cli, "RUN", Path(temp) / "run"), patch.object(cli, "ctl") as ctl:
            self.assertEqual(cli.main(["gaze-source", "head"]), 0)
            self.assertEqual(cli.config()["HANDS_GAZE_SOURCE"], "head")
            self.assertEqual(cli.main(["gaze-source", "eyes"]), 0)
            self.assertEqual(cli.main(["gaze-source", "invalid"]), 1)
            self.assertEqual(cli.config()["HANDS_GAZE_SOURCE"], "eyes")
            ctl.assert_not_called()

    def test_advanced_preview_can_cancel_reset_save_and_discard_on_close(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(cli, "CONFIG", Path(temp) / "config"), \
             patch.object(cli, "RUN", Path(temp) / "run"), patch.object(cli, "active", return_value=True), \
             patch.object(cli, "GAME_PAUSE", Path(temp) / "paused"), patch.object(cli, "ctl") as ctl, \
             patch.object(cli.signal, "signal"), patch.object(cli.sys, "stdout", new_callable=io.StringIO) as replies:
            saved = "# keep this comment\nHANDS_PINCH_BEGIN=0.021\nHANDS_VIEW_COLOUR=blue\n"
            cli.CONFIG.write_text(saved)

            def commands():
                yield "preview\tHANDS_PINCH_BEGIN\t0.032\n"
                self.assertEqual(cli.config()["HANDS_PINCH_BEGIN"], "0.032")
                self.assertEqual(cli.CONFIG.read_text(), saved)
                ctl.assert_called_with("try-restart", cli.UNITS[1], check=True)
                yield "preview\tHANDS_PINCH_BEGIN\t0.5\n"
                self.assertEqual(cli.config()["HANDS_PINCH_BEGIN"], "0.032")
                yield "cancel\n"
                self.assertEqual(cli.CONFIG.read_text(), saved)
                self.assertEqual(cli.config()["HANDS_PINCH_BEGIN"], "0.021")
                yield "reset\n"
                self.assertEqual(cli.config()["HANDS_PINCH_BEGIN"], "0.025")
                self.assertEqual(cli.config()["HANDS_VIEW_COLOUR"], "blue")
                self.assertEqual(cli.CONFIG.read_text(), saved)
                yield "save\n"
                self.assertEqual(cli.read_config(cli.CONFIG)["HANDS_PINCH_BEGIN"], "0.025")
                self.assertIn("# keep this comment", cli.CONFIG.read_text())
                yield "preview\tHANDS_PINCH_BEGIN\t0.03\n"
                self.assertEqual(cli.config()["HANDS_PINCH_BEGIN"], "0.03")

            with patch.object(cli.sys, "stdin", commands()):
                cli.advanced_session()
            self.assertEqual(cli.config()["HANDS_PINCH_BEGIN"], "0.025")
            self.assertFalse((cli.RUN / "advanced-preview").exists())
            self.assertIn("error\tHANDS_PINCH_BEGIN", replies.getvalue())

    def test_advanced_preview_never_restarts_game_paused_services(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(cli, "GAME_PAUSE", Path(temp) / "game-paused"), \
             patch.object(cli, "active", return_value=True), patch.object(cli, "ctl") as ctl:
            cli.GAME_PAUSE.touch()
            cli.refresh_advanced_services({"HANDS_CAMERAS", "DEBUG"}, cli.advanced_options())
            ctl.assert_not_called()

    def test_advanced_preview_recovers_from_a_failed_service_reload(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(cli, "CONFIG", Path(temp) / "config"), \
             patch.object(cli, "RUN", Path(temp) / "run"), patch.object(cli.signal, "signal"), \
             patch.object(cli.sys, "stdout", new_callable=io.StringIO) as replies:
            cli.CONFIG.write_text("PERFORMANCE=balanced\n")
            seen = []

            def reload_services(changed, _options):
                if not changed:
                    return
                self.assertEqual(changed, {"PERFORMANCE"})
                seen.append(cli.config()["PERFORMANCE"])
                if len(seen) == 1:
                    raise RuntimeError("tracker reload failed")

            with patch.object(cli, "refresh_advanced_services", side_effect=reload_services), \
                 patch.object(cli.sys, "stdin", io.StringIO("preview\tPERFORMANCE\tquality\n")):
                cli.advanced_session()
            self.assertEqual(seen, ["quality", "balanced"])
            self.assertEqual(cli.CONFIG.read_text(), "PERFORMANCE=balanced\n")
            self.assertFalse((cli.RUN / "advanced-preview").exists())
            self.assertIn("error\ttracker reload failed", replies.getvalue())

    def test_eye_gaze_binds_to_the_frame_headset(self):
        directory = ROOT / "pointer/actions"
        manifest = json.loads((directory / "eye-gaze.json").read_text())
        [action] = manifest["actions"]
        [action_set] = manifest["action_sets"]
        [default_binding] = manifest["default_bindings"]
        binding = json.loads((directory / default_binding["binding_url"]).read_text())
        self.assertEqual(action["type"], "eyetracking")
        self.assertEqual(default_binding["controller_type"], "frame_hmd")
        self.assertEqual(binding["controller_type"], "frame_hmd")
        self.assertEqual(
            binding["bindings"][action_set["name"]]["eyetracking"],
            [{"path": "/user/head/eyetracking", "output": action["name"]}],
        )

    def test_game_pause_stops_stack_and_resume_restores_selected_services(self):
        commands = []
        def fake_ctl(*args, **_kwargs):
            commands.append(args)
            return SimpleNamespace(returncode=0, stderr="")
        with tempfile.TemporaryDirectory() as tmp, patch.object(cli, "CONFIG", Path(tmp)/"config"), \
             patch.object(cli, "RUN", Path(tmp)/"run"), patch.object(cli, "GAME_PAUSE", Path(tmp)/"run/game-paused"), \
             patch.object(cli, "ctl", side_effect=fake_ctl), patch.object(cli, "active", return_value=True):
            cli.CONFIG.write_text("TRACKING=1\nAUTO_START=1\nRENDER=0\nGESTURE_INPUT=1\n")
            self.assertEqual(cli.main(["game-pause"]), 0)
            self.assertTrue(cli.GAME_PAUSE.exists())
            self.assertIn(("stop", *reversed(cli.UNITS)), commands)
            commands.clear()
            self.assertEqual(cli.main(["touch-on"]), 0)
            self.assertFalse(any(c[0] == "start" and cli.UNITS[3] in c for c in commands))
            commands.clear()
            self.assertEqual(cli.main(["game-resume"]), 0)
            self.assertFalse(cli.GAME_PAUSE.exists())
            self.assertIn(("start", *cli.selected()), commands)
            self.assertNotIn(cli.UNITS[2], cli.selected())

    def test_game_toggle_runs_monitor_and_disable_resumes(self):
        commands = []
        def fake_ctl(*args, **_kwargs):
            commands.append(args)
            return SimpleNamespace(returncode=0, stderr="")
        with tempfile.TemporaryDirectory() as tmp, patch.object(cli, "CONFIG", Path(tmp)/"config"), \
             patch.object(cli, "RUN", Path(tmp)/"run"), patch.object(cli, "GAME_PAUSE", Path(tmp)/"run/game-paused"), \
             patch.object(cli, "ctl", side_effect=fake_ctl), patch.object(cli, "active", return_value=True):
            self.assertEqual(cli.main(["games-on"]), 0)
            self.assertEqual(cli.config()["PAUSE_IN_GAMES"], "1")
            self.assertIn(("enable", cli.GAME_MONITOR_UNIT), commands)
            self.assertIn(("start", cli.GAME_MONITOR_UNIT), commands)
            cli.GAME_PAUSE.parent.mkdir()
            cli.GAME_PAUSE.touch()
            commands.clear()
            self.assertEqual(cli.main(["games-off"]), 0)
            self.assertFalse(cli.GAME_PAUSE.exists())
            self.assertIn(("stop", cli.GAME_MONITOR_UNIT), commands)
            self.assertIn(("start", *cli.selected()), commands)

    def test_touch_and_smoothness_persist(self):
        commands = []
        def fake_ctl(*args, **_kwargs):
            commands.append(args)
            return SimpleNamespace(returncode=0, stderr="")
        with tempfile.TemporaryDirectory() as tmp, patch.object(cli, "CONFIG", Path(tmp)/"config"), \
             patch.object(cli, "ctl", side_effect=fake_ctl), patch.object(cli, "active", return_value=True):
            self.assertEqual(cli.main(["touch-on"]), 0)
            self.assertIn(("enable", cli.UNITS[3]), commands)
            self.assertIn(("start", cli.UNITS[3]), commands)
            self.assertEqual(cli.main(["smoothness", "95"]), 0)
            self.assertEqual(cli.config()["HANDS_TOUCH"], "1")
            self.assertEqual(cli.config()["HANDS_SMOOTHNESS"], "95")
            commands.clear()
            self.assertEqual(cli.main(["touch-off"]), 0)
            self.assertIn(("disable", cli.UNITS[3]), commands)
            self.assertIn(("stop", cli.UNITS[3]), commands)
            self.assertEqual(cli.config()["HANDS_TOUCH"], "0")
            self.assertEqual(cli.main(["smoothness", "101"]), 1)
            self.assertEqual(cli.config()["HANDS_SMOOTHNESS"], "95")

    def test_hand_colour_presets_persist_and_reject_unknown_values(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(cli, "CONFIG", Path(tmp)/"config"):
            for name in ("red", "orange", "yellow", "green", "blue", "purple", "black", "white"):
                self.assertEqual(cli.main(["colour", name]), 0)
                self.assertEqual(cli.config()["HANDS_VIEW_COLOUR"], name)
            self.assertEqual(cli.main(["colour", "ultraviolet"]), 1)
            self.assertEqual(cli.config()["HANDS_VIEW_COLOUR"], "white")

    def test_touch_off_keeps_gesture_input_running(self):
        commands = []
        def fake_ctl(*args, **_kwargs):
            commands.append(args)
            return SimpleNamespace(returncode=0, stderr="")
        with tempfile.TemporaryDirectory() as tmp, patch.object(cli, "CONFIG", Path(tmp)/"config"), \
             patch.object(cli, "ctl", side_effect=fake_ctl), patch.object(cli, "active", return_value=True):
            cli.CONFIG.write_text("GESTURE_INPUT=1\nHANDS_TOUCH=1\n")
            self.assertEqual(cli.main(["touch-off"]), 0)
            self.assertIn(("enable", cli.UNITS[3]), commands)
            self.assertIn(("start", cli.UNITS[3]), commands)
            self.assertNotIn(("stop", cli.UNITS[3]), commands)

    def test_interaction_mode_enables_input_and_preserves_game_pause(self):
        commands = []
        def fake_ctl(*args, **_kwargs):
            commands.append(args)
            return SimpleNamespace(returncode=0, stderr="")
        with tempfile.TemporaryDirectory() as tmp, patch.object(cli, "CONFIG", Path(tmp)/"config"), \
             patch.object(cli, "GAME_PAUSE", Path(tmp)/"game-paused"), \
             patch.object(cli, "ctl", side_effect=fake_ctl), patch.object(cli, "active", return_value=True):
            cli.CONFIG.write_text("TRACKING=1\nGESTURE_INPUT=0\nHANDS_TOUCH=1\n")
            for mode in ("aim", "touch", "gaze"):
                commands.clear()
                self.assertEqual(cli.main(["interaction-mode", mode]), 0)
                self.assertEqual(cli.config()["HANDS_INTERACTION_MODE"], mode)
                self.assertIn(cli.UNITS[3], cli.selected())
                self.assertIn(("start", cli.UNITS[3]), commands)
                self.assertFalse(any(command[0] in ("restart", "stop") for command in commands))
            self.assertEqual(cli.main(["interaction-mode", "unknown"]), 1)
            self.assertEqual(cli.config()["HANDS_INTERACTION_MODE"], "gaze")
            self.assertEqual(cli.main(["touch-off"]), 0)
            self.assertEqual(cli.config()["HANDS_INTERACTION_MODE"], "aim")

            cli.GAME_PAUSE.touch()
            commands.clear()
            self.assertEqual(cli.main(["interaction-mode", "gaze"]), 0)
            self.assertFalse(any(command[0] == "start" for command in commands))

    def test_two_fist_menu_setting_and_service(self):
        commands = []
        def fake_ctl(*args, **_kwargs):
            commands.append(args)
            return SimpleNamespace(returncode=0, stderr="")
        with tempfile.TemporaryDirectory() as tmp, patch.object(cli, "CONFIG", Path(tmp)/"config"), \
             patch.object(cli, "GAME_PAUSE", Path(tmp)/"game-paused"), \
             patch.object(cli, "ctl", side_effect=fake_ctl), patch.object(cli, "active", return_value=True):
            self.assertNotIn(cli.UNITS[3], cli.selected())
            self.assertEqual(cli.main(["two-fist-menu", "on"]), 0)
            self.assertEqual(cli.config()["HANDS_TWO_FIST_MENU"], "1")
            self.assertIn(("start", cli.UNITS[3]), commands)
            self.assertEqual(cli.main(["two-fist-menu", "off"]), 0)
            self.assertNotIn(cli.UNITS[3], cli.selected())
            self.assertIn(("stop", cli.UNITS[3]), commands)
            self.assertEqual(cli.main(["two-fist-menu", "invalid"]), 1)
            self.assertEqual(cli.config()["HANDS_TWO_FIST_MENU"], "0")
            commands.clear()
            cli.GAME_PAUSE.touch()
            self.assertEqual(cli.main(["two-fist-menu", "on"]), 0)
            self.assertFalse(any(c[0] == "start" for c in commands))

    def test_visuals_toggle_only_starts_and_stops_the_view(self):
        commands = []
        def fake_ctl(*args, **_kwargs):
            commands.append(args)
            return SimpleNamespace(returncode=0, stderr="")
        with tempfile.TemporaryDirectory() as tmp, patch.object(cli, "CONFIG", Path(tmp)/"config"), \
             patch.object(cli, "ctl", side_effect=fake_ctl), patch.object(cli, "active", return_value=True):
            cli.CONFIG.write_text("TRACKING=1\nGESTURE_INPUT=1\nRENDER=1\n")
            self.assertEqual(cli.main(["visuals-off"]), 0)
            self.assertEqual(cli.config()["RENDER"], "0")
            self.assertIn(("stop", cli.UNITS[2]), commands)
            self.assertNotIn(("stop", cli.UNITS[1]), commands)
            self.assertNotIn(("stop", cli.UNITS[3]), commands)
            commands.clear()
            self.assertEqual(cli.main(["visuals-on"]), 0)
            self.assertEqual(cli.config()["RENDER"], "1")
            self.assertIn(("start", cli.UNITS[2]), commands)

    def test_click_is_not_also_bound_to_switch_laser_hand(self):
        path = ROOT / "pointer/driver/fh_pointer/resources/input/fh_pointer_vrcompositor.json"
        bindings = json.loads(path.read_text())["bindings"]
        secondary = bindings["/actions/lasermouse_secondary"]["sources"]
        self.assertFalse(any(source["path"].endswith("/trigger") for source in secondary))

    def test_grab_lock_and_regular_click_use_separate_inputs(self):
        directory = ROOT / "pointer/driver/fh_pointer/resources/input"
        profile = json.loads((directory / "fh_pointer_profile.json").read_text())
        self.assertTrue(profile["input_source"]["/input/grab_lock"]["click"])
        bindings = json.loads((directory / "fh_pointer_vrcompositor.json").read_text())["bindings"]
        laser = bindings["/actions/lasermouse"]["sources"]
        for role in ("/user/hand/left", "/user/hand/right", "/user/treadmill"):
            with self.subTest(role=role):
                for source, action in (("grab_lock", "LockMousePosition"), ("trigger", "leftclick")):
                    outputs = [entry["inputs"]["click"]["output"] for entry in laser
                               if entry["path"] == f"{role}/input/{source}"]
                    self.assertEqual(outputs, [f"/actions/lasermouse/in/{action}"])

    def test_compositor_aim_uses_laser_tip_pose(self):
        directory = ROOT / "pointer/driver/fh_pointer/resources/input"
        profile = json.loads((directory / "fh_pointer_profile.json").read_text())
        self.assertEqual(profile["input_source"]["/pose/tip"]["type"], "pose")
        bindings = json.loads((directory / "fh_pointer_vrcompositor.json").read_text())["bindings"]
        poses = bindings["/actions/lasermouse"]["poses"]
        self.assertEqual({entry["path"] for entry in poses
                          if entry["output"] == "/actions/lasermouse/in/Pointer"},
                         {f"{role}/pose/tip" for role in
                          ("/user/hand/left", "/user/hand/right", "/user/treadmill")})

    def test_watchdog_is_only_enabled_when_tracking_is_autostarted(self):
        from types import SimpleNamespace
        commands=[]
        def fake_ctl(*a,**_):
            commands.append(a)
            return SimpleNamespace(returncode=0,stderr="")
        with patch.object(cli,"ctl", side_effect=fake_ctl):
            with patch.object(cli,"config",return_value={"AUTO_START":"1","TRACKING":"1","AUTO_RECOVER":"1"}):
                cli.sync_enabled()
                self.assertIn(("enable",cli.WATCHDOG_UNIT),commands)
            commands.clear()
            with patch.object(cli,"config",return_value={"AUTO_START":"0","TRACKING":"1","AUTO_RECOVER":"1"}):
                cli.sync_enabled()
                self.assertIn(("disable",cli.WATCHDOG_UNIT),commands)

if __name__ == "__main__": unittest.main()
