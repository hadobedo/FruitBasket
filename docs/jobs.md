# Background work and the app's lifecycle

Use `phone_job` for slow work so button presses still register. [Starter](../apps/starter/app.c) counts primes in a job and updates the screen when it finishes. Rebuild your app with SDK 0.3.0 or newer.

## Lifecycle

What runs when, in one app process:

1. **`app_init()`**, once. There may be no host (phoned) and no game yet. Set values, read settings, start jobs.
   Values set here go out once the host has the app.
2. **The main loop**, about 10 times a second, until the app leaves. Everything below runs on this one thread, one at
   a time, so they never need locks between them:
   - `app_tick(now)`
   - `app_event(ev)`: buttons, pages, `PHONE_EV_SHOWN` / `_HIDDEN`, `PHONE_EV_GAME`, `PHONE_EV_TEXT`
   - jobs' `done` callbacks (below)
3. **`app_stop()`**, if the app has one, when it leaves: the `stop` trigger (uninstall, the store's Stop, or
   [closing when the player leaves](apps.md#closing-when-the-player-leaves)), or a newer run of the same app took over.
   First its jobs are cancelled and their `done` callbacks run, then `app_stop`. A normal stop saves settings. A superseded copy leaves them to the new owner. It isn't
   called when the process is killed or crashes, so don't keep anything there that must survive that.

The host and the game come and go while the loop runs:

- `phone_live()` is 1 once the host has the app and the game's phone is ready. It doesn't mean the app is on screen.
- `phone_shown()` is 1 while the app's screen is up (`PHONE_EV_SHOWN` / `PHONE_EV_HIDDEN` when it changes). It's -1 on
  hosts older than 0.2.4, which can't tell.
- `PHONE_EV_GAME`: the game closed or restarted. Drop anything you kept about the old one.
- If the host restarts, the client registers again and sends every value again by itself. You don't need to do anything.

## Background work

Anything slow (downloads, big files, `phone_native`) shouldn't run in `app_tick` or `app_event`, because the phone
stops answering until it returns. Hand it to a job:

```c
struct songs { int n; char title[32][64]; };

static void *fetch_songs(void *arg) {          // on a worker thread: no phone_text / phone_list_* here
    struct songs *s = calloc(1, sizeof *s);
    for (...) {
        if (phone_job_cancelled()) break;       // the player left: stop early
        ...
    }
    return s;                                   // handed to on_songs
}
static void on_songs(void *result, int status, void *arg) {   // on the main loop, like app_event
    struct songs *s = result;
    if (status == PHONE_JOB_DONE && s) show_songs(s);         // phone_list_row(...), phone_text(...)
    free(s);                                                   // always: cancelled ones too
}

void app_event(int ev) {
    if (ev == PHONE_EV_PAGE(PAGE_SONGS)) {
        int id = phone_job_for(PAGE_SONGS + 1, fetch_songs, NULL, on_songs);
        phone_text(TXT_STATUS, id > 0 ? "Loading..." : "Busy, try again");
    } else if (ev >= PHONE_EV_PAGE(0) && ev < PHONE_EV_PAGE(16)) phone_job_cancel_owner(PAGE_SONGS + 1);   // left it
}
```

The rules:

- **`work` must not change the screen.** No `phone_text`, `phone_int`, `phone_list_*`, `phone_page`, pictures or
  audio. Return what it found and show it in `done`. Logging, settings, files, `phone_game_read` and `phone_native`
  are all fine on a worker.
- `done` runs once on the main loop for each accepted job unless the worker outlives shutdown. Use
  `done` to free `arg` and `result`, also when `status` is `PHONE_JOB_CANCELLED`. A job cancelled
  before it started gets `result` NULL.
- **If `phone_job` fails** (a negative `PHONE_JOB_*`), nothing runs and `done` never comes: free `arg` yourself.
- **Copy what the job needs into `arg`.** Don't let `work` read app variables the main loop keeps changing.
- **Up to 16 jobs at once** (`PHONE_JOBS_MAX`), counting queued, running and finished ones whose `done` hasn't run
  yet. Past that `phone_job` returns `PHONE_JOB_BUSY` at once and takes nothing. Show it, or try again on a later tick.
- **One worker** by default: jobs run one after another, in the order they were started. An app that really needs
  more can build with `CFLAGS += -DPHONE_JOB_WORKERS=2` (up to 4); then jobs can finish out of order.
- `done` callbacks come in the order jobs finished, up to 8 per loop pass, usually within a tick of finishing.
- `done` may start the next job. Starting and cancelling also work from any thread.
- Give blocking calls a time limit (a socket timeout, `PHONE_NATIVE_WAIT`). A job that never returns holds the only
  worker, and every later job waits behind it. Something long-lived, like a server connection that stays open, needs a
  thread of its own and not a job.

### Cancelling

- `phone_job_cancel(id)` cancels one job. `phone_job_for(owner, ...)` tags a job with an owner (any number but 0, for
  example a page's number + 1), and `phone_job_cancel_owner(owner)` cancels all of that owner's jobs at once.
- A queued job never runs. A running job keeps running, but `phone_job_cancelled()` turns 1 inside it, so it can stop
  early. A job that already finished, with its `done` still to come, gets `PHONE_JOB_CANCELLED` instead of
  `PHONE_JOB_DONE`.
- Cancel work the player stopped waiting for, like a page they left. Don't cancel work they asked for and expect to
  finish, like an install or a message they sent.
- `phone_jobs_pending(owner)` says how many of that owner's jobs haven't had their `done` yet (`-1`: every job). Use it
  for a "Loading..." line.

### When the app stops

New jobs get `PHONE_JOB_STOPPED`. Queued jobs are cancelled without running. Running jobs see
`phone_job_cancelled()` and get up to 2 seconds to return (`-DPHONE_JOB_STOP_WAIT_S=...` to change that). Then every
finished job's `done` runs with `PHONE_JOB_CANCELLED`, and then `app_stop`. A job that still hasn't returned is left
behind (the log says so) and ends with the process. Its `done` and the app’s `app_stop` are skipped so cleanup cannot free data still in use.

```c
void app_stop(void) {               // optional
    phone_audio_close(g_audio);
    phone_pref_set_int("volume", g_volume);   // saved right after
}
```

## Older apps

Nothing changes for them. An app that doesn't use jobs gets no worker thread, and an app without `app_stop` builds
and runs as before. The one catch: an app that already has its own function named `app_stop`, `phone_job` or
`phone_job_for` (or other `phone_job*` names) needs to rename it before it builds with this SDK.

## Worker stack size

The PS5 tested here gave new threads 64 KiB by default. For a library that needs more,
set `APP_CFLAGS += -DPHONE_JOB_STACK_BYTES=2097152` before including `sdk/app.mk`
to request 2 MiB per worker. If the platform rejects the size, the SDK returns
`PHONE_JOB_FAILED` instead of falling back to a smaller stack. This does not change
the main thread or threads created by the library.
