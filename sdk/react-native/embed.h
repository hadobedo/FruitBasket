// React Native on one page of a C app (opt-in: RN_PAGE=<page index> in the app's Makefile, before including
// sdk/react-native/app.mk, and phonekit.portrait.page(app, n) in layout.py). The app keeps its own app.c with
// app_init / app_tick / app_event and hands each call on to the React Native client (client.c built with RN_EMBED):
//
//     void app_init(void)        { ...; rn_embed_init(); }
//     void app_tick(double now)  { ...; rn_embed_state("{\"taps\":3}"); rn_embed_tick(now); }
//     void app_event(int ev)     { ...; rn_embed_event(ev); }
//     void rn_embed_message(const char *message) { ... }   // what the JS sent
//
// The JS reads the state with NativeModules.FruitBasket (from 'react-native'):
//     const state = React.useSyncExternalStore(FruitBasket.subscribe, FruitBasket.getState);   // the parsed JSON
//     FruitBasket.send('tap');                                                                // -> rn_embed_message
//
// The C side owns the state: JS changes it only by sending a message, the app updates its values and publishes the
// new state, and the next frame shows it. rn_embed_message and rn_embed_state both run on the app's main loop (as
// app_tick and app_event do), so the app needs no locks. The page renders only while it's on screen; coming back to
// it renders the state as it is then.
#pragma once

#ifndef RN_EMBED_STATE_MAX
#define RN_EMBED_STATE_MAX 4096   // bytes of state JSON, with its terminator (longer: ignored, logged once)
#endif

void rn_embed_init(void);
void rn_embed_tick(double now);
void rn_embed_event(int ev);
// The state the JS sees, as a JSON text. Copied; a change starts a new frame at once (while the page is on screen).
void rn_embed_state(const char *json);
// The app defines this: one call per FruitBasket.send(message) from the JS (line breaks in it became spaces), on the
// main loop after the frame that sent it.
void rn_embed_message(const char *message);
