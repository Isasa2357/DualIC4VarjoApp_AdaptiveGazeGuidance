import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

import launch_experiment_ui as ui


class LauncherTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.path = Path(temp.name) / "alignment test.json"
        self.exe = Path(temp.name) / "app.exe"
        self.exe.touch()
        self.app = ui.LauncherApp.__new__(ui.LauncherApp)
        self.app.last_process = None
        for field, value in {
            "left_serial": "111", "right_serial": "222", "dir": "logs",
            "project": "test", "name": "person", "condition": "blur-wave-right",
            "calibration": str(self.path), "profile": "", "swapchain": "unorm",
        }.items():
            variable = Mock()
            variable.get.return_value = value
            variable.set.side_effect = lambda v, var=variable: setattr(var.get, "return_value", v)
            setattr(self.app, field + "_var", variable)
        self.app.profile_box = Mock()
        self.app.after = Mock()
        self.app.append_status = Mock()
        for target, value in [
            ("EXE_CANDIDATES", (self.exe,)), ("messagebox", Mock()), ("subprocess", Mock()),
        ]:
            change = patch.object(ui, target, value)
            change.start()
            self.addCleanup(change.stop)

    def write_profiles(self):
        self.path.write_text(json.dumps({
            "profiles": {"affine_vertical": {}, "affine_full": {}},
            "default_profile": "affine_vertical",
        }), encoding="utf-8")

    def command(self):
        command = ui.subprocess.Popen.call_args.args[0]
        self.assertEqual(command[0], str(self.exe))
        return dict(zip(command[1::2], command[2::2]))

    def finish(self, code):
        self.app.last_process.poll.return_value = code
        callback, mode, path = self.app.after.call_args.args[1:]
        callback(mode, path)
        self.assertIsNone(self.app.last_process)

    def test_varjo_output_is_independent_of_condition(self):
        self.write_profiles()
        for fmt in ("unorm", "srgb"):
            self.app.swapchain_var.set(fmt)
            self.app.launch("train1", "_train1", "selected")
            args = self.command()
            self.assertEqual(args["--varjo-swapchain"], fmt)
            self.assertEqual(args["--postprocess"], "blur-wave-right")
            self.finish(0)
        self.app.swapchain_var.set("invalid")
        self.app.launch("train1", "_train1", "selected")
        self.assertEqual(ui.subprocess.Popen.call_count, 2)
        ui.messagebox.showerror.assert_called_once()

    def test_setup_uses_only_camera_settings(self):
        for field in ("calibration", "dir", "project", "name"):
            getattr(self.app, field + "_var").set("")
        self.app.launch("Camera setup", mode="camera-setup")
        args = self.command()
        self.assertEqual(args["--mode"], "camera-setup")
        self.assertNotIn("--varjo-swapchain", args)
        self.assertEqual((args["--left-serial"], args["--right-serial"]), ("111", "222"))
        self.assertEqual(args["--left-json"], str(ui.LEFT_JSON))
        self.assertEqual(args["--right-json"], str(ui.RIGHT_JSON))
        for key in ("--calib", "--calib-profile", "--dir", "--project", "--name", "--postprocess"):
            self.assertNotIn(key, args)
        self.app.launch("Calibration", mode="calibration")
        ui.subprocess.Popen.assert_called_once()
        self.finish(0)
        self.assertIn("Camera setup finished", self.app.append_status.call_args.args[0])
        ui.messagebox.showerror.assert_not_called()

    def test_setup_rejects_missing_or_duplicate_serial(self):
        for value in ("", "111"):
            self.app.right_serial_var.set(value)
            self.app.launch("Camera setup", mode="camera-setup")
        ui.subprocess.Popen.assert_not_called()
        self.assertEqual(ui.messagebox.showerror.call_count, 2)

    def test_calibration_needs_no_project_or_previous_json(self):
        self.app.dir_var.set("")
        self.app.project_var.set("")
        self.app.launch("Calibration", mode="calibration")
        args = self.command()
        self.assertEqual(args["--mode"], "calibration")
        self.assertEqual(args["--calib"], str(self.path))
        self.assertEqual(args["--postprocess"], "none")
        self.assertEqual(args["--calib-board-rows"], "12")
        for key in ("--dir", "--project", "--calib-profile"):
            self.assertNotIn(key, args)
        self.app.launch("practice", "_practice")
        ui.subprocess.Popen.assert_called_once()
        self.write_profiles()
        self.finish(0)
        self.assertEqual(self.app.profile_var.get(), "affine_vertical")

    def test_all_record_buttons_use_saved_profile(self):
        self.write_profiles()
        original = self.path.read_bytes()
        self.app.profile_var.set("affine_full")
        for label, suffix, source in ui.BUTTONS:
            self.app.launch(label, suffix, source)
            args = self.command()
            self.assertEqual(args["--mode"], "record")
            self.assertEqual(args["--project"], "test" + suffix)
            self.assertEqual(args["--calib"], str(self.path))
            self.assertEqual(args["--calib-profile"], "affine_full")
            self.assertEqual(args["--postprocess"],
                             "blur-wave-right" if label in ("train1", "train2", "train3") else "none")
            self.assertEqual([k for k in args if k.startswith("--calib-")], ["--calib-profile"])
            self.finish(0)
        self.assertEqual(ui.subprocess.Popen.call_count, 8)
        self.assertEqual(self.path.read_bytes(), original)
        self.assertEqual(len(list(self.path.parent.iterdir())), 2)

    def test_invalid_input_never_runs_checkerboard_from_record(self):
        self.app.launch("practice", "_practice")
        self.path.write_text("{}", encoding="utf-8")
        self.app.launch("practice", "_practice")
        ui.subprocess.Popen.assert_not_called()
        self.assertEqual(ui.messagebox.showerror.call_count, 2)

    def test_cancel_keeps_profile_and_does_not_record(self):
        self.write_profiles()
        self.app.profile_var.set("affine_full")
        self.app.launch("Calibration", mode="calibration")
        self.finish(3)
        self.assertEqual(self.app.profile_var.get(), "affine_full")
        ui.subprocess.Popen.assert_called_once()
        ui.messagebox.showerror.assert_not_called()


if __name__ == "__main__":
    unittest.main()
