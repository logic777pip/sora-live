# -*- coding: utf-8 -*-
"""最小 OpenAI 兼容 SSE 服务，用于在没有 llama.cpp 时验证客户端解析。
用法: python scripts/mock_llamacpp.py [port]
"""
import json
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PIECES = ["……", "嗯。", "坐下吧，", "椅子我刚扫过，", "干净。"]


class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def do_GET(self):
        if self.path == "/health":
            body = b'{"status":"ok"}'
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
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
        with open("logs/mock_llama_request.json", "w", encoding="utf-8") as f:
            json.dump(req, f, ensure_ascii=False, indent=2)

        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Cache-Control", "no-cache")
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()

        def send(obj):
            data = ("data: " + json.dumps(obj, ensure_ascii=False) + "\n\n").encode()
            self.wfile.write(("%X\r\n" % len(data)).encode() + data + b"\r\n")
            self.wfile.flush()

        for p in PIECES:
            send({"choices": [{"index": 0, "delta": {"content": p}, "finish_reason": None}]})
            time.sleep(0.05)
        send({"choices": [{"index": 0, "delta": {}, "finish_reason": "stop"}],
              "usage": {"completion_tokens": 18, "prompt_tokens": 320, "total_tokens": 338}})
        done = b"data: [DONE]\n\n"
        self.wfile.write(("%X\r\n" % len(done)).encode() + done + b"\r\n")
        self.wfile.write(b"0\r\n\r\n")
        self.wfile.flush()


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8080
    ThreadingHTTPServer(("127.0.0.1", port), H).serve_forever()
