#!/usr/bin/env python3
"""
A make-believe LLM service, for the chat app (apps/charla) and the firmware's
streaming requests (aos_hal_http_request_stream); standard library only.
Nothing here talks to a real service.

    tools/fake_llm.py [--port 8090] [--key sk-fake] [--delay 40] [--first 0]

It speaks the two protocols the app does, over HTTP/1.1:

- OpenAI's (what OpenRouter, Groq, Mistral, DeepSeek, Gemini's compatible
  endpoint, Ollama, LM Studio and llama.cpp's server speak too):
  GET /v1/models and POST /v1/chat/completions, with "stream": true as
  server-sent events in chunks ("data: {...}", then "data: [DONE]") or
  without it as one JSON. The key goes as "Authorization: Bearer <key>".
- Anthropic's: GET /v1/models and POST /v1/messages, the stream as its
  events (message_start, content_block_delta with text_delta, message_delta,
  message_stop, a ping between them). The key goes as "x-api-key".

Speech to text, OpenAI's way: POST /v1/audio/transcriptions, multipart with
"model" and "file" (a WAV): it answers {"text": "..."} saying how long the
recording was (whisper-1, gpt-4o-mini-transcribe, whisper-large-v3-turbo;
any other model is a 404).

A wrong or missing key answers 401 with each one's error JSON, and a model
called "fail-500" a 500. The reply is made up from the last user message:
it quotes it back with a bit of Markdown (a list, bold, code), one word per
event every --delay ms, after --first seconds of silence (a model that
loads). "long" in the message makes it ~600 words. Everything asked is
printed, the key masked.

    curl -N localhost:8090/v1/chat/completions -H 'Authorization: Bearer sk-fake' \\
         -d '{"model":"fake-mini","stream":true,"messages":[{"role":"user","content":"hola"}]}'
"""
import argparse
import json
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

MODELS = ["fake-mini", "fake-large", "fake-vision", "fail-500"]
ARGS = None


def reply_words(messages):
    last = ""
    for m in messages:
        if m.get("role") == "user":
            c = m.get("content")
            if isinstance(c, list):
                c = " ".join(p.get("text", "") for p in c if isinstance(p, dict))
            last = c or ""
    n = len(messages)
    text = (f"You said: **{last[:200]}**\n\n"
            f"This is the fake model answering message {n} of the conversation. "
            "Here is a list:\n\n- one ítem with ñ and ü\n- two 🙂\n\n"
            "And some code:\n\n```c\nint main(void) { return 0; }\n```\n\nThat is all.")
    if "long" in last.lower():
        text += "\n\n" + " ".join(f"word{i}" for i in range(600)) + "."
    out, word = [], ""
    for ch in text:          # words with their trailing spaces and line breaks, as a model streams
        word += ch
        if ch in " \n":
            out.append(word)
            word = ""
    if word:
        out.append(word)
    return out


class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *a):
        pass

    def key_ok(self, anthropic):
        got = self.headers.get("x-api-key", "") if anthropic else \
            self.headers.get("Authorization", "").removeprefix("Bearer ").strip()
        return got == ARGS.key

    def send_json(self, code, obj):
        b = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def chunk(self, s):
        b = s.encode()
        self.wfile.write(b"%x\r\n" % len(b) + b + b"\r\n")
        self.wfile.flush()

    def error(self, anthropic, code, msg):
        if anthropic:
            self.send_json(code, {"type": "error", "error": {"type": "authentication_error" if code == 401
                                                                     else "api_error", "message": msg}})
        else:
            self.send_json(code, {"error": {"message": msg, "type": "invalid_request_error",
                                            "code": "invalid_api_key" if code == 401 else "server_error"}})

    def do_GET(self):
        anthropic = "x-api-key" in self.headers or "anthropic-version" in self.headers
        if self.path.rstrip("/") not in ("/v1/models",):
            return self.send_json(404, {"error": {"message": "not found"}})
        print(f"GET {self.path} ({'anthropic' if anthropic else 'openai'})", flush=True)
        if not self.key_ok(anthropic):
            return self.error(anthropic, 401, "invalid x-api-key" if anthropic else "Incorrect API key provided")
        if anthropic:
            self.send_json(200, {"data": [{"type": "model", "id": m, "display_name": m.title()} for m in MODELS],
                                 "has_more": False})
        else:
            self.send_json(200, {"object": "list", "data": [{"id": m, "object": "model", "owned_by": "fake"}
                                                            for m in MODELS]})

    def transcribe(self, raw):
        ctype = self.headers.get("Content-Type", "")
        if "boundary=" not in ctype:
            return self.send_json(400, {"error": {"message": "not multipart"}})
        b = ("--" + ctype.split("boundary=", 1)[1].strip('"')).encode()
        fields, wav = {}, None
        for part in raw.split(b)[1:]:
            if part.startswith(b"--"):
                break
            head, _, body = part.partition(b"\r\n\r\n")
            body = body[:-2] if body.endswith(b"\r\n") else body
            name = head.split(b'name="', 1)[1].split(b'"', 1)[0].decode() if b'name="' in head else ""
            if name == "file":
                wav = body
            else:
                fields[name] = body.decode(errors="replace")
        model = fields.get("model", "")
        secs = 0.0
        if wav and wav[:4] == b"RIFF" and wav[8:12] == b"WAVE":
            rate = int.from_bytes(wav[24:28], "little")
            secs = int.from_bytes(wav[40:44], "little") / 2 / max(rate, 1)
        print(f"POST /v1/audio/transcriptions model={model} wav={len(wav or b'')} bytes ({secs:.1f} s)", flush=True)
        if not self.key_ok(False):
            return self.error(False, 401, "Incorrect API key provided")
        if model not in ("whisper-1", "gpt-4o-mini-transcribe", "whisper-large-v3-turbo"):
            return self.send_json(404, {"error": {"message": f"The model `{model}` does not exist"}})
        if not wav or not secs:
            return self.send_json(400, {"error": {"message": "Invalid file format."}})
        self.send_json(200, {"text": f"Esto lo dije por el micrófono durante {secs:.1f} segundos."})

    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0") or 0)
        if self.path.rstrip("/") == "/v1/audio/transcriptions":
            return self.transcribe(self.rfile.read(n))
        try:
            req = json.loads(self.rfile.read(n) or b"{}")
        except ValueError:
            return self.send_json(400, {"error": {"message": "bad JSON"}})
        path = self.path.rstrip("/")
        anthropic = path == "/v1/messages"
        if path not in ("/v1/messages", "/v1/chat/completions"):
            return self.send_json(404, {"error": {"message": "not found"}})
        msgs = req.get("messages", [])
        stream = bool(req.get("stream"))
        model = req.get("model", "?")
        sysp = req.get("system") if anthropic else next((m.get("content") for m in msgs
                                                         if m.get("role") == "system"), None)
        print(f"POST {path} model={model} stream={stream} messages={len(msgs)} "
              f"system={str(sysp)[:40]!r} max_tokens={req.get('max_tokens')} "
              f"last={str(msgs[-1].get('content') if msgs else '')[:60]!r}", flush=True)
        if not self.key_ok(anthropic):
            return self.error(anthropic, 401, "invalid x-api-key" if anthropic else "Incorrect API key provided")
        if model == "fail-500":
            return self.error(anthropic, 500, "the fake model fell over")
        if anthropic and not req.get("max_tokens"):
            return self.error(anthropic, 400, "max_tokens: Field required")
        words = [w for w in reply_words([m for m in msgs if m.get("role") != "system"])]
        time.sleep(ARGS.first)
        if not stream:
            text = "".join(words)
            if anthropic:
                return self.send_json(200, {"id": "msg_fake", "type": "message", "role": "assistant", "model": model,
                                            "content": [{"type": "text", "text": text}], "stop_reason": "end_turn",
                                            "usage": {"input_tokens": 10, "output_tokens": len(words)}})
            return self.send_json(200, {"id": "chatcmpl-fake", "object": "chat.completion", "model": model,
                                        "choices": [{"index": 0, "message": {"role": "assistant", "content": text},
                                                     "finish_reason": "stop"}],
                                        "usage": {"prompt_tokens": 10, "completion_tokens": len(words)}})
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Cache-Control", "no-cache")
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()
        t0 = time.time()
        try:
            if anthropic:
                self.chunk("event: message_start\ndata: " + json.dumps(
                    {"type": "message_start", "message": {"id": "msg_fake", "type": "message", "role": "assistant",
                                                          "model": model, "content": [],
                                                          "usage": {"input_tokens": 10, "output_tokens": 1}}}) + "\n\n")
                self.chunk('event: content_block_start\ndata: {"type":"content_block_start","index":0,'
                           '"content_block":{"type":"text","text":""}}\n\n')
                self.chunk('event: ping\ndata: {"type": "ping"}\n\n')
                for w in words:
                    time.sleep(ARGS.delay / 1000)
                    self.chunk("event: content_block_delta\ndata: " + json.dumps(
                        {"type": "content_block_delta", "index": 0,
                         "delta": {"type": "text_delta", "text": w}}) + "\n\n")
                self.chunk('event: content_block_stop\ndata: {"type":"content_block_stop","index":0}\n\n')
                self.chunk("event: message_delta\ndata: " + json.dumps(
                    {"type": "message_delta", "delta": {"stop_reason": "end_turn"},
                     "usage": {"output_tokens": len(words)}}) + "\n\n")
                self.chunk('event: message_stop\ndata: {"type":"message_stop"}\n\n')
            else:
                for i, w in enumerate(words):
                    time.sleep(ARGS.delay / 1000)
                    delta = {"content": w}
                    if i == 0:
                        delta["role"] = "assistant"
                    self.chunk("data: " + json.dumps({"id": "chatcmpl-fake", "object": "chat.completion.chunk",
                                                      "model": model, "choices": [{"index": 0, "delta": delta,
                                                                                   "finish_reason": None}]}) + "\n\n")
                self.chunk("data: " + json.dumps({"id": "chatcmpl-fake", "object": "chat.completion.chunk",
                                                  "model": model, "choices": [{"index": 0, "delta": {},
                                                                               "finish_reason": "stop"}]}) + "\n\n")
                self.chunk("data: [DONE]\n\n")
            self.wfile.write(b"0\r\n\r\n")
            self.wfile.flush()
            print(f"  streamed {len(words)} words in {time.time() - t0:.1f} s", flush=True)
        except (BrokenPipeError, ConnectionResetError):
            print("  the client went away (stopped)", flush=True)


def main():
    global ARGS
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", type=int, default=8090)
    ap.add_argument("--key", default="sk-fake")
    ap.add_argument("--delay", type=int, default=40, help="ms between words")
    ap.add_argument("--first", type=float, default=0, help="seconds before the first byte of the answer")
    ARGS = ap.parse_args()
    srv = ThreadingHTTPServer(("0.0.0.0", ARGS.port), H)
    print(f"fake LLM on :{ARGS.port} (key {ARGS.key[:3]}..., OpenAI and Anthropic protocols)", flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        sys.exit(0)


if __name__ == "__main__":
    main()
