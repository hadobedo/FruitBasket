import sys

sys.path.insert(0, "../../sdk/layout")
from phonekit import App, look
from phonekit.portrait import screen

app = App(
    name="RN Notes",
    slug="rnnotes",
    version="0.1",
    author="FruitBasket",
    description="A React Native notebook",
    glyph="APP_ICON_AI_ASSISTANT_SMALL",
    header=False,
    **look.app_args(),
)
screen(app)
app.main()
