"""
Spotify Refresh Token Generator — run this ONCE on your PC.
No extra packages needed — Python 3 standard library only.

Usage:  python get_spotify_token.py
"""

import base64, json, threading, webbrowser, urllib.request
import http.server, socketserver
from urllib.parse import urlencode, parse_qs, urlparse

# ── your Spotify app credentials ─────────────────────────────
CLIENT_ID     = "30255acd04314beba2cfb82f9a9f62cc"
CLIENT_SECRET = "2d8bc52eff5c490785e0c4faf8680dbf"
# ─────────────────────────────────────────────────────────────

REDIRECT_URI = "http://127.0.0.1:8888/callback"   # loopback IP required by Spotify
SCOPE        = "user-read-currently-playing"
PORT         = 8888

auth_code = None

class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        global auth_code
        params = parse_qs(urlparse(self.path).query)
        if "code" in params:
            auth_code = params["code"][0]
            self.send_response(200)
            self.send_header("Content-type", "text/html")
            self.end_headers()
            self.wfile.write(b"<h1>Authorized! Go back to your terminal.</h1>")
        else:
            self.send_response(400); self.end_headers()
    def log_message(self, *a): pass

# Build auth URL — redirect_uri appended literally (not percent-encoded)
other    = urlencode({"client_id": CLIENT_ID, "response_type": "code", "scope": SCOPE})
auth_url = f"https://accounts.spotify.com/authorize?{other}&redirect_uri={REDIRECT_URI}"

print("=== Spotify Refresh Token Generator ===\n")
print("STEP 1 — Add this EXACT redirect URI in your Spotify Dashboard:")
print("         Dashboard → your app → Settings → Redirect URIs → Add → Save\n")
print(f"   {REDIRECT_URI}\n")
input("Press Enter once you have saved it...")

server = socketserver.TCPServer(("127.0.0.1", PORT), Handler)
threading.Thread(target=server.serve_forever, daemon=True).start()

print(f"\nLocal server started on port {PORT}.")
print("Opening Spotify authorization in your browser...")
webbrowser.open(auth_url)
print("Waiting for you to authorize in the browser...")

while auth_code is None:
    pass
server.shutdown()
print("Authorization code received!\n")

# Exchange code for tokens
creds = base64.b64encode(f"{CLIENT_ID}:{CLIENT_SECRET}".encode()).decode()
body  = urlencode({"grant_type":  "authorization_code",
                   "code":         auth_code,
                   "redirect_uri": REDIRECT_URI}).encode()

req = urllib.request.Request(
    "https://accounts.spotify.com/api/token", data=body,
    headers={"Content-Type":  "application/x-www-form-urlencoded",
             "Authorization": f"Basic {creds}"})

try:
    with urllib.request.urlopen(req) as r:
        tokens = json.loads(r.read())
    print("=== SUCCESS ===\n")
    print("Paste this refresh token into main.cpp  (#define SPOTIFY_REFRESH_TOKEN):\n")
    print(f"   {tokens['refresh_token']}\n")
except urllib.error.HTTPError as e:
    print(f"Error {e.code}: {e.read().decode()}")
