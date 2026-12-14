#!/usr/bin/env bash
hfb list | tr -d '\r' > list.txt
cat list.txt | grep -oP '(?<=\s)([^\s]+)$' | tr ',' $'\n' | sort | uniq -c

