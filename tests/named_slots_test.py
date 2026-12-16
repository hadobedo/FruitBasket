import contextlib
import io
import os
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'sdk' / 'layout'))
from phonekit import App, look, ui
from phonekit.game import find, kid, text
from phonekit.rbftree import parse


def binding_paths(tree):
    return [text(kid(n, 'Path')) for n in find(tree, lambda n: n[1] == 'BindingSetup')]


class NamedSlotsTest(unittest.TestCase):
    def setUp(self):
        for registry in (ui.EVENTS, ui.LINKS, ui.EXT, ui.ROWS, ui.PAGE_MAP):
            registry.clear()
            self.addCleanup(registry.clear)
        scratch = os.environ.get('TMPDIR') or str(Path.home() / '.cache' / 'tmp')
        self.out = Path(self.enterContext(tempfile.TemporaryDirectory(dir=scratch)))
        self.log = io.StringIO()
        self.enterContext(contextlib.redirect_stdout(self.log))

    def app(self, **kwargs):
        return App('Named Slots', 'slots', 'APP_ICON_CONTACTS_SMALL', **kwargs)

    def test_shared_allocation_across_pages_variants_and_preview(self):
        app = self.app(parents={'details': 4})
        status = app.text('current-status')
        volume = app.int('volume', max=10)
        app.reserve_text(1)
        app.reserve_int(1)
        alternate = False
        old_path = ui.TEXT(0)

        @app.variant
        def variant(on):
            nonlocal alternate
            alternate = on

        @app.screen
        def home():
            return ui.stack('Home', [
                ui.label('Status', binding=ui.bind_text(status)),
                ui.label('Numbered', binding=ui.bind_text(old_path)),
                ui.panel('DetailsLink', [], behaviors=ui.page_link('details')),
            ])

        @app.page('details')
        def details():
            return ui.label('Volume', binding=ui.bind('RawText', volume))

        @app.page(4)
        def numbered():
            return ui.label('NumberedInt', binding=ui.bind('RawText', ui.INT(0 if alternate else 2)))

        self.assertEqual(app.preview_values({status: 'Ready', volume: 7, old_path: 'Old'}),
                         {ui.TEXT(2): 'Ready', ui.INT(4): 7, old_path: 'Old'})
        _, preview = app.preview_screen()
        app.build(self.out)
        header = (self.out / 'app_gen.h').read_text()
        for macro in ('TXT_CURRENT_STATUS 2', 'INT_VOLUME 4', 'PAGE_DETAILS 2'):
            self.assertIn('#define ' + macro + '\n', header)
        self.assertIn('#define APP_REQ_HOST 0 ', header)
        self.assertIn('max 10', self.log.getvalue())
        self.assertIn('needs FruitBasket 0.2.0: int 4', self.log.getvalue())

        for suffix in ('', '_v1'):
            _, tree = parse((self.out / 'rbf' / ('screen%s.rbf' % suffix)).read_bytes())
            self.assertIn(ui.TEXT(2), binding_paths(tree))
            self.assertIn(ui.INT(4), binding_paths(tree))
            self.assertFalse(any(p.startswith('FruitBasketNamed.') for p in binding_paths(tree)))
        _, normal = parse((self.out / 'rbf' / 'screen.rbf').read_bytes())
        self.assertEqual(binding_paths(preview), binding_paths(normal))
        hashes = [text(n) for n in find(normal, lambda n: n[1] == 'HashParameter')]
        self.assertIn('PAGE_2', hashes)
        self.assertIn('PAGE_1', hashes)
        before = (self.out / 'screen.h').read_bytes()
        app.build(self.out)
        self.assertEqual(before, (self.out / 'screen.h').read_bytes())

    def test_named_page_with_header_buttons(self):
        for styled in (False, True):
            with self.subTest(styled=styled):
                app = self.app(about={'by': 'Test'})
                if styled:
                    look.use(app, {0: 'Home', 'settings': 'Settings'})

                @app.screen
                def home():
                    return ui.label('Home', 'Home')

                @app.page('settings')
                def settings():
                    return ui.stack('Settings', [ui.label('Title', 'Settings'), app.back_button()])

                app.build(self.out)
                screen = (self.out / 'rbf' / 'screen.rbf').read_bytes()
                self.assertIn(b'BTN_About_settings', screen)
                self.assertIn(b'BTN_Back_settings', screen)

    def test_mixed_multi_screen_names_keep_separate_files(self):
        app = self.app(single=False)

        @app.screen
        def home():
            return ui.panel('Link', [], behaviors=ui.page_link('details'))

        app.page(2)(lambda: ui.label('Numbered'))
        app.page('details')(lambda: ui.label('Named'))
        app.build(self.out)
        self.assertTrue((self.out / 'rbf' / 'screen_p2.rbf').is_file())
        self.assertTrue((self.out / 'rbf' / 'screen_p_details.rbf').is_file())
        self.assertIn('#define PAGE_DETAILS 2\n', (self.out / 'app_gen.h').read_text())

    def test_card_slot_is_only_available_to_card_apps(self):
        for card, expected in ((False, 4), (True, 3)):
            with self.subTest(card=card):
                app = self.app(card=card)
                app.reserve_text(0, 1, 2)
                status = app.text('status')
                app.screen(lambda: ui.label('Status', binding=ui.bind_text(status)))
                app.build(self.out)
                self.assertIn('#define TXT_STATUS %d\n' % expected, (self.out / 'app_gen.h').read_text())

    def test_duplicate_names_and_reservations(self):
        app = self.app()
        app.text('current-status')
        with self.assertRaisesRegex(ValueError, 'duplicate slot symbol TXT_CURRENT_STATUS'):
            app.text('current_status')
        app.page('sub-page')(lambda: None)
        with self.assertRaisesRegex(ValueError, 'duplicate slot symbol PAGE_SUB_PAGE'):
            app.page('sub_page')(lambda: None)
        app.page(2)(lambda: None)
        with self.assertRaisesRegex(ValueError, 'duplicate reservation for page 2'):
            app.page(2)(lambda: None)
        app.reserve_int(0)
        with self.assertRaisesRegex(ValueError, 'duplicate reservation for int slot 0'):
            app.reserve_int(0)
        with self.assertRaisesRegex(ValueError, 'invalid int slot 3'):
            app.reserve_int(3)

    def test_exhausted_slots_fail_before_writing(self):
        app = self.app()
        app.reserve_int(0, 1, 2, 4, 5)
        volume = app.int('volume')
        app.screen(lambda: ui.label('Volume', binding=ui.bind('RawText', ui.INT(6))))
        with self.assertRaisesRegex(ValueError, 'no free int slots for INT_VOLUME'):
            app.build(self.out)
        self.assertFalse((self.out / 'app_gen.h').exists())

    def test_extended_named_page_navigation(self):
        app = self.app()
        app.screen(lambda: ui.panel('Link', [], behaviors=ui.page_link('extra')))
        for n in range(1, ui.NPAGES):
            app.page(n)(lambda: ui.label('Numbered'))
        app.page('extra')(lambda: ui.label('Extra'))
        app.build(self.out)
        header = (self.out / 'app_gen.h').read_text()
        self.assertIn('#define PAGE_EXTRA 8\n', header)
        self.assertIn('#define APP_REQ_HOST 0 ', header)

    def test_named_page_overflow_counts_numbered_and_about(self):
        app = self.app(single=False, about=True)
        app.screen(lambda: ui.label('Home'))
        for n in range(1, ui.ABOUT):
            app.page(n)(lambda: ui.label('Numbered'))
        app.page('extra')(lambda: ui.label('Extra'))
        with self.assertRaisesRegex(ValueError, 'at most 8 pages'):
            app.build(self.out)

    def test_binding_limit_for_named_values(self):
        app = self.app(single=False)
        status = app.text('status')

        @app.screen
        def screen():
            return ui.stack('Labels', [
                ui.label('Status%d' % i, binding=ui.bind_text(status)) for i in range(33)
            ])

        with self.assertRaisesRegex(SystemExit, 'more than 32 bindings'):
            app.build(self.out)


if __name__ == '__main__':
    unittest.main()
