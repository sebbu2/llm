#!/usr/bin/env bash
set -o braceexpand
shopt -s extglob
shopt -s nullglob
DIR=$(cargo metadata --no-deps --format-version 1 | sed -n 's/.*"target_directory":"\([^"]*\)".*/\1/p')
cargo build -F http2 -F tls -F http3
status=$?
if [ $status -eq 0 ]
then
	files=("$DIR/debug/merkletier."@(exe|pdb|d))
	(( ${#files[@]} > 0 )) && cp -t . "${files[@]}"
fi
exit $status

