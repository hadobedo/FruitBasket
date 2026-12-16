# HomeScreen desktop check

From this folder, after [reader setup](../README.md), run

```sh
make -C ../../canvas READER=1 DIRECT=1 SCREEN=home check-screen paint-screen
```

The list model uses effect 4.2.0, installed by the reader setup.

The test imports [HomeScreen](https://github.com/pingdotgg/t3code/blob/6805981a7bab4fed548013aa1d05d34622e972d6/apps/mobile/src/features/home/HomeScreen.tsx), its list hook, model, and row components directly. It checks three thread titles, an approval label, and the thread IDs passed to the selection callback after moving down and back up.

[The fixture](fixture.jsx) supplies offline state and disables gestures, persistence and workspace actions. The SDK FlatList stands in for AnimatedLegendList. This checks the list inside the route. It doesn't exercise the route header, tabs, live updates or PS5 input.
