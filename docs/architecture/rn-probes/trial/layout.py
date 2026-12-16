#!/usr/bin/env python3
"""Opt-in Live chat picture trial."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'sdk' / 'layout'))
from phonekit import App, look
from phonekit.look import pt
from phonekit.ui import LP, bind_text, image, label, stack

app = App(name='Chat View', slug='chatview', glyph='APP_ICON_AI_ASSISTANT_SMALL',
          description='Compare two chat text sizes', **look.app_args())
look.use(app, {0: 'Chat View', 1: 'Text size'})
sample = app.text('sample')


@app.screen
def screen():
    return look.group('Sizes', [
        look.cell('ROW_Small', 'Sample A', value='11 px', ev='SMALL'),
        look.cell('ROW_Large', 'Sample B', value='14 px', ev='LARGE', sep=False),
    ])


@app.page(1)
def chat():
    still = Path(sys.argv[1] if len(sys.argv) > 1 else 'build') / 'small.png'
    texture = app.picture(str(still.resolve()), 256, slot='chat')
    return stack('STACK_Chat', [
        image('IMG_Chat', texture, LP(pt(256), pt(256), ha='HALIGN_CENTER')),
        label('TXT_Sample', 'Sample A', 'WIDGET_SUBHEADER_TEXT', LP(ha='HALIGN_CENTER'),
              color=look.INK, size=pt(17), binding=bind_text(sample)),
        label('TXT_Controls', 'Left: A    Right: B', 'WIDGET_SUBHEADER_TEXT', LP(ha='HALIGN_CENTER'),
              color=look.GRAY, size=pt(15)),
        look.group('Back', [look.cell('ROW_Back', 'Back', ev='BACK', text_color=look.LINK, sep=False)]),
    ], LP(m=(0, pt(12), 0, 0)), padding=pt(8))


if __name__ == '__main__':
    app.main()
