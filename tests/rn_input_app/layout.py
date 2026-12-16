import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "sdk" / "layout"))
from phonekit import App, look
from phonekit.portrait import screen

app = App(name="RN Input", slug="rninput", glyph="APP_ICON_AI_ASSISTANT_SMALL", header=False, **look.app_args())
screen(app)
app.main()
