from __future__ import annotations

import json
import subprocess
import tkinter as tk
from pathlib import Path
from tkinter import filedialog, messagebox, ttk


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


def read_calibration(path: Path = CALIB_JSON) -> dict:
    document = json.loads(path.read_text(encoding="utf-8-sig"))
    profiles = document.get("profiles") if isinstance(document, dict) else None
    if not isinstance(profiles, dict) or not profiles:
        raise ValueError(f"No calibration profiles in {path}")
    default = document.get("default_profile")
    if not isinstance(default, str) or default not in profiles:
        raise ValueError(f"Invalid default_profile in {path}")
    return document


def build_command(
    exe: Path, output_dir: str, project: str, name: str, postprocess: str,
    left_serial: str, right_serial: str, calibration_path: Path = CALIB_JSON,
    *, mode: str = "record", profile: str = "", swapchain: str = "unorm",
) -> list[str]:
    if not left_serial or not right_serial:
        raise ValueError("Enter the serial IDs of both cameras.")
    if left_serial == right_serial:
        raise ValueError("Left and right serial IDs must identify different cameras.")
    if mode not in ("record", "calibration", "camera-setup"):
        raise ValueError(f"Unknown mode: {mode}")
    command = [str(exe), "--mode", mode]
    if mode != "camera-setup":
        if swapchain not in ("unorm", "srgb"):
            raise ValueError("Varjo output must be unorm or srgb.")
        command.extend(["--varjo-swapchain", swapchain])
        if calibration_path.is_dir() or calibration_path.name == "-":
            raise ValueError("Select a calibration JSON file.")
        command.extend(["--calib", str(calibration_path), "--name", name])
    if mode == "record":
        document = read_calibration(calibration_path)
        profile = profile or document["default_profile"]
        if profile not in document["profiles"]:
            raise ValueError("Select an available calibration profile.")
        command.extend([
            "--dir", output_dir, "--project", project,
            "--calib-profile", profile, "--postprocess", postprocess,
        ])
    elif mode == "calibration":
        if calibration_path.resolve() in (LEFT_JSON.resolve(), RIGHT_JSON.resolve()):
            raise ValueError("Choose a different file from the camera configuration.")
        command.extend([
            "--calib-board-cols", "9",
            "--calib-board-rows", "12",
            "--calib-min-samples", "12",
            "--calib-capture-interval-ms", "500",
            "--calib-min-motion-px", "20",
            "--postprocess", "none",
        ])
    return command + [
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
        self.calibration_var = tk.StringVar(value=str(CALIB_JSON))
        self.profile_var = tk.StringVar()
        self.swapchain_var = tk.StringVar(value="unorm")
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

        ttk.Label(root, text="Varjo output").grid(row=len(entries), column=2, padx=4)
        ttk.Combobox(
            root, textvariable=self.swapchain_var, values=("unorm", "srgb"), state="readonly", width=10,
        ).grid(row=len(entries), column=3, sticky="w")

        setup = ttk.LabelFrame(root, text="Stereo alignment (no recording)", padding=8)
        setup.grid(row=len(entries) + 1, column=0, columnspan=4, sticky="ew", pady=(10, 4))
        ttk.Label(setup, text="Calibration JSON").grid(row=0, column=0, sticky="w", padx=(0, 8))
        path_entry = ttk.Entry(setup, textvariable=self.calibration_var, width=52)
        path_entry.grid(row=0, column=1, sticky="ew", pady=4)
        path_entry.bind("<FocusOut>", lambda _: self.refresh_profiles())
        ttk.Button(setup, text="Browse...", command=self.browse_calibration).grid(row=0, column=2, padx=4)
        ttk.Button(
            setup, text="Run calibration", command=lambda: self.launch("Calibration", mode="calibration"),
        ).grid(row=1, column=0, sticky="w", pady=4)
        ttk.Label(setup, text="Q: save/replace JSON and exit    R: reset    Esc: cancel").grid(
            row=1, column=1, columnspan=2, sticky="w",
        )

        ttk.Button(
            setup, text="Camera setup", command=lambda: self.launch("Camera setup", mode="camera-setup"),
        ).grid(row=2, column=0, sticky="w", pady=4)
        ttk.Label(setup, text="Check L/R and camera tilt without Varjo.    Q or Esc: exit").grid(
            row=2, column=1, columnspan=2, sticky="w",
        )

        record = ttk.LabelFrame(root, text="Record using saved alignment", padding=8)
        record.grid(row=len(entries) + 2, column=0, columnspan=4, sticky="ew", pady=(8, 4))
        ttk.Label(record, text="Calibration profile").grid(row=0, column=0, sticky="w")
        self.profile_box = ttk.Combobox(
            record, textvariable=self.profile_var, state="readonly", width=24,
            postcommand=self.refresh_profiles,
        )
        self.profile_box.grid(row=0, column=1, sticky="w", padx=8, pady=4)
        self.refresh_profiles()
        button_frame = ttk.Frame(record)
        button_frame.grid(row=1, column=0, columnspan=2, sticky="w")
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

    def calibration_path(self) -> Path:
        value = self.calibration_var.get().strip()
        if not value:
            raise ValueError("Enter the calibration JSON path.")
        return (REPO_ROOT / value).resolve()

    def browse_calibration(self) -> None:
        path = filedialog.askopenfilename(
            title="Select saved calibration", initialdir=str(REPO_ROOT),
            filetypes=[("Calibration JSON", "*.json")],
        )
        if path:
            self.calibration_var.set(path)
            self.profile_var.set("")
            self.refresh_profiles()

    def refresh_profiles(self) -> None:
        try:
            document = read_calibration(self.calibration_path())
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

    def launch(self, label: str, suffix: str = "", source: str = "none", *, mode: str = "record") -> None:
        if self.last_process is not None:
            messagebox.showwarning("Already running", "Wait for the current camera session to exit.")
            return
        exe = max(
            (path for path in EXE_CANDIDATES if path.is_file()),
            key=lambda path: path.stat().st_mtime_ns, default=None,
        )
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
        try:
            calibration_path = CALIB_JSON if mode == "camera-setup" else self.calibration_path()
            name = self.name_var.get().strip() or "DEFAULT"
            if mode != "record":
                output_dir = project = profile = ""
                postprocess = "none"
            else:
                output_dir, project, name, _, postprocess = self.resolve_values(suffix, source)
                profile = self.profile_var.get()
            command = build_command(
                exe, output_dir, project, name, postprocess,
                self.left_serial_var.get().strip(), self.right_serial_var.get().strip(),
                calibration_path, mode=mode, profile=profile, swapchain=self.swapchain_var.get(),
            )
            self.last_process = subprocess.Popen(
                command,
                cwd=str(REPO_ROOT),
                creationflags=getattr(subprocess, "CREATE_NEW_CONSOLE", 0),
            )
        except (OSError, ValueError) as error:
            messagebox.showerror("Launch failed", str(error))
            return

        self.append_status(
            f"\n[{label}] {mode} started (PID {self.last_process.pid})\n"
            f"command: {command_for_display(command)}\n"
        )
        self.after(400, self.check_process, mode, calibration_path)

    def check_process(self, mode: str, path: Path) -> None:
        if self.last_process is None:
            return
        code = self.last_process.poll()
        if code is None:
            self.after(400, self.check_process, mode, path)
            return
        self.last_process = None
        if mode == "calibration":
            self.refresh_profiles()
            if code == 3:
                self.append_status("Calibration cancelled. No changes saved.\n")
                return
            if code == 0:
                self.append_status(f"Calibration saved: {path}\n")
                return
        if code != 0:
            hint = ("Check the serial IDs, camera settings and trigger signal." if mode == "camera-setup"
                    else "Check the calibration JSON and camera settings.")
            error = f"{mode} failed (exit code {code}). {hint}"
            self.append_status(error + "\n")
            messagebox.showerror("Application failed", error)
        elif mode == "camera-setup":
            self.append_status("Camera setup finished. No files saved.\n")
        else:
            self.append_status("Recording finished.\n")


def main() -> int:
    app = LauncherApp()
    app.mainloop()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
