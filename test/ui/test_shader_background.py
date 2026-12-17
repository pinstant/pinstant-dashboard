"""Real dashboard popup, theme store and background lifecycle with a mock GPU."""
import json
import os
from pathlib import Path
import subprocess
import tempfile

target = "dev.pinstant.shader.led-spectrum"
start = "W:400\nE:dashboard.settings.screensaver\nW:480\n"
select = "F:1612\nK:OK\nF:1804\nK:OK\nW:640\n"
theme = {"background": {"kind": "gradient", "dim": 50, "blur": 1, "shader": ""}}

def tour(actions, stored="", fail=False):
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "shader.tour"
        path.write_text(start + actions)
        theme["background"]["shader"] = stored
        env = dict(os.environ, UI_HOST_THEME=json.dumps(theme), UI_HOST_STORE_LOG="1")
        if fail:
            env["UI_HOST_SHADER_FAIL"] = "1"
        out = subprocess.check_output([env.get("UI_HOST", "/tmp/uih/ui_host"), folder, path],
                                      env=env, text=True)
        assert "STORE screensaver.json" not in out and "0 nav failure" in out, out
        values = [json.JSONDecoder().raw_decode(chunk)[0]["background"]
                  for chunk in out.split("STORE theme.json ")[2:]]
        assert all(v["kind"] == "gradient" for v in values)
        return out, [v["shader"] for v in values]

out, values = tour(select + select)
assert values == [target, ""] and "MOCK wallpaper stopped" in out, out
assert "STORE wallpaper_trial 1" in out and "STORE wallpaper_trial 0" in out
out, values = tour("W:500\n", stored=target)
assert "MOCK wallpaper " + target in out and not values, out
out, values = tour(select, fail=True)
assert values == [target, ""] and "MOCK wallpaper stopped" in out, out
print("Set, restore, reload and failed shader fallback passed without rotation changes")
