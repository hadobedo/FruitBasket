# FruitBasket SDK

For installing FruitBasket or getting apps, see the [main guide](../README.md).

Start with **[C and Phonekit](../docs/apps.md#your-first-app)** for menus, lists and settings. Python builds the
screens. C handles events and changes values. You can [preview screens and test logic](../docs/desktop.md)
before installing a console toolchain.

Use **[React Native](react-native/README.md)** if you want to write JSX and draw your own screen.
[RN Notes](../examples/rnnotes) runs without a companion app. The renderer supports a subset
of React Native. It needs the PS5 toolchain even for initial setup. It isn't bundled with FruitBasket.

## Find an example

| Try this | Follow the code |
| --- | --- |
| Update a counter or progress bar | [Hello World](../apps/hello/app.c) and [named values](../docs/named-slots.md) |
| Save settings and run slow work | [Starter walkthrough](../docs/apps.md#walk-through-starter), [pages](../docs/pages.md) and [jobs](../docs/jobs.md) |
| Keep selection across list updates | [List Demo test](../apps/listdemo/test.c) |
| Accept or cancel text | [Keyboard Test](../apps/imetest/test.c) or [JSX input](react-native/README.md#keyboard) |
| Check what an older host supports | [Call reference](../docs/calls.md) and [public header](runtime/phone.h) |
| Add a menu to an existing payload | [Payload menus](../docs/menus.md) |

## Keeping an app up to date

A FruitBasket update on the console does not rebuild your app. If your app uses a new SDK feature, check which SDK actually built the installer. For example, an old SDK can build Gully Bird and ignore its close-on-exit flag.

- Pin a [released SDK](https://github.com/hadobedo/FruitBasket/releases) for normal builds. Record the commit in your app's submodule or the tag in its checkout step.
- In CI, also build against the latest stable release on a schedule. Print the tag and commit, run your tests and keep the installer as a test artifact. Skip drafts and prereleases.
- Before tagging your app, compare its pin with the latest release. Update the pin and test a clean build first. Keep the app version separate from the SDK version. Bump the app version when you [ship the new installer](../docs/store.md).
- Test the oldest host you support. The SDK you build with and the minimum host your app needs can differ.

For a submodule named `FruitBasket`, run these from your app's repo with a clean submodule checkout. Review the change with your app edits.

```sh
git submodule update --init FruitBasket
git -C FruitBasket fetch origin --tags
git -C FruitBasket checkout --detach v0.3.0
git add FruitBasket
git diff --cached --submodule=short -- FruitBasket
```

## Moving from 0.2.x

1. Keep your slug, numbered bindings and existing C callbacks. Rebuild with the new SDK to pick up client changes.
   Run `make -C apps/myapp clean` then `make check APP=myapp` from the repo root, substituting your folder.
2. Convert one binding at a time. Replace `TEXT(0)` with a path from `app.text('status')` and use
   `phone_text(TXT_STATUS, ...)` in C. [Reserve numbers used only in C](../docs/named-slots.md)
   before allocating names. Rebuild layout and C together whenever declarations change.
3. Move slow work into [jobs](../docs/jobs.md) as needed. Update the screen in the completion callback.
   Check [capabilities and return values](../docs/calls.md) before relying on newer host services.
4. Add a [desktop test](../docs/desktop.md#test-app-logic) before running `make test APP=myapp`.
   Verify focus, closing and reopening, and saved settings on your oldest supported host.
   Raise your app version before [publishing](../README.md#publish-your-app).
5. An app people only open now and then can give its slot back when they leave it:
   [`App(close_on_exit=True)`](../docs/apps.md#closing-when-the-player-leaves). Leave it off for anything that works
   in the background.

## When something goes wrong

- Wrong text after a layout edit? Clean and rebuild the whole app. Compare the slot summary with your C constants.
- Missing preview PNG? Open the HTML directly or install Chromium. Preview shows sample data, not a running app.
- App built but doesn't appear? Check that FruitBasket is running, the slug is unique and there's room among
  the eight apps (FruitBasket's Installed says Waiting, and Stop on another app makes room). An app that closed
  when you left it says Stopped: Start brings it back. Check the app log in `/data/fruitbasket/apps/<slug>/`.
- Store skips an update? Run `make check APP=myapp REPO=../FruitBasket-repo` against your local repo copy.

See [release checks](../docs/plans/0.3.0-checks.md) for hardware coverage and outstanding work.
