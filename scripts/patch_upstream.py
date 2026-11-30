#!/usr/bin/env python3
"""Apply the Android patches to a checkout of SethRobinson/Patchy (MIT).
Every edit asserts that its anchor exists, so an upstream change fails loudly."""
import sys, re
root = sys.argv[1]
p = root + "/CMakeLists.txt"
s = open(p, encoding="utf-8").read()

def rep(old, new, count=1):
    global s
    n = s.count(old)
    if n < 1:
        print("ANCHOR MISSING:", old[:80]); sys.exit(2)
    s = s.replace(old, new) if count == 0 else s.replace(old, new, count)

# Qt components: Android kit has no Test; keep PrintSupport optional via QUIET find.
rep("set(PATCHY_QT_COMPONENTS Widgets Svg PrintSupport Network Qml LinguistTools Test)",
    "if(ANDROID)\n      set(PATCHY_QT_COMPONENTS Widgets Svg Network Qml LinguistTools Test)\n    else()\n      set(PATCHY_QT_COMPONENTS Widgets Svg PrintSupport Network Qml LinguistTools Test)\n    endif()")
# No Qt6Pdf / GEGL host / fontconfig / DBus on Android.
rep("  if(NOT EMSCRIPTEN)\n    find_package(Qt6Pdf QUIET)", "  if(NOT EMSCRIPTEN AND NOT ANDROID)\n    find_package(Qt6Pdf QUIET)")
rep("if(NOT EMSCRIPTEN)\n  add_executable(patchy-gegl-host", "if(NOT EMSCRIPTEN AND NOT ANDROID)\n  add_executable(patchy-gegl-host")
rep("    if(NOT EMSCRIPTEN)\n      # GEGL filters", "    if(NOT EMSCRIPTEN AND NOT ANDROID)\n      # GEGL filters")
rep("if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)", "if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN AND NOT ANDROID)", 0)
# Android app: a shared library loaded by the Qt Java activity.
rep("      add_executable(patchy WIN32 MACOSX_BUNDLE\n        src/app/main.cpp\n      )",
    "      if(ANDROID)\n        qt_add_executable(patchy src/app/main.cpp)\n      else()\n        add_executable(patchy WIN32 MACOSX_BUNDLE\n          src/app/main.cpp\n        )\n      endif()")
rep("    elseif(NOT EMSCRIPTEN)\n      # Windows and macOS still ship", "    elseif(NOT EMSCRIPTEN AND NOT ANDROID)\n      # Windows and macOS still ship")
rep("    if(NOT EMSCRIPTEN)\n      install(TARGETS patchy\n        BUNDLE", "    if(NOT EMSCRIPTEN AND NOT ANDROID)\n      install(TARGETS patchy\n        BUNDLE")
rep("    if(NOT EMSCRIPTEN)\n      if(WIN32)\n        set(PATCHY_REQUIRED_QT_TLS_PLUGINS", "    if(NOT EMSCRIPTEN AND NOT ANDROID)\n      if(WIN32)\n        set(PATCHY_REQUIRED_QT_TLS_PLUGINS")
rep("    if(NOT EMSCRIPTEN)\n      file(GLOB PATCHY_QT_PLUGIN_RUNTIME_INPUTS", "    if(NOT EMSCRIPTEN AND NOT ANDROID)\n      file(GLOB PATCHY_QT_PLUGIN_RUNTIME_INPUTS")
rep("    else()\n      target_sources(patchy_ui PRIVATE src/ui/print_dialog.cpp)\n      target_link_libraries(patchy_ui PUBLIC Qt6::PrintSupport)\n    endif()",
    "    elseif(ANDROID)\n      target_sources(patchy_ui PRIVATE src/ui/print_dialog_wasm.cpp src/ui/android_stubs.cpp)\n    else()\n      target_sources(patchy_ui PRIVATE src/ui/print_dialog.cpp)\n      target_link_libraries(patchy_ui PUBLIC Qt6::PrintSupport)\n    endif()")
open(p, "w", encoding="utf-8").write(s)
import shutil, os
shutil.copy(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "overlay", "android_stubs.cpp"), root + "/src/ui/android_stubs.cpp")
print("patched", p)
