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

Output formats (`-f`):
* `mlocate` (default): the richest one; `plocate-build mlocate.db plocate.db` converts it.
* `plocate`: native `plocate.db`, readable by the real `plocate` (checked against plocate 1.1.19, header version 1 /
  max_version 2). Needs libzstd at build time (see Build). Written with FOR/CONSTANT posting-list blocks and no
  zstd dictionary, so files come out roughly 5-15% larger than `plocate-build`'s. `-b N` sets paths per block
  (default 32). The covered mount points are kept in the file's conf block, so it can be updated in place.
* `gnu`: GNU LOCATE02. It carries no volume information, so an existing GNU file is replaced, not updated.
Reading (`-l`, `-s`/patterns, `-S`) detects mlocate, plocate and GNU files automatically; an existing mlocate or
plocate file is merged on update whichever output format is chosen.

## Build
    cmake -B build -S . && cmake --build build
    # native plocate support needs libzstd: found via CMake config / pkg-config / find_library
    # (apt install libzstd-dev, brew install zstd, vcpkg install zstd, ...). If it is not installed:
    #   cmake -B build -S . -DFSLOCATE_FETCH_ZSTD=ON      (downloads and statically links zstd 1.5.6)
    # Without libzstd everything else works; only -f plocate and reading plocate files are disabled.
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
* `-S` prints `N directories, M files (mlocate format)` for mlocate files and `N entries (... format)` for GNU
  and plocate files, which cannot tell directories from files. The end-of-scan line is the same line.
* plocate only filters out files that no longer exist (and applies access checks) when the database's visibility flag is set.
  Native files from `-f plocate` leave it off by default, so entries of unmounted volumes are still found; `--visibility` turns
  it on. Databases converted by `plocate-build` have the flag on by default.
* Raw reads of a mounted, busy volume can race with writers; the result is a point-in-time approximation.
* On Windows, non-ASCII command-line arguments/paths depend on the ANSI code page.
