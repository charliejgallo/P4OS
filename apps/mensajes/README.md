# Mensajes (`aos.mensajes`)

An unofficial client for Telegram with the person's own account: the chat
list, the conversations, photos, reactions and notifications of new
messages, on the board and from the phone through the portal. It speaks
Telegram's own protocol, **MTProto 2.0, written in C** for the P4: no TDLib
(it does not fit), no server in the middle.

"Mensajes" is a working name. Telegram's API terms ask that an unofficial
client use neither its logo nor the name "Telegram" alone: the icon and the
name are the app's own, and "for Telegram" is said in the description.

![The chats](../../docs/img/app-mensajes.png) ![A group, with a photo, reactions and a reply](../../docs/img/app-mensajes-chat.png)

![Lying down: the list and the chat side by side](../../docs/img/land-mensajes.png)

![The portal's page](../../docs/img/web-mensajes.png)

(The people, chats and photos in the pictures are made up by the fake server,
`tools/fake_telegram.py`.)

## What it does

- **Signing in:** the app's keys first (an `api_id` and an `api_hash` of
  the person's own, free at my.telegram.org, "API development tools";
  typed on the board or on the portal's page), then the number, the code
  (to the Telegram app or by SMS, call or e-mail) and the two-step
  password when the account has one. A session closed from another
  device (`AUTH_KEY_UNREGISTERED`, `SESSION_REVOKED`) goes back to signing
  in. A number with no account is told to create it in the official app.
- **The chats:** private chats, groups and channels with their photo, the
  last message ("Ana: ...", ✓/✓✓ for ours), the unread count, pins and
  muted chats; more as the list scrolls; a search by name as you type, and
  ✓ on the keyboard searches the messages and contacts on Telegram.
- **A chat:** bubbles with the sender's name in groups, the day's labels,
  replies (the quoted message), forwards ("Forwarded from"), edited marks,
  reactions, the views of a channel's posts, read ticks, "typing…", service
  messages ("Diego joined with a link"). Older messages load when the list
  reaches the top. A long press opens the message's sheet: the reactions
  (the same one again takes it away), reply, forward (to any chat),
  copy, edit (our own text) and delete (for everyone when it is ours).
- **Writing:** the system keyboard or a USB/Bluetooth one, an emoji panel,
  "typing…" sent while writing, and a photo from the card (the JPEGs of the
  photos folder, with what is typed as its caption).
- **Media:** photos in the bubble and big in the viewer (decoded by the
  HAL, the P4's JPEG engine on the board); documents, voice messages and
  videos are downloaded to `<card>/Mensajes` with their progress; stickers
  are drawn as the pictures they are (WebP with its transparency, see
  "Stickers"), big when touched; animated ones (Lottie, WebM) as their
  thumbnail.
- **Voice messages play** on the board: the play/pause button in the
  bubble, its progress bar and time (downloaded to the card first when they
  are not there yet). They stop when the chat is left or the app closed;
  while one plays with the app behind, the open speaker keeps the app
  alive.
- **In the background:** the app stays alive when left
  (`AOS_APP_FLAG_BACKGROUND`), its connection open, and a new message
  arrives as a notification (`aos_ui_notify`, since firmware 0.37: the
  banner, the centre and the lock screen, under the system's policy; not
  for muted chats, nor for the chat open in front) and as the unread count
  on the icon. One notification per chat: its key is the chat ("u:123"),
  so a new message takes the last one's place, and it goes when the chat
  is read, here or on another device (`aos_ui_notify_withdraw`). Touching
  it opens that chat (the same text is its argument, taken in `show()`
  with `aos_ui_take_open_arg`); right after a cold start the history waits
  for the chat list, which brings the chat's access hash. It can start
  with the board (Settings).
- **Settings:** the account, notifications on/off, start with the board,
  the photo cache (count, size, empty it), the memory it holds, the server,
  log out.
- **The portal's page** (`web/mensajes.js`): the list and a chat side by
  side (one after the other on a phone), with photos and reactions, and a
  box to answer; opening a chat there opens it on the board too. The app's
  keys can be typed there instead of on the board. It works over the live
  channel (`aos_hal_live_*`) while the app is open: the messages never touch
  the card on their way to the browser.

## The protocol

| Layer | Where | What |
|---|---|---|
| Transport | `mj_mtp.c` | TCP (`aos_hal_tcp_*`), the "intermediate" framing; a 4-byte negative packet is the server's transport error (-404: unknown key, a new one is made) |
| Auth key | `mj_mtp.c`, `make_key` | `req_pq_multi`, pq split by Pollard-Brent, `p_q_inner_data_dc` under RSA_PAD with Telegram's key (fingerprint `d09d1d85de64fd85`), `req_DH_params`, the answer checked (SHA-1, nonces, the known 2048-bit safe prime, g and g_a ranges), `set_client_DH_params`, `new_nonce_hash1`. ~150 ms on the computer |
| Messages | `mj_mtp.c` | AES-256-IGE with msg_key from SHA-256 (MTProto 2.0), 12-1024 bytes of padding, msg_id from the server's clock (learnt in the handshake and from `bad_msg_notification` 16/17), seqno, acks within a second or with the next request, containers both ways, `gzip_packed` anywhere, salts (`bad_server_salt`, `new_session_created`), pings with `ping_delay_disconnect` |
| Requests | `mj_mtp.c` | each waits for its `rpc_result`; sent again after a new salt, a clock fix, a lost connection (up to four times), `FLOOD_WAIT_X` up to a minute and 5xx errors; every request goes in `invokeWithLayer(initConnection(...))` until the server has answered one of the session |
| Data centres | `mj_api.c` | starts at DC 2, `PHONE_MIGRATE_X` / `USER_MIGRATE_X` move the home; a photo on another DC is fetched there after `auth.exportAuthorization` / `importAuthorization`, and `FILE_MIGRATE_X` is followed. A second connection closes after a minute idle (the HAL has four TCP slots for the whole system) |
| Updates | `mj_api.c` | `updateShort*`, `updates`, `updatesCombined` with pts and seq checked; a gap asks `updates.getDifference` (slices followed), `updates.getState` at start and every ten minutes (the way a session closed elsewhere is noticed) |
| Two-step password | `mj_crypto.c`, `mj_srp` | `account.getPassword`, SRP as core.telegram.org/api/srp (PBKDF2-HMAC-SHA512 with 100 000 rounds, Monocypher's SHA-512), `auth.checkPassword`; a fresh `srp_B` for every try |

**TL without TL by hand.** `tools/tl_subset.py` cuts from the published
schema (Telegram Desktop's `api.tl` and `mtproto.tl`, **layer 234**) the
functions of `tools/wanted.txt` and every constructor their arguments and
answers can carry: 1064 combinators in `tools/schema/layer234.tl`.
`tools/tl_gen.py` turns that into C tables (`main/tl_schema.c`, ~80 KB) and
constants (`TLC_message`, `TLN_id`), and `main/mj_tl.c` reads and writes
any of them by walking the tables: fields are asked for by name
(`tl_i(msg, TLN_id)`), flags are worked out from the optional fields set.
The fake server and the tests read the same subset with
`tools/tl_schema.py`. A newer layer is `tl_subset.py` on a newer `api.tl`
and `tl_gen.py` again.

**The cryptography is the app's own** (`mj_crypto.c`): the firmware lends
the apps SHA-256 and Monocypher, but none of mbedTLS (no AES, SHA-1 nor
bignum in the symbol table). So SHA-1, AES-256 with T-tables and IGE, a
bignum with Montgomery's exponentiation (window of four bits), pq, PBKDF2
and SRP are here in plain C. 2048-bit exponentiation: 34 ms on the Mac;
on the board, untried (estimated 0.3-0.6 s; a handshake does three).

**What is kept** (`mj_api.h`): preferences `msj_apiid`, `sec_msj_hash`,
`msj_dc`, `sec_msj_ak1..5` (the auth keys), `msj_dcok`, `msj_self`,
`msj_logged`, `msj_notif`; the secrets start with `sec_`, so a backup
without a passphrase leaves them out (docs/BACKUP.md). Files:
`<data>/mensajes/cache/` (avatars, photos, thumbnails; 48 MB at most, the
oldest go first), `<data>/mensajes/state.txt` (pts, qts, date, seq),
`<card>/Mensajes/` (what the person downloads), and
`<data>/mensajes/servidor.txt` only for a test server.

## Voice messages

Telegram's voice messages are Ogg Opus. The firmware lends the apps no Opus
decoder (esp_audio_codec's objects are not position-independent and cannot
go into a .so), so the app carries **libopus 1.5.2's decoder, fixed point,
nothing else** (`main/opus`, `main/opus/VENDOR.md`). `main/mj_ogg.c` reads
the Ogg pages (OpusHead's pre-skip and gain, packets across pages, the end
trimmed by the last granule position) and `main/mj_voice.c` plays: a thread
of its own (32 KB of stack in PSRAM) decodes 20 ms at a time at 24 kHz
(enough for a voice, half the work of 48) into the streaming speaker
(`aos_hal_spk_*`), never more than 300 ms ahead of what was heard, so a
minute of voice is never held decoded. The decoder and its buffers are
56 KB while a note plays. The board's GCC calls two libgcc helpers for the
decoder that the firmware does not lend, `__ashrdi3` and `__clzsi2`:
`main/mj_libgcc.c` has them, in 32-bit operations (checked against the
compiler's on 2 million cases).

| | |
|---|---|
| `mensajes.so` before the decoder | 221 188 bytes (216 KB) |
| `mensajes.so` with it | 339 976 bytes (332 KB), +116 KB |
| one second of voice decoded, on the Mac (`tests/test_voice`) | 1.6 ms at 24 kHz, 1.9 ms at 48 kHz |
| the same, in the simulator's player (with its thread) | 3-5 ms |
| against ffmpeg's libopus decoding of the same file | the same samples, 77 dB signal-to-noise |
| on the board | **85-87 ms of one core per second of voice**, measured on 2026-11-29 (two notes of 2.5 and 4.1 s), 56 KB of decoder state |

The board's figure is a guess from the Mac's, for a 360 MHz RV32 core
without a vector unit; the player logs the real one at the end of every
note (`voice: N ms decoded in M ms of the CPU`). Tried in the simulator
against the fake server, whose voice message is now real Ogg Opus (made
with the computer's speech synthesis and ffmpeg): it downloads and plays
whole, pause holds the bar, it plays on to the end, and leaving the chat
stops it. Not tried: the board's speaker, and closing the app while a
note plays (the same stop as leaving the chat, from `destroy()`).

```
ffmpeg -c:a libopus -i v.ogg -f s16le -ac 1 -ar 48000 v.s16
make -C apps/mensajes/tests OUT=<scratch>/t voice VOICE=v.ogg REF=v.s16
```

## Stickers

Telegram's stickers are WebP with an alpha channel, and so are the
thumbnails of the animated ones; the board's picture decoder
(`aos_hal_image_decode`) reads JPEG, PNG and BMP. On the board the
thumbnails failed (`img: cannot decode .../t...m.jpg`: WebP bytes under a
`.jpg` name) and the bubble fell back to the emoji. So the app carries
**libwebp 1.5.0's decoder** (`main/webp`, `main/webp/VENDOR.md`: VP8, VP8L,
alpha; no encoder, no animation), and `main/mj_img.c` sends a file to it
when its first bytes say `RIFF....WEBP`, whatever its name. libwebp scales
while decoding (a 512 px sticker shown at 200 px never exists whole) into
LVGL's ARGB8888, so the chat shows through a sticker's corners. Stickers'
files are cached as `.webp` now: the sticker itself (`cache/s<id>.webp`,
for a static one; a few tens of KB, sharper than the 128 px thumbnail, and
the one the big view shows when it is touched) or its thumbnail
(`cache/t<id>m.webp`, for an animated one).

The board's GCC asks for one more libgcc helper the firmware does not lend,
`__bswapsi2` (libwebp's bit reader), now in `main/mj_libgcc.c`, and
libwebp's `assert()`s are compiled out (`NDEBUG`: `__assert_func` is not in
the table either).

| | |
|---|---|
| `mensajes.so` before libwebp | 339 976 bytes (332 KB) |
| `mensajes.so` with it | 417 652 bytes (408 KB), +76 KB |
| against Pillow's decoding (its own libwebp), `tests/test_webp` | the same bytes, for a lossy sticker with alpha (512 px), a lossless one (320 px) and an opaque one (128 px) |
| decoding on the Mac | 6.3 ms for the 512 px lossy one, 0.5 ms for the 320 px lossless one |

Tried in the simulator against the fake server, whose sticker is now a
WebP of our own drawing (a cat's face with a transparent background and
half-transparent cheeks), 512 px, with a lossless 128 px WebP thumbnail:
it is drawn with its transparency over the chat, touching it shows it
big, a long press still opens the message's sheet. Not tried: the board,
an animated sticker's thumbnail (the same path: the bytes decide), and
how long a sticker takes to decode on the P4.

```
make -C apps/mensajes/tests OUT=<scratch>/t webp
```

## Memory

Everything is PSRAM: the app's allocations go through `mj_malloc`
(`heap_caps_malloc(MALLOC_CAP_SPIRAM)` on the board), which also counts
them; Settings shows the count.

Measured in the simulator against the fake server, after signing in and
opening four chats with photos: **156 KB** held by the protocol and the
store (**peak 286 KB**, while the chat list's answer is read), **710 KB**
of decoded pictures (avatars and the photos of the bubbles; up to 6 MB, the
least recently used one that nothing shows goes first), and the system
counted **1047 KB** of PSRAM for the app when it was left. The code is the
.so's **216 KB**. A real account with hundreds of chats holds more in the
store (a few hundred bytes a chat, ~1 KB a message of the open chat); the
board's number is still to be measured.

## Testing

Nothing here was tried against Telegram's servers, production or test:
everything ran against the fake.

```
make -C apps/mensajes/tests OUT=<scratch>/t test   # crypto and TL against vectors
tools/fake_telegram.py --port 19443 --control 19450 \
    --client-config <data>/mensajes/servidor.txt --state <scratch>/fake.json
make -C apps/mensajes/tests OUT=<scratch>/t cli
MJ_PREFS=<scratch>/p.txt <scratch>/t/mj_cli <data>/mensajes app 12345 00112233445566778899aabbccddeeff \
    phone +99966123456 code 12345 password pescado dialogs open c 3001 fetch-photos
```

- **Vectors** (`tests/vectors.py` makes `tests/vectors.h`, from the
  standards and the Python reference `tools/mtproto_ref.py`, never from the
  C): SHA-1 (FIPS 180), AES-256 (FIPS 197), IGE, msg_key and the AES
  key/iv both ways, auth_key_id, the handshake's temporary key and
  `new_nonce_hash1`, RSA_PAD with Telegram's key, DH, pq (core.telegram.org's
  example and two more), PBKDF2-HMAC-SHA512, SRP (A and M1), gzip, TL read
  and written byte for byte as Python does. 37 checks, all pass.
- **The fake server** (`tools/fake_telegram.py`) speaks the protocol for
  real with its own RSA key (its public half goes into `servidor.txt`, the
  only way the app trusts another key): three data centres, the account on
  DC 1 and some photos on DC 3; the code 12345 and the password
  "pescado"; chats with text, a photo, reactions, a reply, a forward, an
  edit, a voice message, a sticker, a document, a service message; a
  contact who answers (typing first, then reading); `--chatter N` for
  someone writing every N seconds, and a control port (`say`, `gap`,
  `revoke`). `--lang en` for the screenshots.
- **Tried with `mj_cli` and in the simulator:** the whole sign-in with
  `PHONE_MIGRATE_1`, a wrong code, the two-step password; a restart with the
  keys kept (no handshake; the first request meets `bad_server_salt`);
  the fake restarted without the keys (-404, a new key, back to signing
  in); a clock 15 minutes off (`bad_msg_notification` 17, fixed); dialogs,
  history, sending and the answer arriving live, reply, edit, delete,
  reaction (and taking it away), forward, a photo uploaded and shown,
  photos from DC 3 (export/import, `FILE_MIGRATE_3`), avatars, a voice
  message and a document to the card, a channel (read-only composer),
  search, a pts gap (getDifference), the session revoked elsewhere (back to
  signing in), the notification with the app in the background (touching
  it opens the chat, also with the app closed; two messages of a chat
  leave one notification; reading the chat takes it away), both
  orientations, the portal's page in dark, light and phone width.
  `mj_cli` ends every run with 0 bytes held.

## Not done yet

- **Tried against Telegram itself:** only the person can, with their
  account, on the board. What only the real server can say: that layer 234
  and our `initConnection` are accepted, that the production key and DC
  addresses are the right ones, a real `PHONE_MIGRATE`, the code's
  delivery, SRP with the real `p` and `g`, `FILE_MIGRATE` to the media DCs,
  `gzip_packed` answers of real size, the update flow of a busy account,
  and how long the handshake and SRP take on the P4.
- **Animated stickers** (Lottie's `.tgs`, WebM video) do not move: their
  first frame, the WebP thumbnail, is shown; an animated WebP shows the
  sticker's emoji.
- **Not handled:** creating an account, the QR login, secret chats, calls,
  sending documents or voice, polls (shown as their question), forum
  topics, folders, the "obfuscated" transport (for networks that block
  MTProto) and proxies, message formatting (bold, links: shown as plain
  text), editing captions, the online status sent by us, a channel's own
  pts gaps (`updates.getChannelDifference` is in the subset but not called).
- **One chat at a time** is kept in memory; the chat list and the cache of
  pictures survive, the messages are asked again on opening.
