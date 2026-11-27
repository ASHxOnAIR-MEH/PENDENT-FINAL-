# Ambient Memory Pendant

This standalone project pairs a static phone app with a recording page served by the ESP32. Normal use requires the pendant and phone. Use an HTTPS static host for the PWA and flash the pendant once during setup.

## Set up once

1. Upload the contents of `dist` to a static HTTPS host. Keep the files together. Open the link in Chrome on Android or Safari on iPhone and add it to the home screen. Open it online once so offline assets can install.
2. Open `firmware` as a PlatformIO project. Verify the board and pins in `include/config.h` before uploading. Build using PlatformIO's Build task and program over USB using its Upload task. Use the `esp32s3_supermini` environment for the documented 4 MB build. Flash only after confirming that board configuration fits your hardware.
3. Insert a 16 GB FAT32 microSD card. The board uses the ESP32's 3.3 V rail and shared GND for both modules. Connect INMP441 BCLK/WS/SD to GPIO2/4/5 and L/R to GND. Connect SD CLK/MISO/MOSI/CS to GPIO7/8/9/10. The carried-over firmware expects an active-high LED on GPIO1 with a series resistor and an active-low GPIO6 stop switch to GND. Confirm wiring before power-on. A power-cut switch cannot finalize a WAV.

## Use from a phone

Open the PWA and tap Connect pendant. Join **AmbientPendant-WiFi** in phone settings using the prototype password **pendant123**. Open the local controls and tap Start. Check that the recording LED turns on. Press the physical stop switch, wait for the completed file, then download it. Open Recordings in the PWA and import the WAV. The card retains its copy. Use regular Wi-Fi or mobile data for Gemini.

In Gemini settings, enter your personal API key and choose a model that accepts WAV audio and JSON responses. The key stays in memory until reload or closure. Browser JavaScript can access it, so use this mode for a personal prototype. Tap Analyze with Gemini to authorize sending the selected WAV. WAVs and successful reports stay in IndexedDB. Browser data clearing removes those phone copies. The app limits Gemini input to 12 MiB per WAV.

The firmware is carried forward from the previous Super Mini project. The local page provides recording controls and the live microSD list. The PWA uses explicit downloading and importing between the two pages so the workflow does not depend on HTTPS-to-local-HTTP requests.
