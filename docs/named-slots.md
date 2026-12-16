# Named slots

Declare your values once in `layout.py` and use the returned paths anywhere you would use `TEXT(n)` or `INT(n)`.

```python
from phonekit import App
from phonekit import ui

app = App('Player', 'player', 'APP_ICON_CONTACTS_SMALL')
status = app.text('status')
volume = app.int('volume', max=10)

@app.screen
def home():
    return ui.stack('Home', [
        ui.label('Status', binding=ui.bind_text(status)),
        ui.label('Volume', binding=ui.bind('RawText', volume)),
        ui.panel('SettingsLink', [ui.label('Settings', 'Settings')],
                 behaviors=ui.page_link('settings')),
    ])

@app.page('settings')
def settings():
    return ui.label('SettingsTitle', 'Settings')

if __name__ == '__main__':
    app.main()
```

The build writes `TXT_STATUS`, `INT_VOLUME`, and `PAGE_SETTINGS` to `app_gen.h`.

```c
#include "phone.h"
#include "app_gen.h"

void show_now_playing(void) {
    phone_text(TXT_STATUS, "Playing");
    phone_int(INT_VOLUME, 7);
}

void open_settings(void) {
    phone_page(PAGE_SETTINGS);
}
```

- `app.text(name)` and `app.int(name, *, max=None)` declare slots in declaration order. `max` is an optional signed 32-bit integer shown in the summary. Use your C code to enforce the range.
- `@app.page(name)` registers a page. Pass its name to `ui.page_link(name)` or `ui.goto(name)` inside a screen builder. Use `app.page_index(name)` when you need the numeric value in a binding against `ui.PAGE()`. Page 0 comes from `@app.screen`. Numbered pages, including the SDK About page when enabled, keep their existing order and indices. Named pages follow in declaration order.
- Use letters, digits, underscores, and hyphens in names. Start and end with a letter or digit and use single separators. The C name is uppercase with hyphens converted to underscores. Names that produce the same C symbol fail the build.
- `app.reserve_text(*slots)` and `app.reserve_int(*slots)` hold numbered slots for code outside the layout, such as a `phone_text(0, ...)` call. Declare each reservation once. The compiler already reserves numbered bindings it finds on any page or variant, including paths written as model strings.
- Named values take the lowest free ID in their own text or integer range. Int 3 is reserved for navigation. Text 3 is available to the card app. The build fails if slots run out or a screen in a named layout binds the same model value more than 32 times.
- The build and live preview report the assigned IDs, binding counts for each screen and variant, and any host version required by the layout. Extended integer slots (4–6), extended text slots (6–9), or more than eight pages need FruitBasket 0.2. Calling `phone_page()` from C also needs FruitBasket 0.2 and a single-screen app.

The existing numbered layout and C APIs still work. If you add or reorder declarations, rebuild the C app with the new header so its IDs match the layout.
