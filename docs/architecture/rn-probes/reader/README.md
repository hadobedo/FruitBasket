# T3 Code for FruitBasket

The [phone client](reader.jsx) mounts T3 mobile’s [HomeScreen](home/index.jsx), [ThreadFeed](feed/index.jsx) and [ThreadComposer](composer/index.jsx) through the [FruitBasket React Native SDK](../../../../sdk/react-native/README.md). The [mobile profile](mobile/profile.cjs) uses an unchanged [upstream checkout](https://github.com/pingdotgg/t3code/tree/6805981a7bab4fed548013aa1d05d34622e972d6). The same components run in the [offline mount test](mobile/README.md).

FruitBasket supplies controller navigation, text entry, confirmation menus and networking. The phone mounts five chats or ten transcript rows at a time. Tool summaries appear as text in the feed. The [Android popup menu](https://github.com/pingdotgg/t3code/blob/6805981a7bab4fed548013aa1d05d34622e972d6/apps/mobile/src/components/ui/MenuPopup.android.tsx) uses [FruitBasket’s Compose adapter](../../../../sdk/react-native/compose.jsx).

Open **T3 Code → Open** on the phone.

- Up and Down select chats across projects. Hold to speed up. L1 and R1 jump six chats or scroll a page in a conversation. Right opens the selection. Left goes back.
- Threads open at the latest reply. Scroll up to pause updates. Keep pressing Up at the top to load earlier messages. Press Right to return to the latest reply and resume updates.
- Left returns to the thread list. Left on Chats opens search and filters. Choose **Projects** to show one project, or **All chats / refresh** to reload.

[The React screen](reader.jsx) runs inside the app on the PS5. It checks the open conversation every three seconds while following the latest reply. Messages appear in time order. Long replies continue across screens. Consecutive tool calls share one row. Press Right at the latest reply and choose **Show tool activity** to see individual steps. Choose **Collapse tool activity** to group them again. The portrait layout uses [T3 mobile’s dark theme](https://github.com/pingdotgg/t3code/blob/6805981a7bab4fed548013aa1d05d34622e972d6/apps/mobile/generated-uniwind-themes.css). [Markdown](../../../../sdk/react-native/markdown.jsx) supports headings, emphasis, quotes, lists, code and link destinations. Links do not open. Long or complex sections can fall back to plain text. The font supports printable ASCII.

## Attachments

At the latest reply, press Right and choose **Attachments** to browse files from the loaded conversation. Right opens a [preview](media.jsx) or advances to the next part of a long document. Left returns to the file list.

The app can preview PNG and JPEG images up to 2 MiB and four megapixels, and text, Markdown or JSON up to 64 KiB. Markdown also displays simple tables of two to four columns, task lists and dividers. Use desktop T3 for uploads, videos, PDFs and other unsupported files.

## Navigation and new threads

Press Up on the first chat to focus the bottom bar. Up and Down move between actions. Right selects and Left returns to the list. Press L1 on the first row or R1 on the last to focus the current tab. While the bar is focused, L1 and R1 switch lists directly. In direct mode, tabs remember your selection and filters until you refresh Chats. Select the active tab again to reset its list. On the gateway, Pulls shows chats with linked pull requests. Settings lets you change how tools are grouped and refresh chats.

In [direct mode](#direct-connection-on-a-trusted-lan), choose **New thread**, pick an existing project, provider and model, then enter your first message. Review the project, provider, model and message. Press Right and choose **Create and send**. Cancel is selected first. Editing or cancelling leaves the server untouched.

The phone starts the thread in the project root with approvals required. The [launch request](direct.js) includes the first message. If the connection drops and the launch is unconfirmed, refresh Chats before trying again. The server may have received it.

The phone uses upstream [AndroidWorkspaceNavigation](https://github.com/pingdotgg/t3code/blob/6805981a7bab4fed548013aa1d05d34622e972d6/apps/mobile/src/features/layout/workspace/AndroidWorkspaceNavigation.android.tsx) and its tab reducer. [FruitBasket draws the native bar](mobile/tabs.jsx). Settings apply until the app exits. You can pause live updates, change the default Usage period, check provider status and see connection permissions. Provider and connection details are read-only.

On a direct connection, Usage shows tokens and cost by provider. Press Right on a provider to see costs and tokens by model and day. Press Left for today or the last 7, 30 or 90 days in UTC. Select the same period again to refresh. Issues shows open issues from trackers configured in T3. Press Right for the description and comments, or Left for filters and the next page when available. Press Right in an issue for the next part, earlier comments or a refresh. Long descriptions and comments appear in parts. Where the tracker allows comments, choose Add comment, type your message and review it. Right opens the confirmation menu on Cancel. Choose Post comment to publish. For trackers with two audiences, choose Internal note or Public reply first. If posting is unconfirmed, refresh the issue before trying again.

Pulls lists pull requests from T3. Left filters by state or opens the next page. Right shows the description, branches, file and line counts, review status and up to twelve checks. Press Right again to read the discussion or view the diff. You can comment, approve or request changes when the host allows it. Reviews need a message and a matching head commit. The confirmation menu starts on Cancel.

In Pulls and Issues, press Left to search or filter by involvement. To change an issue’s state, press Right in the issue, select **Change state**, pick one of the tracker’s available states and confirm.

In a thread with a saved checkpoint, open **Thread actions → Thread diff** to read changes through the last available checkpoint. With workspace access enabled, choose **Workspace files** to browse folders and read text or Markdown. Press Right for the next part and Left to go back. Files are read-only.

## Messaging and approvals

With write access, press Right at the latest reply to open thread actions. While reading history, press Right once to return to live updates first.

- Choose **Write a message** to use the PS5 keyboard. If the game keyboard is unavailable, the app shows its own keyboard. Use Up and Down to choose a group, Right to open it, then select a character the same way. Left backs out. Choose Done for a preview. Press Right, choose **Send** or **Edit** with Up or Down, then press Right again. The keyboard accepts up to 255 characters. The preview rejects characters the phone cannot display.
- Select a pending request to read the details. Up and Down scroll. Press Right and choose **Decline** or **Allow once**. The gateway checks that the same request is still pending before forwarding your decision. Use desktop T3 for other requests.
- Left cancels. Both confirmation menus start on **Cancel**. If T3 does not confirm an action, check the thread before trying again.

In direct mode, choose **Thread actions → Choose model** to see models from the thread’s provider. The checkmark marks the current choice. The new choice goes to T3 only when you confirm a message. T3 may keep it for later messages. Leaving the thread drops any unsent choice.

Direct mode displays up to four recent PNG or JPEG previews per page. Images over 2 MiB, over 4096 pixels on either side or over 4 megapixels show a filename instead. Uploads, full-screen viewing, video, touch gestures, new projects and terminal sessions are unavailable.

## Direct connection on a trusted LAN

The PS5 connects straight to T3 at `192.168.1.111:3773`. Keep T3 running on that PC with network access enabled. The Python gateway, a PC terminal and a companion app are unnecessary. The direct build uses [HTTP and WebSocket](direct.h) with [T3 message and approval handling](direct.js) on the console.

**This connection is unencrypted.** Someone who can observe or change LAN traffic could read your messages, steal the token or change a request. The token can operate tasks and change source control, including repositories and pull requests. Use only on a network where you accept that risk. The target is fixed in [direct.h](direct.h).

1. In T3 Settings → Sharing & access → Authorized clients, create a pairing link with only **View environment**, **Operate tasks**, **View diagnostics** and **Change source control**.
2. On the phone, open **T3 Code → Open**. Use Up and Down to select a group, Right to open it, then choose a character the same way. Left goes back or erases a character.
3. After all 12 characters, press Right to connect. The code is masked. Revoke **FruitBasket PS5 LAN** in T3 to remove access.

The token lives in app memory. Closing the phone does not sign out. Pair again after the app exits or the token expires. The standalone app has no renderer idle timeout.

### Build and check direct mode

Follow [Canvas setup](../canvas/README.md) and [the SDK mobile build instructions](../../../../sdk/react-native/README.md) first. From this directory run

```sh
DIRECT=1 ./setup.sh
make test check release
```

Run only `build/t3reader.elf` for a temporary session. Use `build/install-t3reader.elf` to install the app. The [SDK worker](../../../../sdk/react-native/client.c) runs Hermes in the same process. No separate renderer is needed. Desktop tests use [a loopback T3 fixture](direct_fixture.py) on port 43774 and never contact your T3 account.

## Optional HTTPS gateway build

The demo uses a temporary [HTTPS front end](gateway.py) because this LAN server serves only HTTP. The PS5 verifies the certificate and matches the exact pinned leaf before sending any request. The front end listens on 192.168.1.111 port 43773 for up to 30 minutes. Only 192.168.1.110 may connect. The first client to request the project list from that address claims the session using a random device key. Restarting the renderer changes that key. Pair only after the matching console shows the pairing screen. Use a trusted LAN.

The front end exchanges a one-time pairing code on the PC over loopback with T3 at 127.0.0.1 port 3773. It requests `orchestration:read` by default. With `--operate` it also requests `orchestration:operate`. It rejects unexpected grants. The bearer token stays in the front end's memory. The [project list, recent messages and older history routes](https://github.com/pingdotgg/t3code/blob/6805981a7bab4fed548013aa1d05d34622e972d6/packages/contracts/src/environmentHttp.ts) are available in both modes. Write mode adds a single action route for sending messages and responding to supported approvals. The front end reads up to 24 MiB for a conversation page and sends messages, tool summaries, supported approval details, status and a history cursor. Each phone response is limited to 4 MiB. The phone does not need access to the T3 account password. This test depends on the temporary front end running on the PC.

Closing the reader page does not sign out. The last loaded screen can remain in memory after disconnect. Stop the temporary front end and revoke **FruitBasket PS5** or **FruitBasket PS5 reader** under Authorized clients when finished. The renderer exits after 15 minutes without input. The HTTPS certificate lasts one day. The test does not change T3's server settings or install a startup service.

### Build and test the gateway version

Use Python with `websockets>=15` for the test suite and live actions. Follow [Canvas setup](../canvas/README.md) and [the SDK mobile build instructions](../../../../sdk/react-native/README.md) first. Run from this folder. The setup script builds Mbed TLS 3.6.8 for the desktop and console and creates a private test directory under the disk-backed TMPDIR. The PS5 build uses TLS 1.2 and the console RNG. Only the public certificate is embedded.

```sh
./setup.sh
make -C ../canvas READER=1 check-reader build/reader/renderer.elf build/reader/t3reader.elf
```

The checks use synthetic responses on desktop loopback. They cover denied routes and device keys, scope checks, pinned HTTPS, the production React Native JS renderer and navigation, keyboard input, draft editing, cancellation, duplicate frame requests, simulated sends and one-time approvals. The ordinary Canvas build remains separate.

For a live test, start the front end in a private terminal. Keep the terminal open.

```sh
ulimit -c 0
python3 gateway.py "$TMPDIR/rnps5/t3tls/session"
```

For live messages and approvals, add `--operate` to the server command above before starting it. Start the matching renderer and app on the console, then open Projects. Once the phone asks to pair, use **T3 Settings → Connections → Authorized clients** to create a pairing link with **View environment**. Include **Operate tasks** only when running with `--operate`. In another terminal run the command below. The code is read through a hidden prompt and is never passed as a command argument.

```sh
python3 -c 'import getpass; print(getpass.getpass("Device code: "))' |
  python3 gateway.py "$TMPDIR/rnps5/t3tls/session" --pair
```

Press Right on the phone to retry. A new front-end session needs a new pairing code. Rebuild the renderer if the certificate changes.

## PS5 check, December 14, 2026

The portrait build loaded 63 chats across projects on the PS5. Moving through the list, refreshing, opening a thread, scrolling across the middle of the screen and returning to live updates worked. The desktop tests cover send and approval actions for this build. Earlier live tests follow.

Direct mode paired from the D-pad, loaded projects and a live conversation, and displayed new replies with the gateway stopped. The server saw the console connecting directly on port 3773.

### Earlier gateway checks

Both test threads opened in game. The first returned 22 messages and the second returned 38. A new assistant update appeared on the phone without a button press. Holding Up paused updates and loaded another 106 messages from the server.

The 0.2.8 host could not open the game keyboard on this build. The D-pad keyboard sent a test message from the PS5 to a live T3 thread. The message appeared in both clients. Allow once and Decline were checked on the PS5 against separate simulated file-read requests. A supervised agent then requested permission to print `PS5 approval test`. Choosing **Allow once** on the PS5 returned HTTP 200, the command exited with status 0, and the agent confirmed the exact output. Decline was tested only with a simulated request.
