import sys

sys.path.insert(0, "../../../../sdk/layout")
from phonekit import App, look
from phonekit.portrait import screen

app = App(
    name="T3 Code",
    slug="t3reader",
    version="0.1",
    author="FruitBasket",
    description="Chat with T3 Code",
    glyph="APP_ICON_CONTACTS_SMALL",
    header=False,
    **look.app_args(),
)
screen(app)
app.main()
