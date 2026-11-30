#!/bin/bash
# Emulator test of the x86_64 build (same C++ code as the ARMv7 build).
set +e
mkdir -p smoke-out
APK=Patchy-x86_64.apk
PKG=$($ANDROID_HOME/build-tools/34.0.0/aapt2 dump badging "$APK" | sed -n "s/^package: name='\([^']*\)'.*/\1/p")
ACT="$PKG/org.qtproject.qt.android.bindings.QtActivity"
D=/data/data/$PKG/files
I=smoke-out/info.txt
echo "pkg=$PKG" > $I
adb install -r "$APK" >> $I 2>&1
adb shell wm size >> $I 2>&1
adb logcat -c
# 1. first launch (creates the app data dirs) and welcome screen
adb shell am start -n "$ACT" >> $I 2>&1
sleep 30
adb exec-out screencap -p > smoke-out/shot1.png
adb shell input tap 80 380
sleep 4
adb exec-out screencap -p > smoke-out/shot1b_new_dialog.png
echo "pid_after_launch=$(adb shell pidof $PKG)" >> $I
adb shell am force-stop $PKG
# 2. scripted autotest
adb root >> $I 2>&1; sleep 3; adb wait-for-device
AUID=$(adb shell stat -c %u /data/data/$PKG | tr -d "\r")
adb shell mkdir -p $D; adb shell chown $AUID:$AUID $D; adb shell chmod 777 $D
adb push tests/autotest.js $D/autotest.js >> $I 2>&1; adb shell chmod 666 $D/autotest.js; adb shell restorecon -R $D
printf -- "--run-script\n$D/autotest.js\n--script-output\n$D/autotest.out\n" > /tmp/args.txt
adb push /tmp/args.txt $D/patchy-args.txt >> $I 2>&1; adb shell chmod 666 $D/patchy-args.txt; adb shell restorecon -R $D
adb shell am start -n "$ACT" >> $I 2>&1
for i in $(seq 1 40); do sleep 3; [ -z "$(adb shell pidof $PKG)" ] && break; done
echo "autotest_loops=$i alive=$(adb shell pidof $PKG)" >> $I
adb shell ls -l $D >> $I 2>&1
adb pull $D/autotest.out smoke-out/autotest.out >> $I 2>&1
for f in pre.png pre.psd out.png out.jpg out.psd; do adb pull $D/$f smoke-out/$f >> $I 2>&1; done
adb shell am force-stop $PKG
# 3. open the saved PSD in the GUI
printf -- "$D/out.psd\n" > /tmp/args.txt
adb push /tmp/args.txt $D/patchy-args.txt >> $I 2>&1; adb shell chmod 666 $D/patchy-args.txt; adb shell restorecon -R $D
adb shell am start -n "$ACT" >> $I 2>&1
sleep 35
adb exec-out screencap -p > smoke-out/shot2_editor.png
adb shell am force-stop $PKG
adb logcat -d > /tmp/logcat_full.txt
grep -E "AndroidRuntime|FATAL|DEBUG|patchy|Patchy|libpatchy|qt\.|Qt|F libc" /tmp/logcat_full.txt | tail -n 300 > smoke-out/logcat.txt
rm -f smoke-out/out.psd.big
exit 0
