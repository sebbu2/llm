#!/usr/bin/env bash
hfb list 2>/dev/null | tr -s ' ' | cut -d' ' -f 3 | tr -d '\r' | tr ',' '\n' | sort | uniq -c

