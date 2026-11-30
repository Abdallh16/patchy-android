# Patchy Android: status per spec item

Upstream: https://github.com/SethRobinson/Patchy (MIT, (c) Seth A. Robinson). This repo only holds the Android build recipe
(`scripts/patch_upstream.py`, `overlay/`, CI). CI clones upstream at a pinned commit and builds the real Qt6 C++ app with the NDK.
No rewrite, no WebView. Upstream license and attribution are kept (see NOTICE).

Legend: BUILT = compiled and linked by CI. EMU = launched in an Android 11 x86_64 emulator on CI (no crash, welcome screen shown).
NOT DEVICE-TESTED = not run on real hardware or on an armv7 device. Nothing here was tested on a Samsung J6.

| Item | State |
|---|---|
| ARMv7 build (NDK 26, CMake, Qt 6.8.3, minSdk 24) | BUILT, signed APK in release `nightly`. armv7 never executed. |
| App starts | EMU (x86_64 build). armv7 not run. |
| Drawing/image/PSD engines, layers, undo/redo, basic tools | Upstream engine compiled in unchanged. Not exercised on Android yet. |
| Open image / save / export | Upstream code compiled in. Android file picker path not verified. |
| PSD | Upstream PSD code compiled in. Not verified on Android. |
| UI adapted for touch | NOT DONE. Upstream desktop UI runs; welcome screen is cut off on a 320px-wide screen. |
| RAM reduction / tiles for large images | NOT DONE. Upstream memory behaviour unchanged. |
| MCP / local command interface | Upstream in-process MCP local socket is compiled in and used by the in-app agent. The standalone `patchy-mcp` executable is not built on Android (not needed: no external process can attach). Not run. |
| Custom-provider AI agent | BUILT: Help > "AI Agent (custom provider)": base URL, API key, model, optional vision; OpenAI-compatible tool calling over the MCP tools. Not run against a provider. |
| TLS for the agent | OpenSSL 3 libs bundled with the Qt TLS plugin (present in APK). Not run. |

## Not ported, with reasons
- GEGL filters, scanner, libheif, XCF runner (desktop external tools or libs with no Android build). Replaced by stubs in `overlay/android_stubs.cpp`: these features report "unavailable".
- Printing (Qt PrintSupport has no Android kit). Uses upstream's stub print dialog.
- Qt PDF (not in the Android kit).
- G'MIC and AI selection: disabled for build size/time.
- Translation catalog freshness check disabled on Android (new agent strings are not in the catalogs).
