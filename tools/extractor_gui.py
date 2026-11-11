"""TMN3DS Data Builder: a window for tools/build_romfs.py. Pick your Shredder's Revenge install (found through Steam
when it can be) and where the files go, then Build: the output folder gets the SD card's files, 3ds/TMN3DS/ (the
data) and 3ds/TMN3DS.3dsx (the app, when it's beside the builder: a release's), to copy to the SD card's root (or
pick the SD card itself). With "Bring over my PC save" ticked, the PC save (tools/convert_pc_save.py) goes in too, as
3ds/TMN3DS/story.sav.

Usage:
    py tools/extractor_gui.py
    py tools/extractor_gui.py --build <gameDir> <outDir> [build_romfs.py's options]   (no window)
"""
import os
import queue
import shutil
import sys
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, ttk

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build_romfs  # noqa: E402
import convert_pc_save  # noqa: E402

TITLE = "TMN3DS Data Builder"
GAME_FOLDER = os.path.join("steamapps", "common", "TMNT")


def steam_libraries():
    """Steam's library folders (its install, then libraryfolders.vdf's), Windows only"""
    roots = []
    try:
        import winreg
        for hive, key in ((winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam"),
                          (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\Valve\Steam")):
            try:
                with winreg.OpenKey(hive, key) as k:
                    for value in ("SteamPath", "InstallPath"):
                        try:
                            roots.append(os.path.normpath(winreg.QueryValueEx(k, value)[0]))
                        except OSError:
                            pass
            except OSError:
                pass
    except ImportError:
        pass
    libraries = []
    for root in roots:
        libraries.append(root)
        vdf = os.path.join(root, "steamapps", "libraryfolders.vdf")
        if os.path.exists(vdf):
            for line in open(vdf, encoding="utf-8", errors="replace"):
                parts = line.strip().split('"')
                if len(parts) >= 4 and parts[1] == "path":
                    libraries.append(os.path.normpath(parts[3].replace("\\\\", "\\")))
    return list({os.path.normcase(p): p for p in reversed(libraries)}.values())[::-1]


def find_app():
    """TMN3DS.3dsx beside the builder (a release ships it there), or the repo's build"""
    base = os.path.dirname(sys.executable) if getattr(sys, "frozen", False) else os.path.dirname(os.path.dirname(
        os.path.abspath(__file__)))
    path = os.path.join(base, "TMN3DS.3dsx")
    return path if os.path.isfile(path) else None


def find_game():
    """The game's install folder through Steam, or "" """
    for lib in steam_libraries():
        path = os.path.join(lib, GAME_FOLDER)
        if not build_romfs.check_game(path):
            return path
    return ""


class App:
    def __init__(self, root):
        self.root = root
        root.title(TITLE)
        root.minsize(640, 480)
        self.queue = queue.Queue()
        self.worker = None
        self.cancel = threading.Event()

        home = os.path.expanduser("~")
        self.game = tk.StringVar(value=find_game())
        self.out = tk.StringVar(value=os.path.join(home, "Desktop", "TMN3DS SD card"))
        self.work = tk.StringVar(value=os.path.join(home, "Desktop", "TMN3DS_work"))
        self.keep = tk.BooleanVar(value=False)
        self.save_on = tk.BooleanVar(value=False)
        self.save = tk.StringVar(value=convert_pc_save.find_pc_save(steam_libraries()))
        self.status = tk.StringVar(value="Pick your game folder and where the data goes, then Build.")

        pad = {"padx": 8, "pady": 4}
        form = ttk.Frame(root)
        form.pack(fill="x", **pad)
        form.columnconfigure(1, weight=1)
        rows = [("Game folder", self.game, "Your Shredder's Revenge install (Steam: steamapps/common/TMNT)"),
                ("Output folder", self.out, "Gets a 3ds folder: copy it to your SD card's root (or pick the SD card)"),
                ("Work folder", self.work, "Exported game files while building (about 500 MB)")]
        for r, (label, var, tip) in enumerate(rows):
            ttk.Label(form, text=label).grid(row=2 * r, column=0, sticky="w")
            ttk.Entry(form, textvariable=var).grid(row=2 * r, column=1, sticky="ew", padx=4)
            ttk.Button(form, text="Browse...", command=lambda v=var: self.browse(v)).grid(row=2 * r, column=2)
            ttk.Label(form, text=tip, foreground="gray").grid(row=2 * r + 1, column=1, sticky="w", padx=4)
        ttk.Checkbutton(form, text="Keep the work folder afterwards (a rebuild is quicker)", variable=self.keep).grid(
            row=6, column=1, sticky="w", padx=4)
        # (the PC save: converted into the output's 3ds/TMN3DS/story.sav)
        ttk.Checkbutton(form, text="Bring over my PC save (story progress, power levels, achievements, survival)",
                        variable=self.save_on, command=self.save_toggled).grid(row=7, column=1, sticky="w", padx=4)
        ttk.Label(form, text="PC save").grid(row=8, column=0, sticky="w")
        self.save_entry = ttk.Entry(form, textvariable=self.save)
        self.save_entry.grid(row=8, column=1, sticky="ew", padx=4)
        self.save_browse = ttk.Button(form, text="Browse...", command=self.browse_save)
        self.save_browse.grid(row=8, column=2)
        ttk.Label(form, text="Your PC progress (GameSave.sav). It goes in as 3ds/TMN3DS/story.sav, replacing the 3DS's "
                             "progress", foreground="gray").grid(row=9, column=1, sticky="w", padx=4)
        self.save_toggled()

        buttons = ttk.Frame(root)
        buttons.pack(fill="x", **pad)
        self.build_button = ttk.Button(buttons, text="Build", command=self.start)
        self.build_button.pack(side="left")
        self.cancel_button = ttk.Button(buttons, text="Cancel", command=self.stop, state="disabled")
        self.cancel_button.pack(side="left", padx=4)
        ttk.Button(buttons, text="Check tools", command=self.check).pack(side="left")
        ttk.Button(buttons, text="Open output folder", command=self.open_out).pack(side="right")

        self.progress = ttk.Progressbar(root, maximum=len(build_romfs.STEPS))
        self.progress.pack(fill="x", **pad)
        ttk.Label(root, textvariable=self.status).pack(fill="x", **pad)

        logs = ttk.Frame(root)
        logs.pack(fill="both", expand=True, **pad)
        self.log_text = tk.Text(logs, height=16, wrap="none", state="disabled", font=("Consolas", 9))
        scroll = ttk.Scrollbar(logs, command=self.log_text.yview)
        self.log_text.configure(yscrollcommand=scroll.set)
        scroll.pack(side="right", fill="y")
        self.log_text.pack(side="left", fill="both", expand=True)

        root.protocol("WM_DELETE_WINDOW", self.close)
        root.after(100, self.poll)

    # ---- Fields ----

    def browse(self, var):
        path = filedialog.askdirectory(initialdir=var.get() or os.path.expanduser("~"))
        if path:
            var.set(os.path.normpath(path))

    def browse_save(self):
        path = filedialog.askopenfilename(initialdir=os.path.dirname(self.save.get()) or os.path.expanduser("~"),
                                          filetypes=[("Shredder's Revenge save", "*.sav"), ("All files", "*.*")])
        if path:
            self.save.set(os.path.normpath(path))

    def save_toggled(self):
        state = "normal" if self.save_on.get() else "disabled"
        self.save_entry.configure(state=state)
        self.save_browse.configure(state=state)

    def open_out(self):
        path = self.out.get()
        if os.path.isdir(path):
            os.startfile(path)

    # ---- The log (the worker's lines come through the queue) ----

    def log(self, line):
        self.queue.put(("log", line))

    def append(self, line):
        self.log_text.configure(state="normal")
        self.log_text.insert("end", line + "\n")
        if int(self.log_text.index("end-1c").split(".")[0]) > 5000:  # (the last 5000 lines)
            self.log_text.delete("1.0", "1000.0")
        self.log_text.see("end")
        self.log_text.configure(state="disabled")

    def poll(self):
        try:
            while True:
                kind, value = self.queue.get_nowait()
                if kind == "log":
                    self.append(value)
                elif kind == "progress":
                    i, n, title = value
                    self.progress.configure(maximum=n, value=i)
                    self.status.set("Step %d of %d: %s" % (min(i + 1, n), n, title) if i < n else title)
                elif kind == "done":
                    self.finished(*value)
        except queue.Empty:
            pass
        self.root.after(100, self.poll)

    # ---- Building ----

    def check(self):
        self.append("---- Tools")
        ok = build_romfs.check_tools(self.append)
        err = build_romfs.check_game(self.game.get()) if self.game.get() else "No game folder picked."
        self.append("game         " + (err or "ok"))
        self.status.set("Everything's there." if ok and not err else "Something's missing (see the log).")

    def start(self):
        game, out, work = self.game.get().strip(), self.out.get().strip(), self.work.get().strip()
        err = build_romfs.check_game(game) if game else "Pick your game folder first."
        if err:
            messagebox.showerror(TITLE, err)
            return
        if not out or not work:
            messagebox.showerror(TITLE, "Pick an output folder and a work folder.")
            return
        if os.path.normcase(os.path.abspath(out)) == os.path.normcase(os.path.abspath(work)):
            messagebox.showerror(TITLE, "The output and work folders must be different.")
            return
        lines = []
        if not build_romfs.check_tools(lines.append):
            messagebox.showerror(TITLE, "Some tools are missing:\n\n" + "\n".join(l for l in lines if "MISSING" in l))
            return
        save = self.convert_save(game, out) if self.save_on.get() else None
        if save is False:
            return
        self.cancel.clear()
        self.build_button.configure(state="disabled")
        self.cancel_button.configure(state="normal")
        self.progress.configure(value=0)
        self.append("---- Building into %s" % out)
        b = build_romfs.Build(game, os.path.join(out, "3ds", "TMN3DS"), work, log=self.log, cancel=self.cancel)
        self.worker = threading.Thread(target=self.work_thread, args=(b, save), daemon=True)
        self.worker.start()

    def convert_save(self, game, out):
        """The PC save as the 3DS's (story.sav's bytes, the log's lines about it), before the build so a save that
        can't be read stops it at once; False if it can't (the user's been told why) or the user keeps their story.sav"""
        source = self.save.get().strip()
        if not os.path.isfile(source):
            messagebox.showerror(TITLE, "Pick your PC save (GameSave.sav), or untick \"Bring over my PC save\".")
            return False
        try:
            data, save, warnings = convert_pc_save.convert(source, game)
        except (convert_pc_save.ConvertError, OSError) as e:
            messagebox.showerror(TITLE, "Couldn't bring over the PC save:\n\n%s" % e)
            return False
        target = os.path.join(out, "3ds", "TMN3DS", "story.sav")
        if os.path.exists(target) and not messagebox.askyesno(
                TITLE, "%s is already there.\n\nReplace it with your PC progress? The old one is kept as "
                       "story.sav.bak." % target):
            return False
        return data, ["PC save   " + source] + convert_pc_save.summary(save, warnings)

    def work_thread(self, b, save):
        try:
            build_romfs.run(b, progress=lambda i, n, t: self.queue.put(("progress", (i, n, t))))
            if save:  # (the PC save as story.sav, the one there kept as story.sav.bak)
                data, lines = save
                target = os.path.join(b.out, "story.sav")
                if os.path.exists(target):
                    os.replace(target, target + ".bak")
                    self.log("Kept the old story.sav as story.sav.bak")
                with open(target, "wb") as f:
                    f.write(data)
                for line in lines:
                    self.log(line)
                self.log("Wrote story.sav from the PC save")
            app = find_app()
            if app:  # (the app beside its data)
                shutil.copy2(app, os.path.join(os.path.dirname(b.out), "TMN3DS.3dsx"))
                self.log("Copied TMN3DS.3dsx")
            if not self.keep.get():
                self.log("Removing the work folder")
                shutil.rmtree(b.work, ignore_errors=True)
            self.queue.put(("done", (True, os.path.dirname(os.path.dirname(b.out)), bool(save))))
        except Exception as e:  # (a failed step, or the cancel)
            self.queue.put(("done", (False, "%s: %s" % (type(e).__name__, e), False)))

    def finished(self, ok, detail, saved):
        self.build_button.configure(state="normal")
        self.cancel_button.configure(state="disabled")
        self.worker = None
        if ok:
            self.status.set("Done.")
            messagebox.showinfo(TITLE, "Done!\n\nCopy the 3ds folder in\n%s\nto your SD card's root (merging it with "
                                       "the one there), then run TMN3DS from the Homebrew Launcher." % detail + (
                "\n\nYour PC save is in it as 3ds/TMN3DS/story.sav. It replaces the progress on the SD card, so keep a "
                "copy of the card's story.sav first." if saved else ""))
        else:
            self.status.set("Stopped: " + detail)
            self.append("Stopped: " + detail)
            if "cancelled" not in detail:
                messagebox.showerror(TITLE, "The build stopped:\n\n%s\n\nThe log has the details." % detail)

    def stop(self):
        if self.worker:
            self.cancel.set()
            self.status.set("Cancelling (after the current file)...")

    def close(self):
        if self.worker and not messagebox.askyesno(TITLE, "A build is running. Stop it and quit?"):
            return
        self.cancel.set()
        self.root.destroy()


def main():
    # (--build: no window, tools/build_romfs.py's command line: "TMN3DS Data Builder.exe" --build <game> <out> --log f)
    if len(sys.argv) > 1 and sys.argv[1] == "--build":
        sys.exit(build_romfs.main(sys.argv[2:]))
    # (--run-script <script> args: one of the build's jobs, a pack script, as its own process)
    if len(sys.argv) > 1 and sys.argv[1] == "--run-script":
        build_romfs.run_script(sys.argv[2:])
        return
    root = tk.Tk()
    App(root)
    root.mainloop()


if __name__ == "__main__":
    main()
