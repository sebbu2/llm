android:



* check tablet ABI



adb shell getprop ro.product.cpu.abi
Verification: Command returns arm64-v8a (or armeabi-v7a).



* push binary to /data/local/tmp



1. get aapt / aapt2 (either)

   1. from https://github.com/rendiix/termux-aapt or https://github.com/ReVanced/aapt2
   2. from AOSP / NDK source: Cross-compile aapt2 or aapt for aarch64-linux-android (API level matching your device)
2. Push a prebuilt Android aapt2 (or aapt) executable to /data/local/tmp/aapt2:
adb push .\\aapt2 /data/local/tmp/aapt2
Verification: adb shell ls -l /data/local/tmp/aapt2 shows the file and byte size.



* mark executable and test



adb shell chmod 755 /data/local/tmp/aapt2
adb shell /data/local/tmp/aapt2 dump badging /data/app/\~\~...==/com.android.chrome-.../base.apk | grep application-label
Verification: application-label: lines print directly in the shell without pulling the APK to Windows.



python "D:\\Share\\htdocs\\llm\\list-mobile-apps\\list-mobile-apps.py" --run-android --remote-aapt2 /data/local/tmp/aapt2 --locale fr



ios:



get-StartApps | Where-Object {$\_.Name -like "*Appareils Apple*"}
Start-Process "shell:AppsFolder\\AppleInc.AppleDevices\_nzyj5cx40ttqa!App" -WindowStyle Minimized
idevice\_id
python /d/Share/htdocs/llm/list-mobile-apps/list-mobile-apps.py --run-ios
Stop-Process -Name "AppleDevices" -Force



both:



python "D:\\Share\\htdocs\\llm\\list-mobile-apps\\list-mobile-apps.py" --run-android --run-ios --remote-aapt2 /data/local/tmp/aapt2 --locale fr



