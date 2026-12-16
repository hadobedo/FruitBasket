from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'sdk/layout'))
from phonekit import App, look
from phonekit.look import pt
from phonekit.ui import LP, bind_text, label, stack

app = App(name='React Demo', slug='rndemo', glyph='APP_ICON_AI_ASSISTANT_SMALL',
          description='A counter rendered by React Native', **look.app_args())
look.use(app, {0: 'React Demo'})
slots = [app.text(k) for k in ('title', 'count', 'unit')]


@app.screen
def home():
    labels = [label('TXT_Line%d' % i, lp=LP(ha='HALIGN_CENTER'), size=pt(size),
                    color=color, binding=bind_text(slots[i]))
              for i, (size, color) in enumerate([(20, look.INK), (56, look.LINK), (17, look.GRAY)])]
    return stack('STACK_Counter', labels + [
        look.group('Actions', [look.cell('ROW_Add', 'Add one', ev='ADD', sep=False, text_color=look.LINK)])
    ], LP(m=(0, pt(24), 0, 0)), padding=pt(10))


if __name__ == '__main__':
    app.main()
