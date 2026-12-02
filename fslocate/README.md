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
    fslocate -d /dev/sdb1:/mnt/usb -o my.db           # NTFS/FAT/exFAT volume or image file
    fslocate -d C: -d D: -o my.db                      # Windows
    fslocate -a -o my.db                               # every mounted local volume
    fslocate -o my.db -s report -i                     # search (also -l to list all)
    fslocate -a -f mlocate -o mlocate.db && plocate-build mlocate.db plocate.db

The database is written with mode 0600; `-x PATH` excludes subtrees, `-n` ignores the old file.

## Notes
* FAT/exFAT timestamps have no time zone and are stored as UTC. Windows paths are stored as `C:/dir/file`.
* plocate checks that files still exist when searching, so unmounted volumes only show up with `fslocate -s`.
* Raw reads of a mounted, busy volume can race with writers; the result is a point-in-time approximation.
* On Windows, non-ASCII command-line arguments/paths depend on the ANSI code page.
