# Charla (`aos.charla`)

A chat with language models over the network: Anthropic, OpenAI,
OpenRouter, Groq, Gemini, Mistral, DeepSeek, or a model running on a
computer of the LAN with Ollama, LM Studio or llama.cpp's server. The
answer is drawn as it arrives. "Chat" in English and German.

![A conversation](../../docs/img/app-charla.png) ![The services](../../docs/img/app-charla-ajustes.png)
![The saved conversations](../../docs/img/app-charla-conversaciones.png)

![Lying down](../../docs/img/land-charla.png)

## What it does

- **The conversation:** typed with the on-screen keyboard or a USB or
  Bluetooth one; the answer comes word by word and, once it ends, is drawn
  with a little of its Markdown understood (code blocks in a mono font on a
  darker box, list bullets, bold and inline code marks taken out). The send
  button turns into a stop button while it writes: stopping closes the
  connection, so a paid service stops generating too, and keeps what came
  with "(cortado)". Holding a message copies it.
- **Conversations** are saved on the card and listed newest first (☰); +
  starts a new one. Up to the last 60 messages or 48 KB of them go with
  each request.
- **Services** (⚙): any number of them, each with a protocol, an address,
  a model and a key. "Ver los modelos del servicio" asks the service for its
  list. Presets for the services above; "Otro" for anything that speaks
  OpenAI's protocol. **Instructions for the model** (a system prompt) are
  shared by all of them.
- **The portal's page** (`web/charla.js`, `#charla`): the services, their
  keys typed comfortably on a computer, the instructions, and the
  conversations to read, download as Markdown or delete.

## By voice

The microphone button records until a pause (or a tap, or 30 s) and sends
the recording as a WAV to the speech-to-text service chosen in the settings:
any with OpenAI's `POST <url>/audio/transcriptions` (OpenAI's
`gpt-4o-mini-transcribe`, Groq's `whisper-large-v3-turbo`, a whisper server
on the LAN). Its text goes as the next message, and that answer is read out
loud (`aos_hal_say`, `docs/VOICE.md`). A pause is 1.2 s below three times the
room's level (measured in the first 300 ms, kept between 300 and 1200 RMS),
after at least 0.3 s of voice. Tapping an answer reads it; "Leer las
respuestas en voz alta" reads them all. The upload is binary:
`aos_hal_http_request_bin()` (firmware of 2026-12-08).

## The two protocols

| | OpenAI's | Anthropic's |
|---|---|---|
| Request | `POST <url>/chat/completions` | `POST <url>/messages` |
| Key | `Authorization: Bearer <key>` (none for a LAN server without one) | `x-api-key: <key>`, `anthropic-version: 2026-10-21` |
| Body | `model`, `stream: true`, `messages` with the instructions as a `system` message | `model`, `max_tokens: 16000`, `stream: true`, `system`, `messages` |
| Stream | `data: {...}` with `choices[0].delta.content`, then `data: [DONE]` | `content_block_delta` / `text_delta`; `message_delta` (its `stop_reason`), `message_stop`, `error` |
| Models | `GET <url>/models`, every `id` | the same |

OpenAI's covers OpenAI, OpenRouter, Groq, Mistral, DeepSeek, Gemini's
compatible endpoint (`…/v1beta/openai`), Ollama (`http://<computer>:11434/v1`),
LM Studio (`:1234/v1`) and llama.cpp's server. A model that thinks before
answering (Anthropic's) streams its thinking as other events, which are not
shown: there is a pause before the first word. A server that ignores
`stream` and answers one JSON works too. Two messages in a row from the same
side (a question whose answer failed) go as one.

The answer is read with `aos_hal_http_request_stream()` and
`aos_hal_http_read()` (`aos_hal.h`): **firmware of 2026-12-08 or later**.
It waits up to two minutes for the first byte (a model on a computer may be
loading) and keeps up to 4 MB of the stream (~16 000 tokens).

## Where things are

| | |
|---|---|
| `/data/charla/servicios.txt` | `id\|kind\|name\|url\|model`, one service a line; no keys |
| `/data/charla/ajustes.txt` | `activo=<id>`, `voz=0\|1`, `stt=<id>`, `stt_modelo=<model>`, `sistema=<instructions, escaped>` |
| `/data/charla/chats/<n>.txt` | `T <title>`, then `U <text>` / `A <text>`, `\n` escaped |
| preference `chl_key_<id>` | each service's key, in the board's preferences |

**Keys** never touch the card for long and never come back out: the page
writes `/data/charla/clave.txt` (`<id>`, a line break, the key), and the app
(when it is open, within a second) moves it into the preference and deletes
the file. An empty key deletes the preference (a service deleted from the
page). The preference's name has `key` in it, so a backup without a
passphrase leaves it out (`docs/BACKUP.md`). The app reads the two text files
again when the page changes them.

## Testing

Never against a real service with the user's key: `tools/fake_llm.py`
speaks both protocols (streams, errors, a 401 for a wrong key, a model that
fails, a slow first byte) on the Mac.

```bash
python3 tools/fake_llm.py --port 8391 --delay 60          # key: sk-fake
cd sim && cmake -B build-charla -DCMAKE_BUILD_TYPE=Release -DP4OS_SIM_APPS="hello_app;charla" \
  && cmake --build build-charla -j8
# a service at http://127.0.0.1:8391/v1 in sim_fs/data/charla/servicios.txt,
# its key through sim_fs/data/charla/clave.txt ("1\nsk-fake"), then:
P4_SIM_HTTP_LOCAL=1 P4_SIM_PREFS=<scratch>/prefs.txt P4_SIM_PORTAL_PORT=8093 ./build-charla/p4os_sim
```

With the simulator's portal, `POST /api/clip {"text": "...", "paste": true}`
types into the focused field, and `/api/touch` taps.

```bash
tools/build_apps.sh charla      # apps/charla/build/charla.so, ~40 KB
```
