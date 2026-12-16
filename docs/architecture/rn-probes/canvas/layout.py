from pathlib import Path
import os, sys
sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'sdk/layout'))
from phonekit import App, look
from phonekit.look import pt
from phonekit.ui import LP, image, label, stack

reader = os.getenv('T3_READER') == '1'
name = 'T3 Code' if reader else 'Canvas'
app = App(name=name, header=not reader, slug='t3reader' if reader else 'rncanvas', glyph='APP_ICON_CONTACTS_SMALL',
          description='Chat with T3 Code' if reader else 'React Native layout and scroll test', **look.app_args())
look.use(app, {0: name, 1: name})


@app.screen
def home():
    return look.group('Demo', [look.cell('ROW_Show', 'Chats' if reader else 'Open threads', ev='SHOW', sep=False)])


@app.page(1)
def viewport():
    blank = Path(sys.argv[1] if len(sys.argv) > 1 else 'build') / 'blank.png'
    if reader:
        from phonekit.portrait import portrait
        return portrait(app, blank)
    texture = app.picture(str(blank.resolve()), 256, slot='canvas')
    return stack('STACK_Canvas', [
        image('IMG_Canvas', texture, LP(pt(256), pt(256), ha='HALIGN_CENTER')),
        label('TXT_Help', 'Up / Down to scroll', 'WIDGET_SUBHEADER_TEXT', LP(ha='HALIGN_CENTER'),
              color=look.INK, size=pt(16)),
        label('TXT_Filter', 'Left for all   Right for active', 'WIDGET_SUBHEADER_TEXT', LP(ha='HALIGN_CENTER'),
              color=look.GRAY, size=pt(14)),
        look.group('Back', [look.cell('ROW_Back', 'Back', ev='BACK', text_color=look.LINK, sep=False)]),
    ], LP(m=(0, pt(10), 0, 0)), padding=pt(7))


if __name__ == '__main__':
    app.main()
