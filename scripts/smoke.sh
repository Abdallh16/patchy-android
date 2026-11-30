#!/bin/bash
# Emulator smoke test for the x86_64 build (same code as the ARMv7 build): install, launch, screenshot, logcat.
set +e
mkdir -p smoke-out
APK=Patchy-x86_64.apk
PKG=$($ANDROID_HOME/build-tools/34.0.0/aapt2 dump badging "$APK" | sed -n "s/^package: name='\([^']*\)'.*/\1/p")
echo "pkg=$PKG" > smoke-out/info.txt
adb install -r "$APK" >> smoke-out/info.txt 2>&1
adb logcat -c
adb shell am start -n "$PKG/org.qtproject.qt.android.bindings.QtActivity" >> smoke-out/info.txt 2>&1
sleep 45
adb exec-out screencap -p > smoke-out/shot1.png
echo "pid=$(adb shell pidof $PKG)" >> smoke-out/info.txt
adb logcat -d > /tmp/logcat_full.txt
grep -E "AndroidRuntime|FATAL|patchy|Patchy|libpatchy|qt\.|Qt" /tmp/logcat_full.txt | tail -n 250 > smoke-out/logcat.txt
exit 0
