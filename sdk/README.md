# FruitBasket SDK

[Installing FruitBasket on your PS5?](../README.md#install)

## Pick an example

| Build | Start here | Run from the repo root |
| --- | --- | --- |
| C | [Starter](../docs/apps.md#your-first-app) saves a setting and runs a background job | `make test APP=starter` |
| React Native | [RN Notes](../examples/rnnotes) shows images and scrolls through notes | `make -C examples/rnnotes test` |
| Both | [Hello World 0.2.0](../apps/hello/README.md) shares a counter between two tabs | `make -C apps/hello HYBRID=1 test` |

For Starter, install Make, a C compiler and Python 3 with NumPy and Pillow. For either JSX example, follow the [React Native setup](react-native/README.md#build-a-standalone-app) first.

The two-tab example needs this branch. The [v0.3.0 release](https://github.com/hadobedo/FruitBasket/releases/tag/v0.3.0) includes the C-only Hello World.

## Find what you need

- [Preview and test on your PC](../docs/desktop.md) · [Publish an app](../docs/store.md)
- [C reference](../docs/apps.md#layoutpy) · [JSX reference](react-native/reference.md) · [Add a React Native page to a C app](react-native/README.md#react-native-on-a-page-of-a-c-app)
- [Pages](../docs/pages.md) · [Named values](../docs/named-slots.md) · [Lists](../apps/listdemo/test.c) · [Keyboard](../apps/imetest/test.c)
- [Background jobs](../docs/jobs.md) · [Close on exit](../docs/apps.md#closing-when-the-player-leaves) · [Payload menus](../docs/menus.md)
- [Host support](../docs/calls.md) · [C header](runtime/phone.h)

## Keeping an app up to date

Updating FruitBasket on the PS5 leaves your app’s code unchanged. Rebuild your installer to pick up SDK changes.

1. Pin a [released SDK](https://github.com/hadobedo/FruitBasket/releases) for normal builds. Test the latest stable release separately in CI.
2. Before tagging, update the pin and test a clean build on the oldest host you support. Print the SDK tag and commit in CI.
3. Bump your app’s version and [publish the new installer](../docs/store.md).

For a clean submodule named `FruitBasket`, replace `v0.3.0` with the release you want.

```sh
git submodule update --init FruitBasket
git -C FruitBasket fetch origin --tags
git -C FruitBasket checkout --detach v0.3.0
git add FruitBasket
git diff --cached --submodule=short -- FruitBasket
```

## Moving from 0.2.x

Keep the slug, callbacks and numbered bindings. Clean and rebuild the app. If you switch to [named slots](../docs/named-slots.md), reserve any numbers used only in C first. Rebuild the layout and C code together.

## When something goes wrong

- **Wrong text** — Clean and rebuild. Compare the generated slot names with your C constants.
- **Missing preview image** — Open the HTML directly or install Chromium.
- **Missing icon** — Check **Installed**. For **Stopped**, choose **Start**. For **Waiting**, stop another app. Eight apps can run at once, including FruitBasket.
- **Store skips an update** — Run `make check APP=myapp REPO=../FruitBasket-repo` against your local store checkout.

App logs are in `/data/fruitbasket/apps/<slug>/`.
