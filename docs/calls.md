# App calls at a glance

An app starts before it has a host or game. In `app_init`, load settings and set initial values. The client registers,
gets the host's capabilities and sends the screen. `phone_live()` means the phone is ready. To check whether the
player can see your app, use `phone_shown()`. Treat −1 as unknown. The player can leave and return many times
without starting a new process.

The client calls `app_event` for input and `app_tick` for regular updates. A host restart can cause registration
and value delivery to repeat. Keep commands such as sending a message separate from drawing the current state.
On `PHONE_EV_GAME`, discard state that belonged to the previous game.

Use the app loop for UI calls, including setters made before registration. “Worker” below means the call can wait
long enough to hold up the loop. “Local” means you don't need a particular host version. Check capabilities after
registration and again after a host change. The names in the table omit the `phone_` prefix.

| Calls | Host or check | Where and when it finishes | Result or fallback |
| --- | --- | --- | --- |
| `int`, `text` | Basic slots on all hosts, extended slots need 0.2 and `PH_CAP_EXT` | Loop, cached until sent | Latest value wins. Use the generated Needs screen for missing slots |
| `page` | 0.2, `PH_CAP_EXT` | Loop, page event later | Older hosts ignore it |
| `card_hotkey`, `card_show` | Card app | Loop, next update | Only one card at a time |
| `list_count`, `list_row`, `list_value`, `list_focus`, `lists_supported` | 0.2.9, `PH_CAP_ROWS` | Loop, cached rows and focus request | Unsupported lists use the Needs screen |
| `host_caps`, `live`, `focused`, `shown` | Last host reply, shown needs 0.2.4 and `PH_CAP_SHOWN` | Loop, immediate | Mask, ready flag, grid focus, visibility or −1 |
| `require`, `needs`, `variant` | Local | Loop, deferred registration | A missing requirement for 3 s shows Needs. Variant changes wait until the app loses focus |
| `now`, `dir` | Local | Any thread, immediate | Wall time in seconds or app folder |
| `repeat` | Local | Loop, during event | Repeat count |
| [`job`, `job_for`](jobs.md) | Local | Any thread, work on a worker, completion on the app loop | Positive job ID or negative error. Rejected jobs have no callback |
| `job_cancel`, `job_cancel_owner`, `jobs_pending`, `job_cancelled` | Local | Any thread, check cancellation inside work | Cancel by ID returns 0 or −1. Group cancel and pending return counts. Running work stops cooperatively |
| `log`, `trigger` | Local | File I/O | Log a line or consume a trigger once |
| `pref_int`, `pref_text`, `pref_set_int`, `pref_set_text`, `pref_save` | Local | Any thread, first read and explicit save can wait for disk | Getters use fallback. Set and save return 0 or −1. Autosave after 0.5 s |
| `picture`, `frame`, `sync_frames` | Moving pictures need 0.2.4, check `PH_CAP_LIVE`, `PH_CAP_COMMIT` and `PH_CAP_COMMIT_64K` | Loop, no display acknowledgement | Picture and frame return 0 or −1. Use a still on old hosts |
| `live_picture_supported`, `live_picture_visible`, `pad_state` | 0.2.4, live page, visibility and pad capabilities | Loop, immediate | 0 when unavailable. Consume presses only while visible |
| `audio_open`, `audio_write`, `audio_pause`, `audio_close` | 0.2.8, `PH_CAP_AUDIO` | Loop, nonblocking send | Handle or −1. Write returns accepted frames, 0 if dropped or paused, −1 for invalid arguments. Pause and close return 0 or −1 |
| `open_url`, `notify` | Local PS5 services | Synchronous system request | 0 submitted. Notify returns −2 when rate limited |
| `toast`, `help_text`, `toasts_supported` | 0.2.9, `PH_CAP_TOAST` | Support check immediate. Worker for requests, up to three 800 ms waits | 0 accepted or `PHONE_TOAST_*`. Use a system popup for important notices |
| `text_input`, `text_input_result` | 0.2.9, supported game and keyboard | Loop, 0 starts input, negative error immediately. Read result on `PHONE_EV_TEXT` | `PHONE_TEXT_*`. Keep the previous draft on cancel |
| `game_pid`, `game_version`, `game_supported` | PID needs 0.2, version check local | Loop, cached | 0 PID, empty version or −1 if unknown |
| `game_read`, `game_write` | Known game PID | Any thread, synchronous copy | `PHONE_GAME_*` |
| `sym`, `syms_ready` | 0.2.9, checked game table | Check readiness before lookup | 0 if unavailable |
| `native` | 0.2.9, `PH_CAP_NATIVE` | Worker, default 20 s game wait plus up to 3 s for delivery | `PHONE_NATIVE_*`. Timeout doesn't guarantee the operation never started |
| `code_alloc`, `data_alloc`, `code_write`, `rodata_write`, `hook_write`, `code_status` | 0.2, hook requests need 0.2.9 and `PH_CAP_HOOKW` | Serialize on a worker. Up to four waits of 300 ms per request, 1.3 s each for data allocation | Address or 0, writes return `PH_CODE_*`. Status describes the last operation |

For logs, include [phone_status.h](../sdk/runtime/phone_status.h). Use the helper for the call you made.
`phone_text_status_name(-2)` gives `PHONE_TEXT_NOGAME` while `phone_toast_status_name(-2)` gives
`PHONE_TOAST_LIMITED`. Use `phone_job_status_name` for negative submission errors and completion status, never a positive job ID. The other helpers are `phone_game_status_name`, `phone_native_status_name` and
`phone_code_status_name`. Unknown values return `"UNKNOWN"`.

See [phone.h](../sdk/runtime/phone.h) for signatures and [Writing an app](apps.md) for examples.
