# Ambient Memory Pendant PWA

This Next.js App Router project exports a static site. Run `npm ci` and `npm run build` to rebuild. Upload the entire `out` directory to the root of an HTTPS static site. Open it online once and wait for Offline ready before testing offline. The deployed app needs no Node server, laptop, tunnel, or backend.

The ESP32 runs the recorder at its own local address. See the main project README for firmware and hardware setup. From the PWA, open the pendant controls, start recording, use the physical stop switch, download the WAV, and import it into Recordings. Both the original card copy and the imported phone copy remain available. Clearing the site's browser data removes phone copies.

For Gemini, reconnect the phone to the internet and enter your personal key using Gemini settings. The key remains in memory for this page session and is accessible to the browser during use. Audio is sent to Google only after confirmation. The default model can be changed in settings. The 12 MiB WAV limit applies only to Gemini analysis. Successful reports remain on the device and can be viewed offline.
