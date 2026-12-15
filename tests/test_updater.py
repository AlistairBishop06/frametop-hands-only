"""Offline checks for stable and prerelease selection."""
import importlib.util
import hashlib
import io
import json
from pathlib import Path
import subprocess
import tarfile
import tempfile
import unittest
from unittest.mock import patch
from urllib.error import HTTPError


ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("framehands_updater", ROOT / "scripts/framehands-updater.py")
updater = importlib.util.module_from_spec(spec)
spec.loader.exec_module(updater)

hook_spec = importlib.util.spec_from_file_location("framehands_camera_hook", ROOT / "scripts/camera-hook.py")
camera_hook = importlib.util.module_from_spec(hook_spec)
hook_spec.loader.exec_module(camera_hook)


def release(tag, prerelease=False):
    base = f"https://github.com/AlistairBishop06/frametop-hands-only/releases/download/{tag}/"
    return {"tag_name": tag, "draft": False, "prerelease": prerelease,
            "assets": [{"name": name, "browser_download_url": base + name}
                       for name in ("framehands-aarch64.tar.gz", "SHA256SUMS")]}


def public_api(releases, *, tags=(), by_tag=None):
    def fetch(url):
        if url == updater.API + "?per_page=100":
            return json.dumps(releases).encode()
        if url == updater.REPO_API + "/tags?per_page=100":
            return json.dumps([{"name": tag} for tag in tags]).encode()
        tag = url.removeprefix(updater.API + "/tags/")
        if by_tag and tag in by_tag:
            return json.dumps(by_tag[tag]).encode()
        raise HTTPError(url, 404, "Not Found", None, None)
    return patch.object(updater, "fetch", side_effect=fetch)


class UpdaterTest(unittest.TestCase):
    def test_camera_dropin_keeps_other_preloads_across_reinstall(self):
        app = Path("/home/steamos/.local/share/framehands/app")
        library = app / "hands/build/libframehands-camera.so"
        environment = 'UNRELATED="with spaces" LD_PRELOAD="/tmp/first.so:/tmp/second.so"'
        expected = f'{camera_hook.MARKER}\n[Service]\nEnvironment="LD_PRELOAD={library} /tmp/first.so /tmp/second.so"\n'
        self.assertEqual(camera_hook.dropin(app, environment), expected)
        self.assertEqual(camera_hook.dropin(app, f'LD_PRELOAD="{library} /tmp/first.so /tmp/second.so"'), expected)

    def test_updater_runs_only_the_unprivileged_installer(self):
        assets = {"framehands-aarch64.tar.gz": "archive", "SHA256SUMS": "sums"}
        for has_hook in (True, False):
            archive = io.BytesIO()
            with tarfile.open(fileobj=archive, mode="w:gz") as bundle:
                names = ["install.sh", "scripts/camera-hook.py"] if has_hook else ["install.sh"]
                for name in names:
                    bundle.addfile(tarfile.TarInfo(name))
            data = archive.getvalue()
            sums = f"{hashlib.sha256(data).hexdigest()}  framehands-aarch64.tar.gz\n".encode()
            with self.subTest(has_hook=has_hook), \
                 patch.object(updater, "fetch", side_effect={"archive": data, "sums": sums}.__getitem__), \
                 patch.object(updater, "report") as report, \
                 patch.object(updater.subprocess, "run", return_value=subprocess.CompletedProcess([], 0)) as run:
                if has_hook:
                    self.assertEqual(updater.install("v1.1.1-dev.9", assets), 0)
                    run.assert_called_once()
                    self.assertEqual(run.call_args.args[0][0], "bash")
                    self.assertEqual(run.call_args.kwargs["stdin"], subprocess.DEVNULL)
                    report.assert_called_with("RESTART HEADSET")
                else:
                    with self.assertRaisesRegex(ValueError, "older release requires sudo"):
                        updater.install("v1.1.1", assets)
                    run.assert_not_called()

    def test_channels_select_expected_release(self):
        releases = [release("v0.2.0-dev.2", True), release("v0.1.9"),
                    release("v0.2.0-dev.1", True), release("v0.3.0-dev.1", True) | {"draft": True}]
        with public_api(releases):
            self.assertEqual(updater.latest("stable")[0], "v0.1.9")
            self.assertEqual(updater.latest("dev")[0], "v0.2.0-dev.2")

    def test_stale_release_list_and_unpublished_tags(self):
        releases = [release("v1.1.0-dev.17", True), release("v1.0.0")]
        tags = ["v1.1.0-dev.18", "v1.1.0-dev.17", "v1.1.0-dev.20", "v1.1.0-dev.19", "v1.0.0"]
        by_tag = {"v1.1.0-dev.19": release("v1.1.0-dev.19", True) | {"draft": True},
                  "v1.1.0-dev.18": release("v1.1.0-dev.18", True)}
        with public_api(releases, tags=tags, by_tag=by_tag) as fetch:
            self.assertEqual(updater.latest("dev")[0], "v1.1.0-dev.18")
            fetch.assert_any_call(updater.API + "/tags/v1.1.0-dev.20")
            self.assertEqual(updater.latest("stable")[0], "v1.0.0")

    def test_stale_release_list_can_find_a_published_stable_release(self):
        with public_api([release("v1.0.0")], tags=["v1.1.0"], by_tag={"v1.1.0": release("v1.1.0")}):
            self.assertEqual(updater.latest("stable")[0], "v1.1.0")

    def test_switching_back_to_stable_offers_stable_release(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(updater, "APP", Path(temp)):
            (Path(temp) / ".framehands-release-tag").write_text("v0.2.0-dev.2\n")
            self.assertTrue(updater.newer("v0.1.9", "stable"))
            self.assertFalse(updater.newer("v0.2.0-dev.2", "dev"))
            self.assertTrue(updater.newer("v0.2.0-dev.3", "dev"))

    def test_notification_checks_only_the_requested_channel_and_skips_rollbacks(self):
        releases = [release("v0.2.0-dev.3", True), release("v0.1.9")]
        with tempfile.TemporaryDirectory() as temp, patch.object(updater, "APP", Path(temp)), \
             public_api(releases), \
             patch.object(updater, "report") as report:
            cases = (
                ("v0.1.8", "stable", "AVAILABLE v0.1.9"),
                ("v0.2.0-dev.2", "stable", "UP TO DATE"),
                ("v0.2.0-dev.2", "dev", "AVAILABLE v0.2.0-dev.3"),
                ("v0.2.0-dev.3", "dev", "UP TO DATE"),
            )
            for installed, channel, expected in cases:
                (Path(temp) / ".framehands-release-tag").write_text(installed + "\n")
                with self.subTest(installed=installed, channel=channel), \
                     patch.object(updater.sys, "argv", ["updater", "notify", channel]), \
                     patch.object(updater.sys, "stdout", new_callable=io.StringIO) as output:
                    self.assertEqual(updater.main(), 0)
                    self.assertEqual(output.getvalue().strip(), expected)
            report.assert_not_called()

    def test_notification_network_error_leaves_manual_update_status_alone(self):
        with patch.object(updater.sys, "argv", ["updater", "notify", "stable"]), \
             patch.object(updater, "fetch", side_effect=OSError("offline")), \
             patch.object(updater.sys, "stderr", new_callable=io.StringIO), \
             patch.object(updater, "report") as report:
            self.assertEqual(updater.main(), 1)
            report.assert_not_called()

    def test_channel_defaults_to_stable(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(updater, "CONFIG", Path(temp) / "config"):
            self.assertEqual(updater.channel(), "stable")
            updater.CONFIG.write_text("UPDATE_CHANNEL=dev\n")
            self.assertEqual(updater.channel(), "dev")


if __name__ == "__main__":
    unittest.main()
