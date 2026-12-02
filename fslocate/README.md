# fslocate

Builds/updates a locate database by reading filesystem metadata **directly from the raw volume, read-only**
(like WizTree), instead of walking directories. The database is persistent: an existing file is opened,
merged and atomically rewritten, so volumes that are offline keep their entries.

| Filesystem | Method |
|---|---|
| NTFS | raw `$MFT` parse (data runs, fixups, `$FILE_NAME`, hard links) |
| FAT12/16/32, exFAT | raw FAT + directory clusters (LFN supported) |
| ext2/3/4 | raw superblock/inode table, extents + block maps, htree dirs (no meta_bg; inline_data partial) |
| Btrfs | raw superblock/chunk tree/root tree, every subvolume (single device; SINGLE/DUP/RAID1 profiles; no RAID0/10/5/6) |
| XFS v4/v5 | raw AG inodes; shortform, block, leaf/node and btree-mapped directories (log not replayed) |
| HFS+ / HFSX / HFS | raw catalog B-tree (incl. HFS+ inside an HFS wrapper; MacRoman names for classic HFS); journal not replayed, names kept in on-disk NFD |
| anything else (APFS, ext4, UFS, ZFS...) | `--auto` falls back to a plain `readdir` walk (POSIX only) |

Output formats: `mlocate` (default, also the input for `plocate-build`) and `gnu` (LOCATE02, write-only).

## Build
    cmake -B build -S . && cmake --build build
    # macOS universal: cmake -B build -S . -DCMAKE_OSX_ARCHITECTURES="x86_64;arm64"

## Use (raw devices need root / Administrator)
    fslocate -d /dev/sdb1:/mnt/usb -o my.db           # NTFS/FAT/exFAT/ext/Btrfs/XFS/HFS volume or image file
    fslocate -d C: -d D: -o my.db                      # Windows
    fslocate -a -o my.db                               # every mounted local volume (raw parsing only)
    fslocate -a -t -o my.db                            # ... unknown filesystems / unopenable volumes fall back to a tree walk
    fslocate -a -f mlocate -o mlocate.db && plocate-build mlocate.db plocate.db
    fslocate -o my.db -S                               # my.db: 12384 directories, 142934 files (mlocate format)
    fslocate -o my.db report 2024                      # paths containing "report" OR "2024"
    fslocate -o my.db -A -i report 2024                # ... containing both, case-insensitive
    fslocate -o my.db -W '*/Docs/*.txt'                # wildcards
    fslocate -o my.db -E '\.(c|h)$'                    # extended regex; -G basic, -P Perl

`-a` and `-t` are separate: `-a` selects the volumes, `-t` decides what happens to those that
cannot be parsed or opened. `-t` also applies to `-d /dev/...` sources (not to image files).
The database is written with mode 0600; `-x PATH` excludes subtrees, `-n` ignores the old file.
Short options can be bundled (`-iE`). Patterns are positional and imply search mode; use `--` before
patterns that start with `-`. Search exit status: 0 = matches, 1 = none, 2 = invalid pattern.

## Pattern types (last of -W -E -F -G -P wins, default -F)
* `-F` substring. `-W` wildcards `*` `?` (`\` escapes): with a wildcard the whole path must match,
  without one it is a substring test, like locate.
* `-G`/`-E` are implemented by a built-in portable engine (no `<regex.h>` needed, same behaviour on every OS),
  checked against GNU grep: classes, intervals, groups, alternation, back-references, `\w \W \s \S \b \B \< \>`.
* `-P` is a common Perl subset, not PCRE: `\d \w \s \b` (ASCII-only like PCRE without UCP), `\A \z`, `\xHH`,
  `\Q..\E`, `(?:)`, `(?i)`, `(?i:)`, named groups, lookahead and lookbehind, lazy/possessive suffixes
  (treated as greedy: same yes/no answer). No atomic groups, recursion or conditionals.
* Matching is on UTF-8 characters; case folding covers ASCII and Latin-1. A pattern that blows a step
  budget on some path is reported once and treated as non-matching for that path.

## Notes
* FAT/exFAT timestamps have no time zone and are stored as UTC. Windows paths are stored as `C:/dir/file`.
* `-S`, `-l` and search read mlocate-format files only (GNU LOCATE02 is write-only).
* plocate checks that files still exist when searching, so unmounted volumes only show up with `fslocate -s`.
* Raw reads of a mounted, busy volume can race with writers; the result is a point-in-time approximation.
* On Windows, non-ASCII command-line arguments/paths depend on the ANSI code page.
