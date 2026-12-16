"""Check the SDK's spacing classes with the same JS used in the renderer."""
from pathlib import Path
import subprocess

styles = Path(__file__).resolve().parents[1] / "sdk/react-native/styles.js"
subprocess.run(["node", "-"], input=styles.read_text() + """
const assert = require("node:assert/strict");
assert.deepEqual(utilityStyle("p-2.5 -m-2.5"), {padding:6, margin:-6});
assert.deepEqual(utilityStyle("-mx-1 -mt-[3px] mb-2"), {
  marginHorizontal:-3, marginTop:-3, marginBottom:5
});
assert.deepEqual(utilityStyle("-p-2 -gap-2 -min-w-2"), {});
""", text=True, check=True)
