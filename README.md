# Desk Buddy

A small desk companion built on an ESP32-S3. A colour screen shows what is playing on Spotify (album cover, title, artist, progress), and a second screen is a face whose mood changes with each song. When the music stops, it turns into a desk clock.

The audio keeps playing on your phone or laptop. The buddy only reads the playback state from Spotify over Wi-Fi and draws it.

> **Status:** both displays, the Spotify link and the idle clock work. The volume knob and touch controls are planned but not wired yet.

## Contents

- [What it does](#what-it-does)
- [System diagram](#system-diagram)
- [How it works](#how-it-works)
- [Hardware](#hardware)
- [Wiring](#wiring)
- [Setup](#setup)
- [Face moods](#face-moods)
- [Idle clock](#idle-clock)
- [Troubleshooting](#troubleshooting)
- [Known limits](#known-limits)
- [Roadmap](#roadmap)
- [Contributing](#contributing)
- [License](#license)

## What it does

| Screen | Shows |
|---|---|
| 2.4" colour TFT | Album cover (150 × 150), song title, artist, play/pause state, progress bar and times. The progress bar takes its colour from the cover. With no music, a clock and the date. |
| 1.3" OLED | An animated face. Its mood is picked per song. It reacts to new songs, looks around now and then, and sleeps when playback is paused or nothing is playing. |

## System diagram

```mermaid
flowchart LR
    subgraph You["Your devices"]
        P["Phone or laptop<br/>Spotify app plays the audio"]
    end

    S["Spotify servers<br/>Web API"]

    subgraph Buddy["Desk Buddy"]
        E["ESP32-S3 N16R8<br/>Wi-Fi, firmware"]
        T["2.4 in TFT, ILI9341<br/>cover, title, progress, clock"]
        O["1.3 in OLED<br/>face and moods"]
    end

    U["USB-C, 5 V"]

    P <-->|"playback state"| S
    S <-->|"HTTPS over Wi-Fi<br/>poll every 3 s"| E
    E -->|"SPI"| T
    E -->|"I2C"| O
    U -->|"power"| E
```

The buddy and the phone do not talk to each other directly and do not need to be on the same network. Both only need internet access.

## How it works

```mermaid
sequenceDiagram
    participant B as Desk Buddy
    participant A as Spotify accounts
    participant W as Spotify Web API
    participant C as Image CDN

    B->>A: Refresh token
    A-->>B: Access token, valid 1 hour
    loop Every 3 s with a track, 8 s when nothing is playing
        B->>W: What is currently playing?
        W-->>B: Track, artist, progress, cover URL
        alt Track changed
            B->>C: Download 300 px cover (JPEG)
            C-->>B: Image
            Note over B: Decode at half size, draw on TFT,<br/>read average colour, pick a mood
        end
        Note over B: Update progress bar or clock, and face
    end
```

Step by step:

1. **Boot.** The board joins Wi-Fi and exchanges its stored refresh token for a one-hour access token. It also starts fetching the time from the internet (NTP).
2. **Poll.** It asks Spotify what is playing. Between polls the progress bar is advanced locally, so it moves smoothly.
3. **Track change.** The title and artist are drawn first, then the cover is downloaded and decoded straight onto the TFT.
4. **Mood.** While the cover is decoded, its average colour is measured. That colour and a few title keywords choose the face (see [Face moods](#face-moods)).
5. **Idle.** If nothing is playing, or a song stays paused for 5 minutes, the TFT shows a clock and the face sleeps (see [Idle clock](#idle-clock)). When nothing is playing, polling slows down.
6. **Errors.** An expired token is refreshed automatically. If Spotify rate-limits the device, it waits for the time Spotify asks for.

### Firmware building blocks

| Job | Library |
|---|---|
| TFT drawing | Adafruit ILI9341 + Adafruit GFX |
| OLED drawing | U8g2 |
| JPEG decoding | JPEGDEC |
| JSON parsing | ArduinoJson 7 |
| Wi-Fi, HTTPS and internet time | Arduino-ESP32 core |

## Hardware

| Part | Notes |
|---|---|
| ESP32-S3-WROOM-1 dev board, **N16R8**, dual USB-C | 16 MB flash, 8 MB PSRAM |
| 1.3" OLED, 128 × 64, I2C, 4 pins | SSD1306 driver in the code. Some 1.3" modules use SH1106; see [Troubleshooting](#troubleshooting). |
| 2.4" TFT, ILI9341, SPI, 240 × 320 | The touch pins on the module are not used |
| Breadboard and jumper wires | |
| USB-C data cable | Charge-only cables cannot upload firmware |
| 5 V USB power, 1 A or more | A laptop port works during development |

Planned, not yet connected: KY-040 rotary encoder, TTP223 touch pads.

## Wiring

Everything runs on **3.3 V**. Pin numbers are the GPIO numbers printed on the ESP32 board. Wire by the labels on each module, not by pin position, because pin order varies between sellers.

### OLED (I2C)

| OLED pin | ESP32-S3 |
|---|---|
| VCC | 3V3 |
| GND | GND |
| SCK (may be labelled SCL) | GPIO 9 |
| SDA | GPIO 8 |

### TFT (SPI)

| TFT pin | ESP32-S3 |
|---|---|
| VCC | 3V3 |
| GND | GND |
| CS | GPIO 10 |
| RESET | GPIO 21 |
| DC | GPIO 14 |
| SDI (MOSI) | GPIO 11 |
| SCK | GPIO 12 |
| LED (backlight) | 3V3 |
| SDO (MISO) | GPIO 13 |
| T_CLK, T_CS, T_DIN, T_DO, T_IRQ | not connected |

### By ESP32 pin

| ESP32-S3 | Connected to |
|---|---|
| 3V3 | OLED VCC, TFT VCC, TFT LED |
| GND | OLED GND, TFT GND |
| GPIO 8 | OLED SDA |
| GPIO 9 | OLED SCK |
| GPIO 10 | TFT CS |
| GPIO 11 | TFT SDI (MOSI) |
| GPIO 12 | TFT SCK |
| GPIO 13 | TFT SDO (MISO) |
| GPIO 14 | TFT DC |
| GPIO 21 | TFT RESET |

```mermaid
flowchart LR
    subgraph ESP["ESP32-S3"]
        V["3V3"]
        G["GND"]
        I["GPIO 8, 9"]
        SP["GPIO 10, 11, 12, 13, 14, 21"]
    end
    OLED["OLED"]
    TFT["TFT"]

    I -->|"SDA, SCK"| OLED
    SP -->|"CS, MOSI, SCK, MISO, DC, RESET"| TFT
    V -->|"VCC"| OLED
    V -->|"VCC and LED"| TFT
    G --- OLED
    G --- TFT
```

### Wiring notes

- The board has two 3V3 pins and several GND pins; each set is joined internally. Running one wire from 3V3 to the breadboard's + rail and one from GND to the − rail makes power easy to share.
- Both displays have a pin called SCK. They go to different GPIOs (OLED to 9, TFT to 12).
- Do not connect anything to the 5V pin.
- Unplug USB before moving wires, and check VCC and GND before powering up.

### Pins to leave free

| GPIO | Reason |
|---|---|
| 0, 3, 45, 46 | Boot strapping pins |
| 19, 20 | USB |
| 35, 36, 37 | Used by the PSRAM on N16R8 modules |
| 43, 44 | Serial port |
| 48 | On-board RGB LED on most boards |

### Reserved for planned parts

| Part | GPIO |
|---|---|
| Rotary encoder CLK / DT / SW | 5 / 6 / 7 |
| Touch pad 1 | 4 |
| Touch pad 2 | 18 |
| TFT backlight dimming | 47 |

## Setup

### What you need

- A **Spotify Premium** account. Spotify requires it for the owner of a developer app.
- A **2.4 GHz** Wi-Fi network. The ESP32 cannot join 5 GHz networks.
- VS Code with the **PlatformIO IDE** extension.
- Python 3 on your computer, for the one-time login script.

### 1. Get the code

Clone this repository, or download it as a ZIP from GitHub, and open the `desk-buddy` folder in VS Code. PlatformIO installs the libraries on the first build.

### 2. Create a Spotify app

1. Open the [Spotify developer dashboard](https://developer.spotify.com/dashboard) and log in.
2. Create an app. Any name and description will do.
3. Add this redirect URI exactly, and click **Add** so it appears in the list:
   ```
   http://127.0.0.1:8888/callback
   ```
4. Select **Web API** if asked, accept the terms, and save.
5. In the app's settings, note the **Client ID** and **Client secret**.

### 3. Get a refresh token

From the project folder, run the login script on your computer. It needs no extra Python packages:

```
python3 tools/get_spotify_token.py
```

Paste the Client ID and secret when asked. The secret stays hidden as you paste it. A browser window opens for you to log in and approve. The script then prints a **refresh token**.

Permissions requested: `user-read-currently-playing`, `user-read-playback-state`, `user-modify-playback-state`. The last one is for the planned controls.

### 4. Add your secrets

Copy the template, then fill in your own values in the copy:

```
cp src/secrets.example.h src/secrets.h
```

| Value | What to enter |
|---|---|
| `WIFI_SSID`, `WIFI_PASS` | Your 2.4 GHz Wi-Fi name and password |
| `SPOTIFY_CLIENT_ID`, `SPOTIFY_CLIENT_SECRET` | From the Spotify app you created |
| `SPOTIFY_REFRESH_TOKEN` | Printed by the login script |

> **Keep these private.** `src/secrets.h` is listed in `.gitignore`, so Git skips it. Uploading files through the GitHub website does not apply `.gitignore`, so never drag this file in. The compiled firmware in `.pio/` contains the same values; do not share it either.

If a secret is ever exposed, reset the client secret in the Spotify dashboard, run the login script again, and change your Wi-Fi password if that was exposed too.

### 5. Set your time zone

The idle clock is set to Asia/Dhaka. If you live elsewhere, change `TZ_INFO` near the top of `src/main.cpp`; see [Idle clock](#idle-clock) for examples.

### 6. Build and upload

1. Connect the board through the USB-C port labelled **UART** or **COM**.
2. In VS Code, click the **Upload** arrow in the PlatformIO status bar.
3. Click the **plug** icon to open the serial monitor at 115200 baud.
4. Play a song on Spotify. The TFT should show it within a few seconds.

If the upload cannot connect: hold **BOOT**, tap **RST**, release **BOOT**, and upload again.

### Project layout

```
desk-buddy/
├── platformio.ini             board and library settings
├── README.md
├── CONTRIBUTING.md
├── LICENSE
├── .gitignore
├── src/
│   ├── main.cpp               the firmware
│   ├── secrets.example.h      template to copy
│   └── secrets.h              your values, not committed
└── tools/
    └── get_spotify_token.py   one-time Spotify login
```

## Face moods

Spotify does not give new apps a song's energy or mood data, so the face is a guess based on the album cover and the title. The same song always gets the same face.

| Trigger | Face |
|---|---|
| "love" or "heart" in the title, or a red or pink cover | In love (hearts) |
| "sleep" or "dream" in the title, or a blue or grey cover | Calm (half-closed eyes) |
| Orange or yellow cover | Happy |
| Green cover | Groovy (music notes) |
| Purple cover | Wow (wide eyes) |
| Dark cover | Cool (sunglasses) |
| Paused, or nothing playing | Sleepy |

The rules live in one function, `pickMood`, and are easy to change. The serial monitor prints the colour reading and the chosen mood for every track.

### Reactions

Short animations briefly replace the mood face:

| When | Face |
|---|---|
| A new track starts loading | Looks down at the TFT, then surprised |
| Playback resumes | Eyes open |
| Playback pauses or stops | Eyes close |
| Now and then while music plays | Looks left and right, blinks, then peeks down |

## Idle clock

When there is no music, Desk Buddy turns into a desk clock. The TFT shows the current time in large digits with the date underneath, and the face goes to sleep.

The clock appears when:

- Spotify reports that nothing is playing, or
- a song has been paused for 5 minutes.

When playback starts again, the face wakes up and the album cover and track details return, usually within 10 seconds.

Time comes from the internet (NTP) over Wi-Fi, so there is no clock to set and it stays accurate. The display updates once a minute.

The settings are near the top of `src/main.cpp`:

| Setting | Default | Meaning |
|---|---|---|
| `TZ_INFO` | `"<+06>-6"` | Time zone (Asia/Dhaka) |
| `CLOCK_24H` | `false` | `false` = 6:05 PM, `true` = 18:05 |
| `PAUSE_TO_CLOCK_MS` | 5 minutes | Pause length before the clock takes over |

`TZ_INFO` uses the POSIX format, where the sign is reversed: UTC+6 is written `-6`. Some examples:

| Place | `TZ_INFO` |
|---|---|
| UTC | `"UTC0"` |
| India | `"IST-5:30"` |
| UK | `"GMT0BST,M3.5.0/1,M10.5.0"` |
| US Eastern | `"EST5EDT,M3.2.0,M11.1.0"` |

## Troubleshooting

| Symptom | Likely cause and fix |
|---|---|
| "Wi-Fi failed" on the TFT | Wrong name or password, or a 5 GHz-only network |
| "Spotify login failed" | See the serial monitor. `invalid_client`: wrong ID or secret. `invalid_grant`: refresh token wrong, cut off, or expired; run the login script again. |
| HTTP 403 in the serial monitor | Add your Spotify account under **User Management** in the dashboard app |
| Clock says "Nothing playing on Spotify" while music plays | Different Spotify account, or a private session |
| OLED image shifted, or a noisy strip on one edge | The module is an SH1106; in `src/main.cpp`, replace `U8G2_SSD1306_128X64_NONAME_F_HW_I2C` with `U8G2_SH1106_128X64_NONAME_F_HW_I2C` |
| Clock shows the wrong hour | Set `TZ_INFO` to your time zone |
| Stuck on "clock is syncing..." | The network may be blocking internet time (NTP, UDP port 123) |
| OLED stays black | SDA and SCK swapped, or a loose wire |
| TFT is white | Backlight is on but data is not arriving; check CS, DC, RESET, SDI, SCK |
| TFT is black | No backlight power; check LED and VCC |
| Cover colours look wrong | Switch the JPEG pixel type between little and big endian in the code |
| Random dots on the TFT | Jumper wires too long for full SPI speed; lower the SPI clock |
| Board resets when Wi-Fi starts | Weak USB port or cable; use a short cable or a 5 V 2 A charger |

## Known limits

- **Latin text only.** The built-in font has basic Latin letters. Titles in Bangla and other scripts show as `?`.
- **TLS certificates are not verified** in the current firmware (`setInsecure`). Acceptable for a home prototype; to be replaced with certificate checks.
- **Brief face pauses.** The face stops for a moment during each Spotify request and for a second or two while a cover downloads.
- **Secrets are compiled in.** Changing Wi-Fi or tokens means editing `secrets.h` and uploading again.
- **Refresh tokens expire.** Spotify requires logging in again after about six months; rerun the login script.
- **Depends on Spotify's developer rules.** The app runs in development mode, which is limited to a handful of users, and the API terms can change.
- **Blocky clock digits.** The clock uses the built-in font scaled up.
- **Backlight always at full brightness.** It is wired straight to 3.3 V, so the clock does not dim at night.
- **Podcasts and local files** show a placeholder title and no cover.

## Roadmap

- [ ] Rotary encoder: volume and next track
- [ ] Touch pad: play and pause with a pat on the head
- [ ] Run networking on the second core so the face never pauses
- [ ] Verify TLS certificates
- [ ] Wi-Fi and token setup page, so no secrets are compiled in
- [x] Idle clock
- [ ] Backlight dimming at night
- [ ] Smoother clock digits
- [ ] Font support for more scripts
- [ ] 3D-printed shell

## Contributing

Issues and pull requests are welcome. See [CONTRIBUTING.md](CONTRIBUTING.md) for how to build, test and keep your secrets out of commits.

## License

Released under the [MIT License](LICENSE). The libraries it uses have their own licenses.

This is a hobby project and is not affiliated with or endorsed by Spotify.
