# -*- coding: utf-8 -*-
"""最小 GSV-TTS-Lite /tts/stream 模拟服务（SSE + base64 float32），
用于在没装 TTS 时验证 C++ 客户端解码与拼接。
"""
import base64
import json
import math
import struct
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

RATE = 32000


def tone(seconds=0.35, freq=440.0, amp=0.25):
    n = int(RATE * seconds)
    return [amp * math.sin(2 * math.pi * freq * i / RATE) for i in range(n)]


class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def do_GET(self):
        if self.path in ("/", "/docs"):
            body = b"mock gsv"
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        else:
            self.send_error(404)

    def do_POST(self):
        n = int(self.headers.get("Content-Length", 0))
        raw = self.rfile.read(n)
        try:
            req = json.loads(raw)
        except Exception:
            req = {}
        with open("logs/mock_tts_request.json", "w", encoding="utf-8") as f:
            json.dump(req, f, ensure_ascii=False, indent=2)

        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Cache-Control", "no-cache")
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()

        def send(text):
            data = text.encode()
            self.wfile.write(("%X\r\n" % len(data)).encode() + data + b"\r\n")
            self.wfile.flush()

        total = 0.0
        for i, f in enumerate((440.0, 554.0, 659.0)):
            samples = tone(0.35, f)
            payload = struct.pack("<%df" % len(samples), *samples)
            chunk = {
                "audio": base64.b64encode(payload).decode(),
                "sample_rate": RATE,
                "duration": len(samples) / RATE,
                "subtitles": [],
                "text": "片段%d" % i,
            }
            send("event: audio\ndata: " + json.dumps(chunk, ensure_ascii=False) + "\n\n")
            total += len(samples) / RATE
        send("event: done\ndata: " + json.dumps({"total_duration": total}) + "\n\n")
        self.wfile.write(b"0\r\n\r\n")
        self.wfile.flush()


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8000
    ThreadingHTTPServer(("127.0.0.1", port), H).serve_forever()
