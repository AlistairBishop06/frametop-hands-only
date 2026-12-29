import importlib.machinery
import importlib.util
import io
import json
from pathlib import Path
import struct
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
    def test_hand_model_gallery_matches_presets_and_saves_without_restarting(self):
        models = [line.split("\t", 1)[0] for line in (ROOT / "config/hand-models.tsv").read_text().splitlines()]
        self.assertEqual(len(models), len(set(models)))
        self.assertEqual(set(models), {
            "asset", "babylon", "mrtk3", "godot", "mrtk2", "robot", "capsules", "valve",
            "ultraleap", "oculus", "sharpa", "wireframe", "neon", "fingerless", "golf",
        })
        previews = (ROOT / "dashboard/assets/hand-model-previews.rgb").read_bytes()
        tile_size = 160 * 150 * 3
        self.assertEqual(len(previews), len(models) * tile_size)
        for index in range(len(models)):
            tile = previews[index * tile_size:(index + 1) * tile_size]
            self.assertGreater(len(set(tile)), 24)
        self.assertNotIn("HANDS_VIEW_MODEL", cli.advanced_options())
        with tempfile.TemporaryDirectory() as temp, patch.object(cli, "CONFIG", Path(temp) / "config"), \
             patch.object(cli, "RUN", Path(temp) / "run"), patch.object(cli, "ctl") as ctl:
            for model in models:
                self.assertEqual(cli.main(["hand-model", model]), 0)
                self.assertEqual(cli.config()["HANDS_VIEW_MODEL"], model)
            self.assertEqual(cli.main(["hand-model", "unknown"]), 1)
            self.assertEqual(cli.config()["HANDS_VIEW_MODEL"], models[-1])
            ctl.assert_not_called()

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
             patch.object(cli, "wait_for_preview_reload"), \
             patch.object(cli.signal, "signal"), patch.object(cli.sys, "stdout", new_callable=io.StringIO) as replies:
            saved = "# keep this comment\nHANDS_PINCH_BEGIN=0.021\nHANDS_VIEW_COLOUR=blue\n"
            cli.CONFIG.write_text(saved)

            def commands():
                yield "preview\tHANDS_PINCH_BEGIN\t0.032\n"
                self.assertEqual(cli.config()["HANDS_PINCH_BEGIN"], "0.032")
                self.assertEqual(cli.CONFIG.read_text(), saved)
                ctl.assert_not_called()
                yield "preview\tHANDS_VIEW_STYLE\tsolid\n"
                self.assertEqual(cli.config()["HANDS_VIEW_STYLE"], "solid")
                ctl.assert_not_called()
                yield "preview\tHANDS_PINCH_BEGIN\t0.5\n"
                self.assertEqual(cli.config()["HANDS_PINCH_BEGIN"], "0.032")
                yield "preview\tHANDS_AIM_STYLE\tpoint\n"
                self.assertEqual(cli.config()["HANDS_AIM_STYLE"], "point")
                self.assertEqual(cli.CONFIG.read_text(), saved)
                ctl.assert_not_called()
                yield "cancel\n"
                self.assertEqual(cli.CONFIG.read_text(), saved)
                self.assertEqual(cli.config()["HANDS_PINCH_BEGIN"], "0.021")
                self.assertNotIn("HANDS_AIM_STYLE", cli.config())
                yield "reset\n"
                self.assertEqual(cli.config()["HANDS_PINCH_BEGIN"], "0.025")
                self.assertEqual(cli.advanced_options()["HANDS_AIM_STYLE"][0], "move")
                self.assertEqual(cli.config()["HANDS_VIEW_COLOUR"], "blue")
                self.assertEqual(cli.CONFIG.read_text(), saved)
                yield "preview\tHANDS_AIM_STYLE\tpoint\n"
                yield "save\n"
                self.assertEqual(cli.read_config(cli.CONFIG)["HANDS_PINCH_BEGIN"], "0.025")
                self.assertEqual(cli.read_config(cli.CONFIG)["HANDS_AIM_STYLE"], "point")
                self.assertIn("# keep this comment", cli.CONFIG.read_text())
                yield "reset\n"
                self.assertEqual(cli.config()["HANDS_AIM_STYLE"], "move")
                yield "preview\tHANDS_PINCH_BEGIN\t0.03\n"
                self.assertEqual(cli.config()["HANDS_PINCH_BEGIN"], "0.03")

            with patch.object(cli.sys, "stdin", commands()):
                cli.advanced_session()
            self.assertEqual(cli.config()["HANDS_PINCH_BEGIN"], "0.025")
            self.assertEqual(cli.config()["HANDS_AIM_STYLE"], "point")
            self.assertFalse((cli.RUN / "advanced-preview").exists())
            self.assertIn("error\tHANDS_PINCH_BEGIN", replies.getvalue())

    def test_advanced_preview_never_restarts_game_paused_services(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(cli, "GAME_PAUSE", Path(temp) / "game-paused"), \
             patch.object(cli, "active", return_value=True), patch.object(cli, "ctl") as ctl:
            cli.GAME_PAUSE.touch()
            cli.refresh_advanced_services({"HANDS_CAMERAS", "DEBUG"}, cli.advanced_options())
            ctl.assert_not_called()

    def test_tracking_rate_previews_and_saves_without_restarting(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(cli, "CONFIG", Path(temp) / "config"), \
             patch.object(cli, "RUN", Path(temp) / "run"), patch.object(cli, "active", return_value=True), \
             patch.object(cli, "ctl") as ctl, patch.object(cli.signal, "signal"), \
             patch.object(cli.sys, "stdout", new_callable=io.StringIO) as output:
            self.assertEqual(cli.advanced_options()["HANDS_TRACKING_HZ"][0], "30")

            def commands():
                yield "preview\tHANDS_TRACKING_HZ\t0\n"
                yield "preview\tHANDS_TRACKING_HZ\t60\n"
                self.assertEqual(cli.config()["HANDS_TRACKING_HZ"], "60")
                self.assertFalse(cli.CONFIG.exists())
                yield "preview\tHANDS_TRACKING_HZ\t144\n"
                self.assertEqual(cli.config()["HANDS_TRACKING_HZ"], "60")
                yield "save\n"
                yield "preview\tHANDS_TRACKING_HZ\t20\n"
                self.assertEqual(cli.config()["HANDS_TRACKING_HZ"], "20")
                yield "cancel\n"

            with patch.object(cli.sys, "stdin", commands()):
                cli.advanced_session()
            self.assertEqual(cli.config()["HANDS_TRACKING_HZ"], "60")
            self.assertIn("error\tHANDS_TRACKING_HZ", output.getvalue())
            ctl.assert_not_called()

    def test_quick_menu_hand_previews_and_saves_without_restarting(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(cli, "CONFIG", Path(temp) / "config"), \
             patch.object(cli, "RUN", Path(temp) / "run"), patch.object(cli, "active", return_value=True), \
             patch.object(cli, "ctl") as ctl, patch.object(cli.signal, "signal"), \
             patch.object(cli.sys, "stdout", new_callable=io.StringIO) as output:
            key = "HANDS_QUICK_MENU_HAND"
            self.assertEqual(cli.advanced_options()[key][0], "right")

            def commands():
                yield f"preview\t{key}\tleft\n"
                self.assertEqual(cli.config()[key], "left")
                self.assertFalse(cli.CONFIG.exists())
                yield f"preview\t{key}\tboth\n"
                self.assertEqual(cli.config()[key], "left")
                yield "save\n"
                yield "reset\n"
                self.assertEqual(cli.config()[key], "right")
                yield "cancel\n"

            with patch.object(cli.sys, "stdin", commands()):
                cli.advanced_session()
            self.assertEqual(cli.config()[key], "left")
            self.assertIn(f"error\t{key}", output.getvalue())
            ctl.assert_not_called()

    def test_preview_batch_reloads_each_affected_service_once(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(cli, "CONFIG", Path(temp) / "config"), \
             patch.object(cli, "RUN", Path(temp) / "run"), patch.object(cli, "GAME_PAUSE", Path(temp) / "paused"), \
             patch.object(cli, "active", return_value=True), patch.object(cli, "ctl") as ctl, \
             patch.object(cli, "wait_for_preview_reload") as wait, patch.object(cli.signal, "signal"), \
             patch.object(cli.sys, "stdout", new_callable=io.StringIO):
            def commands():
                yield "preview\tHANDS_PINCH_BEGIN\t0.031\tPERFORMANCE\tbalanced\tHANDS_VIEW_STYLE\tsolid\n"
                self.assertEqual(cli.config()["HANDS_PINCH_BEGIN"], "0.031")
                self.assertFalse(cli.CONFIG.exists())
                yield "save\n"

            with patch.object(cli.sys, "stdin", commands()):
                cli.advanced_session()
            wait.assert_called_once()
            restarts = [call.args for call in ctl.call_args_list if call.args[0] == "try-restart"]
            self.assertEqual(restarts, [("try-restart", cli.UNITS[1])])
            self.assertEqual(cli.read_config(cli.CONFIG)["PERFORMANCE"], "balanced")

    def test_preview_reload_leaves_time_between_sessions(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(cli, "RUN", Path(temp)), \
             patch.object(cli.time, "monotonic", side_effect=[101.5, 103.0]), patch.object(cli.time, "sleep") as sleep:
            stamp = cli.RUN / "advanced-reload"
            stamp.write_text("100")
            cli.wait_for_preview_reload()
            sleep.assert_called_once_with(1.5)
            self.assertEqual(stamp.read_text(), "103.0")

    def test_preview_recovers_relevant_start_limited_unit_once(self):
        tracker, view = cli.UNITS[1:3]
        for restart_failed in (False, True):
            with self.subTest(restart_failed=restart_failed), tempfile.TemporaryDirectory() as temp, \
                 patch.object(cli, "GAME_PAUSE", Path(temp) / "paused"), patch.object(cli, "active", return_value=True), \
                 patch.object(cli, "config", return_value={}), patch.object(cli, "wait_for_preview_reload"):
                def fake_ctl(*args, **_kwargs):
                    if args[0] == "try-restart" and restart_failed:
                        raise cli.subprocess.CalledProcessError(1, args)
                    return SimpleNamespace(stdout="start-limit-hit\n" if args[0] == "show" and args[-1] == tracker else "")

                with patch.object(cli, "ctl", side_effect=fake_ctl) as ctl:
                    cli.refresh_advanced_services({"DEBUG"}, cli.advanced_options())
                self.assertEqual(ctl.call_args_list[-5].args, ("show", "--property=Result", "--value", cli.UNITS[0]))
                self.assertEqual(ctl.call_args_list[-4].args, ("show", "--property=Result", "--value", tracker))
                self.assertEqual(ctl.call_args_list[-3].args, ("show", "--property=Result", "--value", view))
                self.assertEqual(ctl.call_args_list[-2].args, ("reset-failed", tracker))
                self.assertEqual(ctl.call_args_list[-1].args, ("start", tracker))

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
             patch.object(cli, "ctl", side_effect=fake_ctl), patch.object(cli, "active", return_value=True), \
             patch.object(cli, "enabled", side_effect=[False, True]):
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
             patch.object(cli, "ctl", side_effect=fake_ctl), patch.object(cli, "enabled", side_effect=[False, True]), \
             patch.object(cli, "active", side_effect=lambda unit: unit == "steamvr.service"):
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
            self.assertEqual(commands, [("is-enabled", "--quiet", cli.UNITS[3])])

    def test_interaction_mode_enables_input_and_preserves_game_pause(self):
        commands = []
        running = {"steamvr.service"}
        def fake_ctl(*args, **_kwargs):
            commands.append(args)
            if args[0] == "start":
                running.update(args[1:])
            return SimpleNamespace(returncode=0, stderr="")
        with tempfile.TemporaryDirectory() as tmp, patch.object(cli, "CONFIG", Path(tmp)/"config"), \
             patch.object(cli, "GAME_PAUSE", Path(tmp)/"game-paused"), \
             patch.object(cli, "ctl", side_effect=fake_ctl), patch.object(cli, "active", side_effect=running.__contains__):
            cli.CONFIG.write_text("TRACKING=1\nGESTURE_INPUT=0\nHANDS_TOUCH=1\n")
            for mode in ("aim", "touch", "gaze"):
                commands.clear()
                self.assertEqual(cli.main(["interaction-mode", mode]), 0)
                self.assertEqual(cli.config()["HANDS_INTERACTION_MODE"], mode)
                self.assertIn(cli.UNITS[3], cli.selected())
                expected = [("is-enabled", "--quiet", cli.UNITS[3])]
                if mode == "aim":
                    expected.append(("start", cli.UNITS[3]))
                self.assertEqual(commands, expected)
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
             patch.object(cli, "ctl", side_effect=fake_ctl), \
             patch.object(cli, "active", side_effect=lambda unit: unit == "steamvr.service"):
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

    def test_quick_menu_options_save_without_restarting_input(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(cli, "CONFIG", Path(tmp) / "config"), \
             patch.object(cli, "ctl") as ctl:
            self.assertEqual(cli.main(["quick-menu-items", "overlay,colour,model"]), 0)
            self.assertEqual(cli.read_config(cli.CONFIG)["HANDS_QUICK_MENU_ITEMS"], "overlay,colour,model")
            self.assertEqual(cli.main(["quick-menu-items", "overlay,unknown"]), 1)
            self.assertEqual(cli.read_config(cli.CONFIG)["HANDS_QUICK_MENU_ITEMS"], "overlay,colour,model")
            self.assertEqual(cli.main(["quick-menu-items", "none"]), 0)
            self.assertEqual(cli.read_config(cli.CONFIG)["HANDS_QUICK_MENU_ITEMS"], "none")
            ctl.assert_not_called()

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

    def test_slow_tracking_restarts_tracker_then_broker_and_ignores_sleep(self):
        recovery = cli.TrackingRecovery()
        stream = ((11, 22), [(100, True), (4, False)])
        self.assertEqual(recovery.observe(0, stream, 200), ())
        for tick in (2, 4, 6, 8):
            asleep = (stream[0], [(100, True), (4 + 2 * tick, False)])
            self.assertEqual(recovery.observe(tick, asleep, 200), ())
        for tick in (10, 12):
            waking_slowly = (stream[0], [(100 + tick - 8, True), (20 + 2 * tick, False)])
            self.assertEqual(recovery.observe(tick, waking_slowly, 200 + tick), ())
        self.assertEqual(recovery.observe(14, (stream[0], [(106, True)]), 214), (cli.UNITS[1],))
        for tick in (16, 18, 20, 22, 24):
            still_slow = (stream[0], [(106 + tick, True)])
            self.assertEqual(recovery.observe(tick, still_slow, 2 * tick), ())
        self.assertEqual(recovery.observe(26, (stream[0], [(132, True)]), 52), cli.UNITS[:2])

    def test_camera_activity_counts_live_mono_and_colour_but_skips_dark_frames(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(cli, "RUN", Path(temp)), \
             patch.object(cli.time, "monotonic_ns", return_value=2_000_000_000):
            header = bytearray(64 + 8 * 160)
            struct.pack_into("<8sIIIIQqQ", header, 0, b"FHRING01", 1, len(header), 3, 0,
                             len(header), 42, 1_900_000_000)
            for i, (latest, flags) in enumerate(((120, 0), (90, 1), (8, 2))):
                struct.pack_into("<Q", header, 64 + i * 160 + 104, latest)
                struct.pack_into("<I", header, 64 + i * 160 + 128, flags)
            ring = cli.RUN / "cam-ring"
            ring.write_bytes(header)
            identity, cameras = cli.camera_activity()
            self.assertEqual(identity[1], 42)
            self.assertEqual(cameras, [(120, True), (8, False)])
            struct.pack_into("<Q", header, 40, 1)
            ring.write_bytes(header)
            self.assertIsNone(cli.camera_activity())

    def test_confirmed_wake_recovers_when_broker_has_no_frames(self):
        recovery = cli.TrackingRecovery()
        stream = ((11, 22), [(100, True), (4, False)])
        for now in (10, 12, 14):
            self.assertEqual(recovery.observe(now, stream, 200), ())
        self.assertEqual(recovery.observe(16, stream, 200, wake=16), ())
        self.assertEqual(recovery.observe(18, stream, 202, wake=16), cli.UNITS)
        self.assertEqual(recovery.observe(22, None, None, wake=15), ())
        self.assertEqual(recovery.observe(24, None, None, wake=15), ())

    def test_wake_recovers_every_worker_even_when_tracker_publication_looks_healthy(self):
        recovery = cli.TrackingRecovery()
        for now in (10, 12, 14, 16, 18):
            stream = ((11, 22), [(now * 30, True)])
            # A second signal from the same wake does not cause a second restart.
            wake = None if now == 10 else 12 if now <= 14 else 13
            self.assertEqual(recovery.observe(now, stream, now * 60, wake=wake),
                             cli.UNITS if now == 14 else ())
        self.assertIsNone(recovery.wake_pending)

    def test_watchdog_is_only_enabled_when_tracking_is_autostarted(self):
        from types import SimpleNamespace
        commands=[]
        def fake_ctl(*a,**_):
            commands.append(a)
            return SimpleNamespace(returncode=0,stderr="")
        with patch.object(cli,"ctl", side_effect=fake_ctl):
            with patch.object(cli,"config",return_value={"AUTO_START":"1","TRACKING":"1","AUTO_RECOVER":"1"}):
                cli.sync_enabled()
                self.assertTrue(any(cmd == "enable" and cli.WATCHDOG_UNIT in units for cmd, *units in commands))
            commands.clear()
            with patch.object(cli,"config",return_value={"AUTO_START":"0","TRACKING":"1","AUTO_RECOVER":"1"}):
                cli.sync_enabled()
                self.assertTrue(any(cmd == "disable" and cli.WATCHDOG_UNIT in units for cmd, *units in commands))

if __name__ == "__main__": unittest.main()
