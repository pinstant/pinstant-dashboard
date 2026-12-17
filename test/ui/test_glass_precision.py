"""Exercise actual theme loading, one-percent edits and legacy mini-dash values."""
import json
import os
from pathlib import Path
import subprocess
import tempfile

host = os.environ.get("UI_HOST", "/tmp/uih/ui_host")
with tempfile.TemporaryDirectory() as d:
    tour = Path(d) / "blur.tour"

    def run(theme, steps):
        tour.write_text("W:200\n" + steps)
        env = dict(os.environ, UI_HOST_THEME=json.dumps(theme), UI_HOST_STORE_LOG="1")
        run = subprocess.run([host, d, str(tour)], text=True, capture_output=True, env=env)
        assert run.returncode == 0 and "0 nav failure" in run.stdout and "FAIL" not in run.stdout, run.stdout + run.stderr
        return run.stdout

    log = run({"glass": "blur", "glass_blur": 21},
              "v:blur-pct=70\nE:dashboard.settings.theme\nW:300\nF:1563\nK:LEFT\nW:100\nv:blur-pct=69\n")
    saved, _ = json.JSONDecoder().raw_decode(log.split("STORE theme.json ")[-1])
    assert saved["glass_blur_pct"] == 69 and saved["glass_blur"] == 21, saved
    run(saved, "v:blur-pct=69\n")
    run({"glass": "blur", "glass_blur": 20}, "v:blur-pct=70\n")
    run({"glass": "blur", "glass_blur": 0}, "v:blur-pct=0\n")
    print("Glass blur passed legacy loading, 1% edit, save and reload")
