# fslocate

Builds/updates a locate database by reading filesystem metadata **directly from the raw volume, read-only**
(like WizTree), instead of walking directories. The database is persistent: an existing file is opened,
merged and atomically rewritten, so volumes that are offline keep their entries.

| Filesystem | Method |
|---|---|
| NTFS | raw `$MFT` parse: data runs, fixups, `$FILE_NAME`, hard links, names kept in extension records (`$ATTRIBUTE_LIST`), fragmented `$MFT`, `$MFTMirr` fallback |
| FAT12/16/32 | raw FAT + directory clusters, long names, CP437 short names |
| exFAT | raw FAT / contiguous directories, entry-set checksums verified |
| ext2/3/4 | superblock/inode table, extents + block maps, htree dirs, `meta_bg`; inline_data directories that spill into xattrs are not followed (warned) |
| Btrfs | chunk tree/root tree, every subvolume (single device; SINGLE/DUP/RAID1 profiles; no RAID0/10/5/6) |
| XFS v4/v5 | AG inodes; shortform, block, leaf/node, btree-mapped directories; `NREXT64`, `bigtime` |
| HFS+ / HFSX / HFS | raw catalog B-tree, HFS+ in an HFS wrapper, MacRoman for classic HFS; HFS+ names normalized to NFC; journal not replayed |
| APFS | container superblock (newest checkpoint), object maps, volume B-trees; one directory per volume if several; encrypted volumes are skipped; snapshots ignored |
| ZFS | vdev labels, newest uberblock, MOS, dataset tree, ZPL directories (micro and fat ZAPs); single-disk, mirror and RAIDZ1-3 vdevs (all members must be given: `-d dev1,dev2,...:MNT`, any order); child datasets mount over their parent's directory; lz4/lzjb/zle/uncompressed metadata and embedded blocks; no big-endian pools, encryption, gang blocks, gzip/zstd metadata or snapshots |
| ReFS 1.x / 3.x | superblock, newest checkpoint, object table, directory object trees; v3 virtual cluster numbers resolved through the container table. Checked on ReFS 1.2 and 3.2 images; 3.4+ layouts are untested |
| ISO 9660 / Joliet / Rock Ridge | volume descriptors, Joliet (UCS-2) or Rock Ridge names (CE continuation, CL/RE relocated deep directories), multi-extent files |
| UDF 1.01 - 2.60 | anchor, volume descriptors, physical / sparable / virtual (VAT 1.50, 2.00+) / metadata partitions, file and extended file entries, embedded data. Metadata partitions (UDF 2.50/2.60, Blu-ray) are implemented from the specification but could not be tested: no sample image exists here |
| anything else | `-a -t` falls back to a plain `readdir` walk on POSIX |

Not supported: Storage Spaces (a pool layer below the filesystem, no sample available).

### Optical discs
CD, CD-ROM XA, Video CD / SVCD, DVD (incl. DVD-Video), Blu-ray (incl. BDMV/AVCHD), HD DVD and audio CDs are handled as disc images or drives:
`fslocate -d disc.iso:/mnt/cd`, `fslocate -d /dev/sr0:/mnt/cd`, `fslocate -M disc.iso` (describes the disc, then exits).
Sector layouts 2048, raw 2352 (Mode 1 / Mode 2 XA), 2336 and 2448 are detected; Nero `.nrg` data tracks are located from the Nero
trailer; a CUE sheet is not parsed (pass the `.bin`). Disc type is recognized from its content (VIDEO_TS, BDMV, HVDVD_TS, MPEGAV/MPEG2...)
and size class; audio CDs are recognized (raw CD-DA, Nero disc-at-once) but have no files to list.

Multi-session and rewritable discs: every session leaves volume descriptors at its start + 16 (and a UDF anchor); sessions are found by
scanning. `--sessions MODE` chooses what is listed:

| mode | meaning |
|---|---|
| `last` (default) | what an operating system mounts: the newest session's tree |
| `merge` | every session; for a path present in several, the newest version wins; files that only exist in older sessions stay visible |
| `all` | like merge, but a replaced file keeps its older version as `name (session N)` |
| `each` | one directory per session (`session 1`, `session 2`...) |

Limit: on overwritable media (DVD+RW, BD-RE) a new session overwrites the volume descriptor at sector 16, so older trees are no longer
reachable by their descriptors; only the newest tree is found there (carving orphaned directories is not done). WinFS never shipped as an on-disk format (it was a store layered over NTFS), so there is nothing to read.

`-D DEV[:MNT]` scans a whole disk or disk image: MBR (with logical partitions), GPT (512/4096-byte sectors) and Apple Partition Map are
read, and each partition with a supported filesystem is stored under `MNT/<partition name>` (nested tables one level deep).

Locate database formats, **all readable and writable** (`-f` picks the output, the input is detected automatically):

| Format | Notes |
|---|---|
| `mlocate` (default) | directory records with mtimes; the only one that keeps the directory/file distinction |
| `plocate` | native `plocate.db`, readable by the real `plocate` (checked against 1.1.19; header version 1, max_version 2). Needs libzstd at build time. FOR/CONSTANT posting-list blocks and no zstd dictionary, so files are ~5-15% larger than `plocate-build`'s. `-b N` = paths per block (default 32). |
| `gnu` | GNU findutils `LOCATE02` (front-coded). Checked in both directions with the real `locate` and `frcode` of findutils 4.9. The pre-4.0 bigram format is not supported. |
| `slocate` | slocate's format, which differs from LOCATE02: the file starts with the ASCII security level (`0`/`1`) and a NUL instead of the `LOCATE02` header, and the first entry has no offset byte. Permissions are not stored. Written with level 0; `--visibility` writes level 1 (GNU locate and slocate then check that files still exist). Verified against GNU locate's slocate reader. |

mlocate and plocate files remember which mount points they cover; `gnu` and `slocate` files cannot, so when one of those
is updated, entries below the rescanned mount points are replaced and everything else is kept.

### Converting and updating
    fslocate -I old.gnu -o new.plocate -f plocate          # pure conversion, any format to any format
    fslocate -I old.db  -o new.db -f slocate -a            # convert and update from a new scan of all volumes
    fslocate -d /dev/sdb1:/mnt/usb -o my.db                # plain update: the -o file is read first (use -n to ignore it)
Converting a flat format (gnu, slocate, plocate) to mlocate rebuilds directory records from the paths: a path that
is the parent of another one is a directory, any leaf is taken for a file (empty directories cannot be told apart).

## Build
    cmake -B build -S . && cmake --build build
    # native plocate support needs libzstd: found via CMake config / pkg-config / find_library
    # (apt install libzstd-dev, brew install zstd, vcpkg install zstd, ...). If it is not installed:
    #   cmake -B build -S . -DFSLOCATE_FETCH_ZSTD=ON      (downloads and statically links zstd 1.5.6)
    # Without libzstd everything else works; only -f plocate and reading plocate files are disabled.
    # -P engine: PCRE2 if found, else PCRE (libpcre), else the built-in engine; force one with
    #   cmake -B build -S . -DFSLOCATE_PCRE=auto|pcre2|pcre|builtin     ('fslocate -V' prints the engine in use)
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
* `-P` uses PCRE2 when the build found it, else PCRE, else the built-in engine (`fslocate -V` says which).
  With PCRE2/PCRE you get the full library (UTF-8 mode, JIT when available). The built-in engine is a common Perl subset: `\d \w \s \b` (ASCII-only like PCRE without UCP), `\A \z`, `\xHH`,
  `\Q..\E`, `(?:)`, `(?i)`, `(?i:)`, named groups, lookahead and lookbehind, lazy/possessive suffixes
  (treated as greedy: same yes/no answer). No atomic groups, recursion or conditionals.
* Matching is on UTF-8 characters; case folding covers ASCII and Latin-1. A pattern that blows a step
  budget on some path is reported once and treated as non-matching for that path.

## Notes
* FAT/exFAT timestamps have no time zone and are stored as UTC. Windows paths are stored as `C:/dir/file`.
* `-S` prints `N directories, M files (mlocate format)` for mlocate files and `N entries (... format)` for GNU,
  slocate and plocate files, which cannot tell directories from files. The end-of-scan line is the same line.
* plocate only filters out files that no longer exist (and applies access checks) when the database's visibility flag is set.
  Native files from `-f plocate` leave it off by default, so entries of unmounted volumes are still found; `--visibility` turns
  it on. Databases converted by `plocate-build` have the flag on by default.
* Raw reads of a mounted, busy volume can race with writers; the result is a point-in-time approximation.
* On Windows, non-ASCII command-line arguments/paths depend on the ANSI code page.
