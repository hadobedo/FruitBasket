// Opt-in Circle for React Native apps: Circle goes back a step inside the app, and leaves the app as usual where the
// app has nothing to go back to. Included by client.c when the layout asks for it
// (phonekit.portrait.screen(app, circle=True) declares INT_CIRCLE_APP).
//
// The game's own back (Circle leaves the app for the phone's home screen) stays on page 0, but it is bound to
// INT_CIRCLE_APP: while that int is 1 the back is off and Circle reaches the app through phone_pad_state like any
// other button (input.h gives it as "circle"). Nothing on the host or the game changes: the int is an ordinary app
// int, and the host already puts the app's ints back whenever the app comes on screen.
//
// The app's JS says what it wants after every render: `circleBack = true` while Circle has a step to go back to.
// Without it (every app that never sets it) the int stays 0 and Circle leaves the app exactly as before.
//
// - Taking Circle (0 -> 1) is at once, but presses only reach the app RN_CIRCLE_SETTLE later: before that the game
//   may still have had its back on, and one press must never both leave the app and go back in it.
// - Giving it back (1 -> 0) waits until Circle is up, so the press that went back to the top doesn't also leave.
// - Never a trap: hidden, failed, or a render stuck longer than RN_CIRCLE_STUCK gives Circle back to the game at once.
#pragma once

#ifndef RN_CIRCLE_SETTLE
#define RN_CIRCLE_SETTLE .15
#endif
#ifndef RN_CIRCLE_STUCK
#define RN_CIRCLE_STUCK 2.0
#endif

struct rn_circle {
    int owned;      // what the host was told last: 1 = Circle is the app's
    double since;   // when it last became the app's
};

// usable: the app is on screen, not failed and its render isn't stuck. want: the last render's circleBack.
// held: Circle is down (input.h). Returns 1 when `owned` changed (send it to the host). *deliver: give Circle
// presses to the app now.
static inline int rn_circle_step(struct rn_circle *c, double now, int usable, int want, int held, int *deliver) {
    int was = c->owned;
    if (usable && want && !c->owned) {
        c->owned = 1;
        c->since = now;
    } else if (c->owned && (!usable || (!want && !held))) {
        c->owned = 0;
    }
    *deliver = c->owned && now - c->since >= RN_CIRCLE_SETTLE;
    return c->owned != was;
}
