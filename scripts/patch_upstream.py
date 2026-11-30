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
    "      if(ANDROID)\n        qt_add_executable(patchy src/app/main.cpp)\n        set_property(TARGET patchy PROPERTY QT_ANDROID_MIN_SDK_VERSION 24)\n        if(DEFINED ENV{PATCHY_OPENSSL_LIBS})\n          set_property(TARGET patchy APPEND PROPERTY QT_ANDROID_EXTRA_LIBS $ENV{PATCHY_OPENSSL_LIBS})\n        endif()\n      else()\n        add_executable(patchy WIN32 MACOSX_BUNDLE\n          src/app/main.cpp\n        )\n      endif()")
rep("    elseif(NOT EMSCRIPTEN)\n      # Windows and macOS still ship", "    elseif(NOT EMSCRIPTEN AND NOT ANDROID)\n      # Windows and macOS still ship")
rep("    if(NOT EMSCRIPTEN)\n      install(TARGETS patchy\n        BUNDLE", "    if(NOT EMSCRIPTEN AND NOT ANDROID)\n      install(TARGETS patchy\n        BUNDLE")
rep("    if(NOT EMSCRIPTEN)\n      if(WIN32)\n        set(PATCHY_REQUIRED_QT_TLS_PLUGINS", "    if(NOT EMSCRIPTEN AND NOT ANDROID)\n      if(WIN32)\n        set(PATCHY_REQUIRED_QT_TLS_PLUGINS")
rep("    if(NOT EMSCRIPTEN)\n      file(GLOB PATCHY_QT_PLUGIN_RUNTIME_INPUTS", "    if(NOT EMSCRIPTEN AND NOT ANDROID)\n      file(GLOB PATCHY_QT_PLUGIN_RUNTIME_INPUTS")
rep("    else()\n      target_sources(patchy_ui PRIVATE src/ui/print_dialog.cpp)\n      target_link_libraries(patchy_ui PUBLIC Qt6::PrintSupport)\n    endif()",
    "    elseif(ANDROID)\n      target_sources(patchy_ui PRIVATE src/ui/print_dialog_wasm.cpp src/ui/android_stubs.cpp src/ui/android_agent.cpp)\n    else()\n      target_sources(patchy_ui PRIVATE src/ui/print_dialog.cpp)\n      target_link_libraries(patchy_ui PUBLIC Qt6::PrintSupport)\n    endif()")
rep("    add_dependencies(patchy_lrelease patchy_check_translation_catalogs)\n    add_dependencies(patchy_translations patchy_check_translation_catalogs)",
    "    if(NOT ANDROID)\n      add_dependencies(patchy_lrelease patchy_check_translation_catalogs)\n      add_dependencies(patchy_translations patchy_check_translation_catalogs)\n    endif()")
open(p, "w", encoding="utf-8").write(s)
import shutil, os
for name in ("android_stubs.cpp", "android_agent.cpp"):
    shutil.copy(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "overlay", name), root + "/src/ui/" + name)
mp = root + "/src/ui/main_window_actions_menus.cpp"
m = open(mp, encoding="utf-8").read()
a = '#include "ui/main_window.hpp"\n'
assert a in m, "menus include anchor"
m = m.replace(a, a + "namespace patchy_android { void open_agent_dialog(QWidget* parent); }\n", 1)
b = "  connect(ai_setup_action, &QAction::triggered, this, [this] { open_ai_setup_dialog(); });\n"
assert b in m, "menus ai_setup anchor"
m = m.replace(b, b + "  auto* android_agent_action = help_menu->addAction(tr(\"AI &Agent (custom provider)...\"));\n  android_agent_action->setObjectName(QStringLiteral(\"helpAndroidAgentAction\"));\n  android_agent_action->setMenuRole(QAction::NoRole);\n  connect(android_agent_action, &QAction::triggered, this, [this] { patchy_android::open_agent_dialog(this); });\n", 1)
open(mp, "w", encoding="utf-8").write(m)

# Android: extra command line arguments from a file (intent extras are debug-only in Qt).
mn = root + "/src/app/main.cpp"
t = open(mn, encoding="utf-8").read()
c = "  QStringList arguments = app.arguments();\n"
assert t.count(c) == 1, "main arguments anchor"
t = t.replace(c, c + """#ifdef Q_OS_ANDROID
  {
    QFile args_file(QStringLiteral("/sdcard/Android/data/org.qtproject.example.patchy/files/patchy-args.txt"));
    if (args_file.open(QIODevice::ReadOnly)) {
      for (const QString& line : QString::fromUtf8(args_file.readAll()).split(QLatin1Char('\\n'), Qt::SkipEmptyParts)) {
        arguments << line.trimmed();
      }
    }
  }
#endif
""", 1)
if "#include <QFile>" not in t:
    t = t.replace("#include <QCommandLineParser>\n", "#include <QCommandLineParser>\n#include <QFile>\n", 1)
open(mn, "w", encoding="utf-8").write(t)
print("patched", p)
