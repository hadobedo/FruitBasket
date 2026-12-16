#!/usr/bin/env python3
"""Two pages with a saved setting and a background job."""
import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../sdk/layout'))
from phonekit import App, look
from phonekit.ui import LP, bind_text, stack

app = App(author='Nicks_Works', name='Starter', slug='starter', glyph='APP_ICON_AI_ASSISTANT_SMALL',
          version='0.1', description='Count primes up to a limit you can change', **look.app_args())
look.use(app, {0: 'Starter', 1: 'Settings'})

result = app.text('result')
limit = app.text('limit')
settings_status = app.text('settings_status')


@app.screen
def home():
    rows = look.group('Count', [
        look.cell('ROW_Count', 'Count primes', ev='STARTER_COUNT', text_color=look.LINK),
        look.cell('ROW_Result', 'Result', value_binding=bind_text(result), focus=False),
        look.cell('ROW_Settings', 'Settings', ev='STARTER_SETTINGS', sep=False),
    ])
    return stack('STACK_Home', [rows], LP(), padding=0)


@app.page(1)
def settings():
    rows = look.group('Settings', [
        look.cell('ROW_Limit', 'Count up to', ev='STARTER_LIMIT', value_binding=bind_text(limit)),
        look.cell('ROW_SaveStatus', 'Save status', value_binding=bind_text(settings_status), focus=False),
        look.cell('ROW_Back', 'Back', ev='STARTER_BACK', sep=False),
    ])
    return stack('STACK_Settings', [rows], LP(), padding=0)


if __name__ == '__main__':
    app.main()
