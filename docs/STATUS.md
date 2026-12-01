# Patchy Android: status per spec item

Upstream: https://github.com/SethRobinson/Patchy (MIT, (c) Seth A. Robinson). This repo holds only the Android build recipe
(`scripts/patch_upstream.py`, `overlay/`, CI, tests). CI clones upstream at a pinned commit and builds the real Qt 6.8.3 C++ app
with the NDK (CMake). It is not a rewrite and not a WebView. The upstream license and attribution are kept (see NOTICE).

Legend
- CI-BUILT: compiled, linked and signed by CI for ARMv7 (armeabi-v7a, minSdk 24 = Android 7+).
- EMU-VERIFIED: run inside an Android 11 x86_64 emulator on CI (same C++ code, x86_64 instead of ARMv7). Logs and screenshots are on the `ci-log-smoke` branch.
- NOT DEVICE-TESTED: the ARMv7 build has not been executed on any device or emulator, and nothing was run on a Samsung J6.

| Spec item | State |
|---|---|
| ARMv7 build with NDK + CMake | CI-BUILT. Signed APK in release `v2-touch` (Patchy-armv7.apk). NOT DEVICE-TESTED. |
| App starts and shows the UI | EMU-VERIFIED (welcome screen, full editor with panels). |
| Open image / PSD | EMU-VERIFIED: a 3-layer PSD saved by the app was re-opened by the app with 3 layers and the same size; opened into the editor with the Layers panel showing all 3. Android system file picker not exercised. |
| Drawing (brush) | EMU-VERIFIED via script API and via touch swipes on the canvas (stroke appears, history shows "Brush stroke"). |
| Eraser | EMU-VERIFIED via script API (the exported PNG shows the erased hole). |
| Layers | EMU-VERIFIED: add layers, fill, draw per layer, layer thumbnails and panel. |
| Undo / redo | EMU-VERIFIED through the app's tool interface (canUndo/canRedo flip correctly on undo then redo). |
| Save / export | EMU-VERIFIED: PSD, PNG, JPG written by the app. |
| MCP / local command interface | EMU-VERIFIED: the app's in-process MCP local socket serves 8 tools (get_info, get_help, get_state, execute_script, draw_strokes, get_preview, undo, redo). The standalone `patchy-mcp` executable is not built on Android (no external process can attach on a phone); the in-app agent uses the socket instead. |
| Custom-provider AI agent | EMU-VERIFIED (chat and tool rounds) against a scripted mock OpenAI-compatible server over http: auth header sent, tool list handed to the model, tool rounds (script, get_state, undo, redo) executed. NOT verified: a real provider, https/TLS (OpenSSL libs are in the APK, TLS not exercised), vision previews. Help > "AI Agent (custom provider)": base URL, API key, model. |
| Touch-adapted UI | EMU-VERIFIED at phone size (emulator 640x1280, 320 dpi, about 356 logical px wide; screenshots on `ci-log-smoke`): phone shell with a bottom bar (Tools, Options, Panels, Undo, Redo, Menu, AI), a full-screen tools sheet with big buttons, a full-width Panels view (Color, Layers and the rest), the whole menu as a touch popup, options bar on demand, bigger scrollbars, sliders and controls, kinetic scrolling, Back key closes dialogs and never exits. One-finger drawing works. Dialogs wider or taller than the screen are wrapped in a scroll area. NOT verified: two-finger pan and pinch zoom (the emulator cannot inject two fingers; the code sends the canvas its own wheel and zoom events, but it has not been seen working; the zoom box in the status bar is the fallback), every individual dialog (only New Document was checked: it fits the screen and scrolls vertically to its Create button), and anything on a real phone. |
| Agent button and chat UI | EMU-VERIFIED: an "AI" button in the bottom bar opens a full-screen dark chat (bubbles, tool-call chips, typing indicator, suggestion chips, settings page). |
| Agent reaches the whole app | EMU-VERIFIED against a mock provider: the agent gets all upstream tools (execute_script with the full scripting API, draw_strokes, get_state, undo, redo, get_preview) plus `get_help`, which now reads the upstream docs bundled into the APK (the upstream help folder was missing on Android before this round). The scripting API includes `patchy.ui.runCommand`, so menu and tool commands are reachable. Whether a real model uses all of it well is untested. |
| Separate vision provider | EMU-VERIFIED against a mock: settings take a vision URL, key and model; the `look` tool sends the canvas (or the app window) as an image to that endpoint and returns the description. A real vision model and TLS were not tested. |
| App icon | CI-BUILT: launcher icon and label "Patchy" in the manifest. Seen on a real launcher: NOT verified. |
| Lower RAM use | PARTIAL. Undo history budget 96 MB, style cache 48 MB, style-mask cache 24 MB on Android (upstream desktop uses at least 512 MB for history). Not measured on a device. |
| Tiles for large images | NOT DONE. Upstream stores whole-layer bitmaps in an engine shared with the PSD and render code; tiling it is an engine rewrite. A 32-bit ARMv7 phone with low RAM may fail on very large images. |

## Not ported, with reasons
- GEGL filters, scanner, libheif, XCF runner: desktop external tools or libraries with no Android build. Replaced by stubs in `overlay/android_stubs.cpp`; those features report "unavailable".
- Printing: Qt PrintSupport has no Android kit. Upstream's stub print dialog is used.
- Qt PDF: not in the Android kit.
- G'MIC and AI selection: disabled for build size and time.
- Translation catalog freshness check is skipped on Android (new agent strings are not in the catalogs).
- Standalone `patchy-mcp` executable: see MCP row.

## How it is tested
`scripts/smoke.sh` (run by `.github/workflows/smoke.yml` and by the build workflow) installs the x86_64 APK in an emulator and runs
`tests/autotest.js` (through a startup argument file), a touch swipe test, and `tests/mock_provider.py` for the agent.
