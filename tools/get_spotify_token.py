#!/usr/bin/env python3
"""One-time Spotify login for the desk buddy.

Run on your Mac:  python3 get_spotify_token.py
It opens Spotify's login page in your browser, then prints a refresh token
to paste into src/secrets.h. Uses only the Python standard library.
"""
import base64
import json
import secrets
import urllib.parse
import urllib.request
import webbrowser
from getpass import getpass
from http.server import BaseHTTPRequestHandler, HTTPServer

REDIRECT_URI = "http://127.0.0.1:8888/callback"   # must match the Spotify dashboard exactly
SCOPES = "user-read-currently-playing user-read-playback-state user-modify-playback-state"


class Callback(BaseHTTPRequestHandler):
    def do_GET(self):
        query = urllib.parse.parse_qs(urllib.parse.urlparse(self.path).query)
        self.server.result = query
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.end_headers()
        self.wfile.write(b"<h2>Done. You can close this tab and go back to the terminal.</h2>")

    def log_message(self, *args):
        pass


def main():
    client_id = input("Client ID: ").strip()
    client_secret = getpass("Client secret (hidden while you paste): ").strip()
    state = secrets.token_urlsafe(16)

    auth_url = "https://accounts.spotify.com/authorize?" + urllib.parse.urlencode({
        "client_id": client_id,
        "response_type": "code",
        "redirect_uri": REDIRECT_URI,
        "scope": SCOPES,
        "state": state,
    })

    server = HTTPServer(("127.0.0.1", 8888), Callback)
    server.result = None
    print("\nOpening Spotify in your browser. Log in and click Agree.")
    print("If nothing opens, paste this into the browser yourself:\n" + auth_url + "\n")
    webbrowser.open(auth_url)
    while server.result is None or ("code" not in server.result and "error" not in server.result):
        server.handle_request()
    result = server.result
    server.server_close()

    if "error" in result:
        raise SystemExit("Spotify returned an error: " + result["error"][0])
    if result.get("state", [""])[0] != state:
        raise SystemExit("State mismatch. Run the script again.")

    basic = base64.b64encode(f"{client_id}:{client_secret}".encode()).decode()
    request = urllib.request.Request(
        "https://accounts.spotify.com/api/token",
        data=urllib.parse.urlencode({
            "grant_type": "authorization_code",
            "code": result["code"][0],
            "redirect_uri": REDIRECT_URI,
        }).encode(),
        headers={"Authorization": "Basic " + basic,
                 "Content-Type": "application/x-www-form-urlencoded"},
    )
    try:
        with urllib.request.urlopen(request) as response:
            tokens = json.load(response)
    except urllib.error.HTTPError as err:
        raise SystemExit("Token exchange failed: " + err.read().decode())

    print("Success. Paste this into src/secrets.h as SPOTIFY_REFRESH_TOKEN:\n")
    print(tokens["refresh_token"])
    print("\nKeep it private. Anyone with it can read and control your playback.")


if __name__ == "__main__":
    main()