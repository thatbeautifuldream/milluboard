# Homeboard

> A tiny self-hosted display for your home.

<img width="1036" height="696" alt="image" src="https://github.com/user-attachments/assets/7fd983f0-c86e-4a47-b152-4608f0f8906b" />

<img width="960" height="1280" alt="WhatsApp Image 2026-08-22 at 12 18 28 AM" src="https://github.com/user-attachments/assets/7832ebaa-e9bc-4462-9bca-5aefaaf790c4" />


Homeboard aims to turn an ESP32 and an inexpensive LED matrix into a network-connected physical status board. It will eventually be controlled through a web interface and HTTP API served directly by the ESP32, with no separate server required.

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

The ESP32 will eventually be responsible for:

```text
Wi-Fi
  │
  ├── mDNS
  │
  ├── Web UI
  │
  ├── HTTP API
  │
  └── Display Controller
            │
            ▼
         MAX7219
```

The device advertises itself over mDNS at `http://milluboard.local`.

## Project status

The ESP32 serves the dashboard and JSON API and drives the MAX7219 display. If the home network is unavailable, it creates a fallback access point named **MilluBoard**.

### Try it

1. To configure new Wi-Fi credentials, create a local `.env` file (already ignored by Git). Omit both settings to reuse Wi-Fi credentials saved on the ESP32:

   ```sh
   WIFI_SSID=your-network-name
   WIFI_PASSWORD=your-network-password
   ```

2. Upload the firmware and dashboard over USB. On macOS, pass the board’s serial port with `--port`:

   ```sh
   ./scripts/flash.py usb
   ```

   All firmware and dashboard updates require a USB connection.

3. From any device on the same home network, open `http://milluboard.local`.

Shell environment variables override `.env`. When supplied, Wi-Fi credentials are compiled into the firmware but never stored in tracked files.

If the ESP32 cannot join the configured network within 15 seconds, join its **MilluBoard** fallback network using password `milluboard`, then open `http://milluboard.local` or `http://192.168.4.1`.

The dashboard reports live chip status, counts recent clients, displays temporary messages, and controls the onboard LED and clock format. The dashboard and API require no login: use the board on a trusted network and do not forward its HTTP port to the internet. Interactive API documentation is at `/docs`, with the OpenAPI document at `/openapi.json`.

```text
GET  /api/v1/status
POST /api/v1/display/message   (text/plain body, 1-80 characters)
POST /api/v1/led
POST /api/v1/clock/mode        (text/plain body: ampm or seconds)
```

Read status from the local network:

```sh
curl http://milluboard.local/api/v1/status
```

## Hardware

- ESP32 development board
- MAX7219 4-in-1 32×8 LED matrix
- USB data cable
- Jumper wires

## Development

The firmware uses the Arduino framework with PlatformIO. To compile it without uploading:

```sh
pio run
```
