@echo off
date /T
time /T
python "D:\Share\htdocs\llm\list-mobile-apps\list-mobile-apps.py" --run-android --run-ios --remote-aapt2 /data/local/tmp/aapt2 --locale fr -vv > debug.log 2>&1
date /T
time /T

