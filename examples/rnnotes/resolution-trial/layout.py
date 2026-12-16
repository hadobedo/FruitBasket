import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "sdk/layout"))
from phonekit import App, look
from phonekit.portrait import screen

app = App(
    name="Resolution Trial",
    slug="rnres",
    version="0.1",
    author="FruitBasket",
    description="Offline 512 x 1024 owned-squares resolution trial",
    glyph="APP_ICON_AI_ASSISTANT_SMALL",
    header=False,
    **look.app_args(),
)
screen(app, high_resolution=True, owned=True)
app.main()
