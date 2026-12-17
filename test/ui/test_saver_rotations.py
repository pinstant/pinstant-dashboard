"""Exercise the real picker, its modal and persistence with the host shell."""
import json
import os
from pathlib import Path
import subprocess
import tempfile

with tempfile.TemporaryDirectory() as d:
    tour = Path(d) / "savers.tour"
    tour.write_text("""W:400
E:dashboard.settings.screensaver
W:480
F:1611
K:OK
I:ordinary
K:BACK
F:1612
K:OK
I:shader
K:DOWN
K:OK
F:1612
K:OK
K:DOWN
K:DOWN
K:OK
F:1612
K:OK
K:DOWN
K:DOWN
K:OK
F:1612
K:OK
K:DOWN
K:OK
F:1612
K:OK
K:DOWN
K:DOWN
K:OK
F:1612
K:OK
K:OK
F:1612
K:OK
K:DOWN
K:OK
F:1612
K:OK
K:DOWN
K:DOWN
K:OK
F:1612
K:OK
K:DOWN
K:DOWN
K:DOWN
K:DOWN
K:OK
K:RIGHT
K:OK
W:2500
""")
    run = subprocess.run([os.environ.get("UI_HOST", "/tmp/uih/ui_host"), d, tour],
                         env=dict(os.environ, UI_HOST_STORE="1", UI_HOST_STORE_LOG="1"),
                         text=True, stdout=subprocess.PIPE, check=True)
    log = run.stdout.splitlines()
    plain = next(s for s in log if "ITEMS ordinary" in s)
    shader = next(s for s in log if "ITEMS shader" in s)
    assert "1610/" not in plain and "1802/" not in plain and "1802/" in shader
    assert all(f"{key}/" in plain for key in (1800, 1801, 1803))
    assert "1804/" not in plain and "1804/" in shader
    target = "dev.pinstant.shader.led-spectrum"
    assert "MOCK screensaver_run " + target in log
    entries = [json.loads(s.split(".json ", 1)[1]) for s in log if s.startswith("STORE screensaver.json ")]
    states = [(target in e["rotation"], target in e["audio_rotation"]) for e in entries]
    assert states == [(True,True), (True,False), (True,True), (False,True),
                      (False,False), (True,False), (True,True), (False,False)], run.stdout
    assert all(e["rotation"][0] == "dev.pinstant.starfield" for e in entries)
    print("Screen saver menu, independent rotations, cancel, preview and uninstall passed")
