"""Check the exact plain-JavaScript frontend embedded in the firmware."""
from pathlib import Path
import subprocess

source = Path(__file__).parents[1] / "components" / "light_sync" / "dashboard.h"
script = source.read_text(encoding="utf-8").split("<script>")[1].split("</script>")[0]
subprocess.run(["node", "--check"], input=script, encoding="utf-8", check=True)
