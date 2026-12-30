# MilluBoard

> A tiny self-hosted display for your home.

<img width="360" alt="MilluBoard’s red LED clock displaying 04:58 PM" src="docs/images/milluboard-trinket.svg" />

MilluBoard runs a clock and scrolling status display on an ESP32 and a MAX7219 LED matrix. The ESP32 serves the dashboard and JSON API directly over Wi-Fi; no separate server is required.

<p>
  <img width="73%" alt="MilluBoard desktop dashboard in light mode" src="docs/images/dashboard-desktop.png" />
  <img width="24%" alt="MilluBoard mobile dashboard in dark mode" src="docs/images/dashboard-mobile.png" />
</p>

Possible messages include:

```text
BUILD PASSED
SERVER DOWN
MEETING 10M
22°C
03:42
```

## Architecture

```text
Browser / API / Scripts
          │
          ▼
       ESP32
          │
          ▼
    MAX7219 Display
```

The dashboard follows your system's light or dark theme, reports live board status and recent clients, and lets you send temporary messages and toggle the onboard LED. The clock shows hours and minutes with AM/PM.

By default, after 30 seconds of clock time, the board automatically shows Bangalore’s temperature for five seconds, scrolls the daily quote once, then slides back to the clock. Set **Rotation interval** in the dashboard to change how long the clock stays up. The board saves this setting across restarts. The quote changes at midnight IST. Tap **Show weather** or **Show quote** to display either on demand. The board refreshes the temperature from [Open-Meteo](https://open-meteo.com/) every 15 minutes.

## Setup

Install Python 3 and PlatformIO Core, then connect the ESP32 with a USB data cable.

1. To configure new Wi-Fi credentials, create a local `.env` file (already ignored by Git). Omit both settings to reuse Wi-Fi credentials saved on the ESP32:

   ```sh
   WIFI_SSID=your-network-name
   WIFI_PASSWORD=your-network-password
   ```

2. Upload the firmware and the dashboard files (including fonts) to the board:

   ```sh
   ./scripts/flash.py usb
   ```

   The script auto-detects the port. To select one explicitly, use `./scripts/flash.py usb --port /dev/cu.usbserial-0001`, replacing the path with your board's port.

3. On a device connected to the same home network, open `http://milluboard.local/`.

Shell environment variables override `.env`. Supplied Wi-Fi credentials are compiled into the firmware, so don't share firmware binaries built with your credentials.

**Updates are USB-only.** There is no over-the-air (OTA) flashing or browser upload. Rerun the flash script with the board connected to update both the firmware and dashboard.

## Access and troubleshooting

- **Use HTTP, not HTTPS.** The board serves plain HTTP on port 80. If your browser forces HTTPS, allow HTTP for this address or try the board's IP explicitly over HTTP.
- **If `milluboard.local` doesn't resolve**, use `http://<board-ip>/`. Check your router's connected devices, or open `pio device monitor --baud 115200` and reset the board to see its address in the boot log.
- **If the board can't join Wi-Fi at startup**, it starts a **MilluBoard** hotspot after about 15 seconds. Join it with password `milluboard`, then open `http://192.168.4.1/`.
- **If the dashboard says `index unavailable`**, rerun the USB flash script to upload the LittleFS dashboard files as well as the firmware.

The dashboard and API require **no login or API token**. Anyone who can reach the board can control it. Keep it on a trusted network and do not forward its HTTP port to the internet.

To share the board’s home Wi-Fi password with a guest, open the dashboard on a device already on your home network and select **Show password**. Select **Hide password** to clear it from the page. Anyone who can reach the dashboard while the board is on home Wi-Fi can reveal the password over HTTP. The board’s fallback hotspot blocks password requests.

## HTTP API

Interactive API documentation is at `/docs`; the OpenAPI document is at `/openapi.json`.

| Method | Path | Action |
| --- | --- | --- |
| `GET` | `/api/v1/status` | Read board status. |
| `POST` | `/api/v1/display/message` | Scroll a temporary message: `text/plain` plays once, or send JSON with `message` and `loops` (1–5). Message length: 1–80 bytes. |
| `POST` | `/api/v1/led` | Toggle the onboard LED. |
| `POST` | `/api/v1/display/weather` | Show Bangalore weather and the daily quote, then return to the clock. |
| `POST` | `/api/v1/display/rotation` | Set the clock interval with a JSON number in seconds. Accepted values are 30, 60, 120, and 300. |
| `POST` | `/api/v1/display/quote` | Scroll today’s quote once. |

Read status or send a message from the local network:

```sh
curl http://milluboard.local/api/v1/status
curl -H 'Content-Type: application/json' \
  --data '{"message":"BUILD PASSED","loops":2}' \
  http://milluboard.local/api/v1/display/message
```

## Omarchy notifications

The optional Omarchy plugin forwards desktop notifications to the board. Set `MILLUBOARD_URL=http://milluboard.local` in `~/.config/omarchy/milluboard-notifications.env` (or use the board's current HTTP IP address), then run `./omarchy-plugin/install`. No API token is needed. Enable this only if you're comfortable showing notifications on the physical display.

## Hardware

<img width="360" alt="ESP32 connected to the LED matrix clock" src="https://github.com/user-attachments/assets/7832ebaa-e9bc-4462-9bca-5aefaaf790c4" />

- ESP32 development board
- MAX7219 4-in-1 32×8 LED matrix
- USB data cable
- Jumper wires

## Development

The firmware uses the Arduino framework with PlatformIO. To compile it without uploading:

```sh
pio run
```
