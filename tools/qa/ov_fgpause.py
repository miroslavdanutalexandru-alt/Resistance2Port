"""Overnight FG-audio repro (temp): boot to gameplay with the soak route, walk a bit, then
open/close the game's pause menu (START) several times. Usage: ov_fgpause.py <tag> K=V ..."""
import sys, os, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qa_lib as q

tag = sys.argv[1]
prof = q.load_profile(None)
sk = prof["soak"]
run_dir = os.path.join(q.QA_DIR, "runs", f"fgp_{q.stamp()}_{tag}")
os.makedirs(run_dir, exist_ok=True)
extra = dict(sk.get("env", {}))
for kv in sys.argv[2:]:
    k, _, v = kv.partition("=")
    extra[k] = v
exe = os.environ.get("OVEXE") or os.path.join(q.ROOT, "build_qa", "Resistance2.exe")
game = q.Game(prof, run_dir, exe if os.path.exists(exe) else None, extra)
game.start()
try:
    q.log("booting")
    q.run_steps(game, prof["soak_boot_steps"])
    q.log("in game; walking 40 s")
    t = time.time()
    while time.time() - t < 40:
        game.console("pad 0000 128 0 140 128 2000", 2.2)
    for i in range(6):
        q.log(f"pause toggle {i}")
        if os.environ.get("OVPCMENU") == "1":
            import ctypes
            u = ctypes.windll.user32
            def key(vk):
                u.keybd_event(vk, 0, 0, 0); time.sleep(0.12); u.keybd_event(vk, 0, 2, 0)
            key(0x79)          # F10: PC menu (pauses; FG off)
            time.sleep(6)
            key(0x1B)          # Esc: close
            time.sleep(1.0)
        else:
            game.console("pad 0008 128 128 128 128 150", 1.0)   # START: open
            time.sleep(6)
            game.console("pad 0008 128 128 128 128 150", 1.0)   # START: close
        t = time.time()
        while time.time() - t < 12:
            game.console("pad 0000 128 0 140 128 2000", 2.2)
    q.log("done")
finally:
    game.stop()
print(run_dir)
