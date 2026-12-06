#!/usr/bin/env python3
"""Simple mock server for sv-ctecky2 matching doc/api.md.

All endpoints use HTTP GET with a JSON request body and return a JSON body.

Usage:
    python3 test/mock_server.py --host 0.0.0.0 --port 8080 --key key
"""

import argparse
import json
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

DEFAULT_BALANCE = 1000
TASK_PRICES = {
    "A": 100,
    "B": 200,
    "C": 300,
}

# Pre-populated sample teams. Any unknown team_rfid is auto-created on first use.
INITIAL_TEAMS = {
    "03F78944": {"name": "Alfa", "balance": 1000},
    "04112233": {"name": "Beta", "balance": 250},
}


class MockState:
    def __init__(self, expected_key: str):
        self.expected_key = expected_key
        self.lock = threading.Lock()
        self.teams = {rfid: dict(info) for rfid, info in INITIAL_TEAMS.items()}
        self.history: dict[int, list[tuple[str, str, int]]] = {}

    def get_or_create_team(self, rfid: str) -> dict:
        team = self.teams.get(rfid)
        if team is None:
            suffix = rfid[-4:] if len(rfid) >= 4 else rfid
            team = {"name": f"Tym {suffix}", "balance": DEFAULT_BALANCE}
            self.teams[rfid] = team
            print(f"  [state] Auto-registered team {rfid!r} -> {team}")
        return team


def make_handler(state: MockState):
    class ApiHandler(BaseHTTPRequestHandler):
        def log_message(self, fmt: str, *args) -> None:
            # Suppress default stderr logging; we print structured logs below.
            pass

        def _send_json(self, status: int, payload: dict) -> None:
            raw = json.dumps(payload).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(raw)))
            self.end_headers()
            self.wfile.write(raw)
            print(f"  <- HTTP {status} {payload}")

        def _read_json_body(self) -> dict | None:
            length_hdr = self.headers.get("Content-Length")
            if not length_hdr:
                self._send_json(400, {"error": "Missing Content-Length"})
                return None
            try:
                length = int(length_hdr)
            except ValueError:
                self._send_json(400, {"error": "Invalid Content-Length"})
                return None

            raw = self.rfile.read(length)
            try:
                data = json.loads(raw.decode("utf-8"))
            except (UnicodeDecodeError, json.JSONDecodeError) as exc:
                self._send_json(400, {"error": f"Invalid JSON: {exc}"})
                return None

            if not isinstance(data, dict):
                self._send_json(400, {"error": "JSON body must be an object"})
                return None
            return data

        def do_HEAD(self) -> None:
            print(f"-> HEAD {self.path} (from {self.client_address[0]})")
            self.send_response(200)
            self.send_header("Content-Length", "0")
            self.end_headers()

        def do_GET(self) -> None:
            path = self.path.split("?", 1)[0].rstrip("/")
            print(f"-> GET {path} (from {self.client_address[0]})")

            body = self._read_json_body()
            if body is None:
                return
            print(f"  body: {body}")

            device_id = body.get("device_id")
            device_key = body.get("device_key")
            if not isinstance(device_id, int) or isinstance(device_id, bool):
                self._send_json(400, {"error": "Missing or invalid device_id"})
                return
            if not isinstance(device_key, str):
                self._send_json(400, {"error": "Missing or invalid device_key"})
                return
            if state.expected_key and device_key != state.expected_key:
                self._send_json(403, {"error": "Invalid device_key"})
                return

            with state.lock:
                if path == "/team_info_name":
                    rfid = body.get("team_rfid")
                    if not isinstance(rfid, str) or not rfid:
                        self._send_json(400, {"error": "Missing team_rfid"})
                        return
                    team = state.get_or_create_team(rfid)
                    self._send_json(200, {"team_name": team["name"]})

                elif path == "/team_info_balance":
                    rfid = body.get("team_rfid")
                    if not isinstance(rfid, str) or not rfid:
                        self._send_json(400, {"error": "Missing team_rfid"})
                        return
                    team = state.get_or_create_team(rfid)
                    self._send_json(200, {"team_balance": team["balance"]})

                elif path == "/team_action_buy":
                    rfid = body.get("team_rfid")
                    if not isinstance(rfid, str) or not rfid:
                        self._send_json(400, {"error": "Missing team_rfid"})
                        return

                    counts = {}
                    for letter in ("A", "B", "C"):
                        val = body.get(f"ulohy_{letter}", 0)
                        if not isinstance(val, int) or isinstance(val, bool) or val < 0:
                            self._send_json(400, {"error": f"Invalid ulohy_{letter}"})
                            return
                        counts[letter] = val

                    if sum(counts.values()) == 0:
                        self._send_json(400, {"error": "At least one uloha count must be > 0"})
                        return

                    team = state.get_or_create_team(rfid)
                    total_price = sum(TASK_PRICES[k] * v for k, v in counts.items())
                    desc = " ".join(f"{k}:{v}" for k, v in counts.items() if v > 0)
                    if team["balance"] < total_price:
                        print(f"  [buy] Rejected: {desc}, total={total_price}, balance={team['balance']}")
                        self._send_json(200, {"success": False})
                        return

                    team["balance"] -= total_price
                    state.history.setdefault(device_id, []).append((rfid, desc, total_price))
                    print(f"  [buy] {team['name']} bought {desc} (-{total_price}) -> balance={team['balance']}")
                    self._send_json(200, {"success": True})

                elif path == "/team_action_return_last":
                    stack = state.history.get(device_id)
                    if not stack:
                        print(f"  [undo] No previous action for device_id={device_id}")
                        self._send_json(200, {"success": False})
                        return

                    rfid, uloha, price = stack.pop()
                    team = state.get_or_create_team(rfid)
                    team["balance"] += price
                    print(f"  [undo] Refunded {uloha} (+{price}) to {team['name']} -> balance={team['balance']}")
                    self._send_json(200, {"success": True})

                else:
                    self._send_json(404, {"error": f"Unknown endpoint: {path}"})

    return ApiHandler


def main() -> None:
    parser = argparse.ArgumentParser(description="Mock server for sv-ctecky2 API")
    parser.add_argument("--host", default="0.0.0.0", help="Bind address (default: 0.0.0.0)")
    parser.add_argument("--port", type=int, default=8080, help="Port to listen on (default: 8080)")
    parser.add_argument(
        "--key",
        default="key",
        help="Expected device_key matching CONFIG_SV_SECRET_KEY (pass '' to disable check)",
    )
    args = parser.parse_args()

    state = MockState(expected_key=args.key)
    server = ThreadingHTTPServer((args.host, args.port), make_handler(state))
    print(f"Mock server listening on http://{args.host}:{args.port} (expected device_key={args.key!r})")
    print(f"Task prices: {TASK_PRICES}")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nShutting down mock server.")
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
