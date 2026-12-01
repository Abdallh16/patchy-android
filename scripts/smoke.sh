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
adb shell wm size 720x1480; adb shell wm density 320
adb shell wm size >> $I 2>&1
SZ=$(adb shell wm size | tail -1 | sed 's/.*: //' | tr -d '\r ')
W=${SZ%x*}; H=${SZ#*x}
echo "W=$W H=$H" >> $I
adb logcat -c
# 1. first launch (creates the app data dirs) and welcome screen
adb shell am start -n "$ACT" >> $I 2>&1
sleep 30
adb exec-out screencap -p > smoke-out/shot1.png
adb shell input tap $((W*21/100)) $((H*645/1000))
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
for f in pre.png pre.jpg pre.psd; do adb pull $D/$f smoke-out/$f >> $I 2>&1; done
adb shell am force-stop $PKG
# 3. open the saved PSD in the GUI
printf -- "$D/pre.psd\n" > /tmp/args.txt
adb push /tmp/args.txt $D/patchy-args.txt >> $I 2>&1; adb shell chmod 666 $D/patchy-args.txt; adb shell restorecon -R $D
adb shell am start -n "$ACT" >> $I 2>&1
sleep 35
adb exec-out screencap -p > smoke-out/shot2_editor.png
adb pull $D/layout-diag.txt smoke-out/layout-diag.txt >> $I 2>&1
adb shell input swipe 200 500 420 800 600
sleep 2
adb exec-out screencap -p > smoke-out/shot2b_touch_draw.png
# phone shell: bottom bar buttons (7 equal slots); y probes for the bar
Y=$((H - 150))
bar() { adb shell input tap $(( (2*$1+1) * W / 14 )) $Y; sleep 3; }
bar 0; adb exec-out screencap -p > smoke-out/shot4_tools_sheet.png
adb shell input keyevent KEYCODE_BACK; sleep 2
bar 1; adb exec-out screencap -p > smoke-out/shot5_options.png
bar 1
bar 2; adb exec-out screencap -p > smoke-out/shot6_panels.png
adb shell input keyevent KEYCODE_BACK; sleep 2
bar 5; adb exec-out screencap -p > smoke-out/shot7_menu.png
adb shell input keyevent KEYCODE_BACK; sleep 2
# two-finger gesture probe on the emulator touch device (best effort)
adb shell input swipe 200 500 420 800 600
adb exec-out screencap -p > smoke-out/shot8_after_draw.png
adb shell am force-stop $PKG
# 4. in-app AI agent against a mock provider (scripted tool calls: script, get_state, undo, redo)
python3 tests/mock_provider.py smoke-out/mock.log &
MOCK=$!
adb shell rm -f $D/patchy-args.txt
printf -- "http://10.0.2.2:8099/v1\nDraw a red rectangle then undo and redo it.\nhttp://10.0.2.2:8099/v1\n" > /tmp/agent.txt
adb push /tmp/agent.txt $D/agent-test.txt >> $I 2>&1; adb shell chmod 666 $D/agent-test.txt; adb shell restorecon -R $D
adb shell am start -n "$ACT" >> $I 2>&1
for i in $(seq 1 30); do sleep 4; adb shell ls $D/agent-test.out >/dev/null 2>&1 && break; done
sleep 3
adb exec-out screencap -p > smoke-out/shot3_agent.png
adb pull $D/agent-test.out smoke-out/agent-test.out >> $I 2>&1
kill $MOCK
adb shell am force-stop $PKG
adb logcat -d > /tmp/logcat_full.txt
grep -E "AndroidRuntime|FATAL|DEBUG|patchy|Patchy|libpatchy|qt\.|Qt|F libc" /tmp/logcat_full.txt | tail -n 300 > smoke-out/logcat.txt
rm -f smoke-out/out.psd.big
exit 0
