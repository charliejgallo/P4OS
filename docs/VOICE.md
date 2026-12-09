# Voice

The board speaks since 2026-12-08: `aos_hal_say()`, the PicoTTS engine and
voices on the card. What is planned next (a wake word, speech to text over
the network, Charla by voice) is in `docs/plan/IA-LOCAL.md`.

## The voices

Two files a language in the card's `/tts`, named as the Android sources name
them; the board picks a language's two by their prefix:

| Language | Files | Size |
|---|---|---|
| castellano | `es-ES_ta.bin`, `es-ES_zl0_sg.bin` | 0.86 MB |
| English (US) | `en-US_ta.bin`, `en-US_lh0_sg.bin` | 1.4 MB |
| English (UK) | `en-GB_ta.bin`, `en-GB_kh0_sg.bin` | 1.0 MB |
| Deutsch | `de-DE_ta.bin`, `de-DE_gl0_sg.bin` | 1.1 MB |
| français | `fr-FR_ta.bin`, `fr-FR_nk0_sg.bin` | 1.2 MB |
| italiano | `it-IT_ta.bin`, `it-IT_cm0_sg.bin` | 0.88 MB |

There is no Portuguese voice. "en" is en-US, or en-GB when only that one is
there. They come with esp-picotts (`pico/lang`, Apache-2.0); they are not in
git. **Since 0.39.0 the Store offers them** as parts of the system (`Voz en
castellano`, `English voice`... in `store/system.json`, `sys-voice-<code>`):
the files are assets of the release (`voz_es_es_ta.bin`...) that go to
`tts/` with their Android names, a path the Store accepts since that
firmware (`sys_allowed()` in `aos_store.c`). en-GB is not offered.

## How it works (`components/aos_hal/aos_tts.c`)

- `aos_hal_say(text)` speaks in the system's language (the `lang`
  preference); `aos_hal_say_lang(text, "es")` (or `"es-ES"`) in another.
  Both queue the text (16 KB at most) and return at once, false with no
  voice for that language. `aos_hal_say_stop()` cuts it, `aos_hal_say_busy()`
  says whether it talks, `aos_hal_say_has(lang)` whether the voice is there.
- The first word reads the voice into PSRAM and starts the engine (1.1 MB of
  working memory, PSRAM too); 30 s of quiet let all of it go.
- One task (12 KB of stack, PSRAM) feeds the text and writes 16 kHz mono to
  the streaming speaker, keeping half a second queued there so a stop is
  heard at once. It opens the speaker only if nobody has it: an app that
  holds it keeps it and nothing is said. Music pauses and comes back, as for
  any app's sound.
- Markdown's marks and emoji are left out before speaking.

## Trying it

```bash
curl -X POST http://p4os.local/api/say -d '{"text": "Hola, soy la placa.", "lang": "es"}'
curl -X POST http://p4os.local/api/say -d '{"stop": true}'
curl http://p4os.local/api/say          # {"busy": false, "voices": ["es-ES", "en-US"]}
tests/tts_host/run.sh <dir with the voices> es-ES "Hola." out.wav     # on the Mac
```

Charla reads an answer when it is tapped, or every answer with "Leer las
respuestas en voz alta" in its settings, choosing the voice by the answer's
words (`guess_lang`, `apps/charla/main/charla.c`).
