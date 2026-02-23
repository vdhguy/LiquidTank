# Spotify LCD Display — Arduino UNO R4 WiFi

Displays the currently playing Spotify track on a 16×2 LCD and animates a bouncing dot on the built-in LED matrix.

---

## Hardware

| Component | Details |
|---|---|
| Board | Arduino UNO R4 WiFi |
| Display | HD44780 16×2 LCD (LiquidCrystal, parallel interface) |
| Matrix | Built-in 12×8 LED matrix (Arduino_LED_Matrix) |

### LCD wiring

| LCD pin | Arduino pin |
|---|---|
| RS | 12 |
| E (Enable) | 11 |
| D4 | 5 |
| D5 | 4 |
| D6 | 3 |
| D7 | 2 |
| V0 (contrast) | Middle leg of a 10 kΩ potentiometer (outer legs to 5 V and GND) |
| VSS, RW, K | GND |
| VDD, A | 5 V |

---

## Project structure

```
LiquidProject/
├── include/
│   ├── secrets.h          # Your credentials (NOT in git — see below)
│   └── secrets.h.example  # Template — copy and fill in
├── src/
│   └── main.cpp           # Main firmware
├── get_spotify_token.py   # One-time helper to get a Spotify refresh token
├── platformio.ini         # PlatformIO build config
├── .gitignore
└── README.md
```

---

## First-time setup

### 1. Install dependencies

Open the project in VS Code with the PlatformIO extension. Libraries are installed automatically from `platformio.ini`:

- `arduino-libraries/LiquidCrystal`
- `arduino-libraries/ArduinoHttpClient`
- `bblanchon/ArduinoJson`

### 2. Create your secrets file

Copy the template and fill in your values:

```bash
cp include/secrets.h.example include/secrets.h
```

Edit `include/secrets.h`:

```cpp
#define SECRET_SSID     "YourWiFiName"
#define SECRET_PASS     "YourWiFiPassword"

#define SECRET_CLIENT_ID     "your_spotify_client_id"
#define SECRET_CLIENT_SECRET "your_spotify_client_secret"
#define SECRET_REFRESH_TOKEN "your_spotify_refresh_token"
```

`secrets.h` is listed in `.gitignore` — it will never be committed.

> **Country code**: near the top of `main.cpp`, `#define COUNTRY_CODE "BE"` sets the Spotify market used for track lookups. Change it to your own two-letter country code if needed (e.g. `"US"`, `"FR"`).

### 3. Create a Spotify app

1. Go to the [Spotify Developer Dashboard](https://developer.spotify.com/dashboard)
2. Create a new app
3. In **App Settings → Redirect URIs**, add exactly:
   ```
   http://127.0.0.1:8888/callback
   ```
   > Spotify requires the explicit loopback IP (`127.0.0.1`), not the keyword `localhost`.
4. Copy your **Client ID** and **Client Secret** into `secrets.h`

### 4. Get a refresh token

Run the helper script once on your PC (Python 3, no extra packages needed):

```bash
python get_spotify_token.py
```

The script will:
1. Remind you to add the redirect URI in the Spotify Dashboard
2. Open your browser to authorize the app
3. Capture the OAuth callback automatically on port 8888
4. Print your refresh token

Paste the printed refresh token into `secrets.h` as `SECRET_REFRESH_TOKEN`.

### 5. Build and upload

Use the PlatformIO toolbar in VS Code (Upload button), or:

```bash
pio run --target upload
```

---

## Runtime behaviour

The bouncing dot on the LED matrix is driven by a **hardware timer ISR** (FspTimer, 12.5 Hz) and runs independently of all other code, including blocking WiFi and HTTPS calls. It is active from the moment `setup()` starts.

| State | LCD | LED matrix |
|---|---|---|
| Connecting to WiFi | `Connecting WiFi` | Bouncing dot |
| Getting Spotify token | `Getting token...` | Bouncing dot |
| Ready | `Spotify Ready!` | Bouncing dot |
| Fetching current track | `...` | Bouncing dot |
| Song playing | Line 1: track name / Line 2: artist | Bouncing dot |
| Nothing playing | `Nothing playing` | Bouncing dot |
| Request timed out | `Timeout...` | Bouncing dot |
| WiFi lost | `WiFi lost...` | Bouncing dot (reconnecting) |
| No refresh token set (halted) | `Run py script!` | Bouncing dot |

The track is refreshed every **10 seconds**. The access token is automatically renewed using the refresh token before it expires (tokens last 1 hour).

---

## Troubleshooting

| Symptom | Likely cause | Fix |
|---|---|---|
| LCD shows nothing / garbage | Contrast not set | Adjust the 10 kΩ potentiometer on V0 |
| `Token failed!` on LCD | Wrong client ID/secret or refresh token | Re-run `get_spotify_token.py` and update `secrets.h` |
| `API error: 401` | Access token expired or invalid | Re-run the Python script to get a fresh token |
| `Timeout...` on LCD | SSL connection hung | Temporary network issue — will retry next cycle |
| WiFi never connects | Wrong SSID or password | Check `secrets.h`; board only supports 2.4 GHz networks |
| `0.0.0.0` IP in Serial Monitor | DHCP not finished yet | Wait a few seconds; code already retries automatically |

---

## Libraries used

| Library | Purpose |
|---|---|
| `LiquidCrystal` | Parallel HD44780 LCD driver |
| `Arduino_LED_Matrix` | Built-in 12×8 LED matrix (bundled with UNO R4 board package) |
| `WiFiS3` | WiFi driver for UNO R4 (bundled with UNO R4 board package) |
| `ArduinoHttpClient` | HTTPS requests over `WiFiSSLClient` |
| `ArduinoJson` | JSON parsing with memory filter |
| `FspTimer` | Hardware timer for non-blocking dot animation ISR (bundled with UNO R4 board package) |
