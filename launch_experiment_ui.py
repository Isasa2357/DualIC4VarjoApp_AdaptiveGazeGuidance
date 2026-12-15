from __future__ import annotations

import json
import subprocess
import tempfile
import tkinter as tk
from pathlib import Path
from tkinter import messagebox, ttk


REPO_ROOT = Path(__file__).resolve().parent
BUILD_ROOT = REPO_ROOT / "out" / "build"
EXE_CANDIDATES = tuple(
    BUILD_ROOT / build / "Release" / "DualIC4VarjoApp.exe"
    for build in ("blur-wave", "default")
)

LEFT_JSON = REPO_ROOT / "gamma1.json"
RIGHT_JSON = REPO_ROOT / "gamma1.json"
CALIB_JSON = REPO_ROOT / "stereo_calibration.json"

CONDITION_TO_POSTPROCESS = {
    "none": "none",
    "blur": "blur",
    # The application-side mode name is "darken". The experiment condition name
    # shown to the user is "highlight".
    "highlight": "darken",
    "highlight-left": "highlight-left",
    "highlight-right": "highlight-right",
    "blur-wave": "blur-wave",
    "blur-wave-left": "blur-wave-left",
    "blur-wave-right": "blur-wave-right",
    "blur-left": "blur-left",
    "blur-right": "blur-right",
}

BUTTONS = [
    ("warmup", "_warmup", "none"),
    ("GoProCalib", "_GoProCalib", "none"),
    ("pre-test", "_pre-test", "none"),
    ("train1", "_train1", "selected"),
    ("train2", "_train2", "selected"),
    ("train3", "_train3", "selected"),
    ("post-test", "_post-test", "none"),
    ("practice", "_practice", "none"),
]


def read_calibration() -> dict:
    document = json.loads(CALIB_JSON.read_text(encoding="utf-8-sig"))
    profiles = document.get("profiles") if isinstance(document, dict) else None
    if not isinstance(profiles, dict) or not profiles:
        raise ValueError(f"No calibration profiles in {CALIB_JSON}")
    default = document.get("default_profile")
    if not isinstance(default, str) or default not in profiles:
        raise ValueError(f"Invalid default_profile in {CALIB_JSON}")
    return document


def calibration_for_launch(profile: str, output_dir: str) -> Path:
    document = read_calibration()
    if profile not in document["profiles"]:
        raise ValueError("Select an available calibration profile.")
    if profile == document["default_profile"]:
        return CALIB_JSON

    document["default_profile"] = profile
    directory = REPO_ROOT / output_dir / "calibration_profiles"
    directory.mkdir(parents=True, exist_ok=True)
    stream = tempfile.NamedTemporaryFile(
        mode="w", encoding="utf-8", dir=directory, prefix="stereo_", suffix=".json", delete=False,
    )
    path = Path(stream.name)
    try:
        with stream:
            json.dump(document, stream, indent=2, ensure_ascii=False)
            stream.write("\n")
    except OSError:
        path.unlink(missing_ok=True)
        raise
    return path


def build_command(
    exe: Path, output_dir: str, project: str, name: str, postprocess: str,
    left_serial: str, right_serial: str, calibration_path: Path = CALIB_JSON,
) -> list[str]:
    if not left_serial or not right_serial:
        raise ValueError("Enter the serial IDs of both cameras.")
    if left_serial == right_serial:
        raise ValueError("Left and right serial IDs must identify different cameras.")
    return [
        str(exe),
        "--dir", output_dir,
        "--project", project,
        "--name", name,
        "--left-serial", left_serial,
        "--right-serial", right_serial,
        "--left-json", str(LEFT_JSON),
        "--right-json", str(RIGHT_JSON),
        "--left-json-device-index", "0",
        "--right-json-device-index", "0",
        "--left-offset-x", "236",
        "--left-offset-y", "0",
        "--right-offset-x", "236",
        "--right-offset-y", "0",
        "--fps", "160",
        "--camera-start-delay-ms", "0",
        "--sync-timestamp", "host",
        "--sync-tolerance-ms", "5.0",
        "--calib", str(calibration_path),
        "--calib-board-cols", "9",
        "--calib-board-rows", "12",
        "--calib-min-samples", "12",
        "--calib-capture-interval-ms", "500",
        "--calib-min-motion-px", "20",
        "--postprocess", postprocess,
        "--pc-preview", "1",
        "--pc-preview-width", "1600",
        "--pc-preview-height", "800",
        "--pc-preview-vsync", "1",
        "--d3d12-debug", "0",
    ]


def command_for_display(command: list[str]) -> str:
    return subprocess.list2cmdline(command)


class LauncherApp(tk.Tk):
    def __init__(self) -> None:
        super().__init__()
        self.title("Dual IC4 Varjo Experiment Launcher")
        self.resizable(False, False)

        self.dir_var = tk.StringVar(value="logs")
        self.project_var = tk.StringVar(value="default")
        self.name_var = tk.StringVar(value="DEFAULT")
        self.left_serial_var = tk.StringVar(value=51520169)
        self.right_serial_var = tk.StringVar(value=25621771)
        self.condition_var = tk.StringVar(value="none")
        self.profile_var = tk.StringVar()
        self.last_process: subprocess.Popen[bytes] | None = None

        self._build_ui()

    def _build_ui(self) -> None:
        root = ttk.Frame(self, padding=12)
        root.grid(row=0, column=0, sticky="nsew")

        entries = [
            ("dir", self.dir_var),
            ("project", self.project_var),
            ("name", self.name_var),
            ("Left camera serial", self.left_serial_var),
            ("Right camera serial", self.right_serial_var),
        ]
        for row, (label, variable) in enumerate(entries):
            ttk.Label(root, text=label).grid(row=row, column=0, sticky="w", padx=(0, 8), pady=4)
            ttk.Entry(root, textvariable=variable, width=54).grid(row=row, column=1, columnspan=3, sticky="ew", pady=4)

        ttk.Label(root, text="condition").grid(row=len(entries), column=0, sticky="w", padx=(0, 8), pady=4)
        condition = ttk.Combobox(
            root,
            textvariable=self.condition_var,
            values=tuple(CONDITION_TO_POSTPROCESS),
            state="readonly",
            width=20,
        )
        condition.grid(row=len(entries), column=1, sticky="w", pady=4)

        ttk.Label(root, text="Calibration profile").grid(row=len(entries) + 1, column=0, sticky="w")
        self.profile_box = ttk.Combobox(
            root, textvariable=self.profile_var, state="readonly", width=20,
            postcommand=self.refresh_profiles,
        )
        self.profile_box.grid(row=len(entries) + 1, column=1, sticky="w", pady=4)
        self.refresh_profiles()

        button_frame = ttk.LabelFrame(root, text="Launch", padding=8)
        button_frame.grid(row=len(entries) + 2, column=0, columnspan=4, sticky="ew", pady=(12, 4))
        for index, (label, suffix, source) in enumerate(BUTTONS):
            button = ttk.Button(
                button_frame,
                text=label,
                width=14,
                command=lambda s=suffix, src=source, lbl=label: self.launch(lbl, s, src),
            )
            button.grid(row=index // 4, column=index % 4, padx=4, pady=4)

        status_frame = ttk.LabelFrame(root, text="Status", padding=8)
        status_frame.grid(row=len(entries) + 3, column=0, columnspan=4, sticky="ew", pady=(8, 0))
        self.status = tk.Text(status_frame, width=88, height=8, wrap="word")
        self.status.grid(row=0, column=0, sticky="ew")
        self.status.insert("end", f"Repository root: {REPO_ROOT}\n")
        self.status.insert("end", "Waiting for launch.\n")
        self.status.configure(state="disabled")

    def refresh_profiles(self) -> None:
        try:
            document = read_calibration()
        except (ValueError, OSError):
            # Launch reports the file error; reopening this list retries the read.
            self.profile_box.configure(values=())
            self.profile_var.set("")
            return
        self.profile_box.configure(values=tuple(document["profiles"]))
        if self.profile_var.get() not in document["profiles"]:
            self.profile_var.set(document["default_profile"])

    def append_status(self, text: str) -> None:
        self.status.configure(state="normal")
        self.status.insert("end", text)
        self.status.see("end")
        self.status.configure(state="disabled")

    def resolve_values(self, suffix: str, source: str) -> tuple[str, str, str, str, str]:
        output_dir = self.dir_var.get().strip()
        base_project = self.project_var.get().strip()
        name = self.name_var.get().strip()
        condition = self.condition_var.get().strip()

        if not output_dir:
            raise ValueError("dir is empty")
        if not base_project:
            raise ValueError("project is empty")
        if not name:
            raise ValueError("name is empty")
        if condition not in CONDITION_TO_POSTPROCESS:
            raise ValueError(f"unknown condition: {condition}")

        selected_condition = condition if source == "selected" else "none"
        postprocess = CONDITION_TO_POSTPROCESS[selected_condition]
        project = f"{base_project}{suffix}"
        return output_dir, project, name, selected_condition, postprocess

    def launch(self, label: str, suffix: str, source: str) -> None:
        exe = next((path for path in EXE_CANDIDATES if path.is_file()), None)
        if exe is None:
            paths = "\n".join(str(path) for path in EXE_CANDIDATES)
            messagebox.showerror("Executable not found", f"Build Release first. Checked:\n{paths}")
            return

        if not LEFT_JSON.is_file():
            messagebox.showerror("Config not found", f"Left JSON was not found:\n{LEFT_JSON}")
            return
        if not RIGHT_JSON.is_file():
            messagebox.showerror("Config not found", f"Right JSON was not found:\n{RIGHT_JSON}")
            return
        profile = self.profile_var.get()
        calibration_path = CALIB_JSON
        try:
            output_dir, project, name, selected_condition, postprocess = self.resolve_values(suffix, source)
            calibration_path = calibration_for_launch(profile, output_dir)
            command = build_command(
                exe, output_dir, project, name, postprocess,
                self.left_serial_var.get().strip(), self.right_serial_var.get().strip(), calibration_path,
            )
            self.last_process = subprocess.Popen(
                command,
                cwd=str(REPO_ROOT),
                creationflags=getattr(subprocess, "CREATE_NEW_CONSOLE", 0),
            )
        except (OSError, ValueError) as error:
            if calibration_path != CALIB_JSON:
                calibration_path.unlink(missing_ok=True)
            messagebox.showerror("Launch failed", str(error))
            return

        self.append_status(
            "\n"
            f"[{label}] launched\n"
            f"project: {project}\n"
            f"name: {name}\n"
            f"condition: {selected_condition}\n"
            f"calibration profile (saved): {profile}\n"
            f"--postprocess: {postprocess}\n"
            f"pid: {self.last_process.pid}\n"
            f"command: {command_for_display(command)}\n"
        )


def main() -> int:
    app = LauncherApp()
    app.mainloop()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
