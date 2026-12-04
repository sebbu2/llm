# Hex Format Bridge (`hfb`)

`hfb` is a converter and a census for binary structure definitions. It reads the
schema languages of twelve hex editors and reverse-engineering tools into one
intermediate representation (IR), then writes that IR back out in any of the
twelve languages. Every dialect is both an input and an output, so a 010 Editor
Binary Template can be turned into a Kaitai Struct file, a Kaitai file into an
ImHex pattern, an ImHex pattern into a GNU poke pickle, and so on, in any
combination -- 12 sources x 12 targets.

Around the converter sits the rest of the toolbox: a format catalog harvested
from the upstream libraries of all twelve tools, a 12x12 cross-conversion
matrix, a support matrix, a sample corpus with assertions, and a reparse check
that reads every emitted file back into the IR and compares the two schemas.

Current state of this tree:

| Measure | Value |
| --- | --- |
| Dialects parsed and emitted | 12 / 12 |
| Upstream schemas converted, per target | 2720 of 2836 (116 declare no layout) |
| Conversion rows in `report/conversions.csv` | 32640 ok, 0 error, 0 unsupported, 116 empty |
| Reparse round trips (`report/validation.json`) | 32640 checked, 32640 ok |
| 12x12 cross matrix (`report/cross_matrix.csv`) | 5760 of 5760, 144 cells |
| Formats in the catalog (`report/formats.csv`) | 2794 (1093 file formats, 1701 protocol dissectors) |
| Sample suite (`hfb test`) | 21 samples, 252 cells ok, 101 assertions, 0 failing |
| Unit tests (`pytest`) | 33 passed |

## Requirements and install

Python 3.9 or newer. The only third-party dependency is PyYAML, used by the
Kaitai reader and writer; everything else is the standard library.

```sh
cd /home/user/workspace
python3 -m pip install -e .        # installs the `hfb` entry point and PyYAML
hfb --version                      # hfb 0.5.0
```

Without installing you can run the same thing as a module:

```sh
python3 -m hfb --version
```

## Converting one file

```
hfb -i INPUT -o OUTPUT [-f FROM] [-t TO] [-v] [-V]
```

| Flag | Long form | Meaning |
| --- | --- | --- |
| `-i` | `--input FILE` | schema to read |
| `-o` | `--output FILE` | file to write; an existing directory (or a path ending in `/`) is also accepted, in which case the schema id names the file |
| `-f` | `--from LANG` | input dialect; guessed from the extension when omitted |
| `-t` | `--to LANG` | output dialect; guessed from `-o`, and defaults to `kaitai` |
| `-V` | `--version` | print `hfb 0.5.0` and exit |
| `-v` | `--verbose` | explain the parse and the conversion on stderr; repeat for more detail |

`-V` is version and `-v` is verbose: the two flags differ only in case, so the
short forms were split that way. `-v` prints the input size, the dialect chosen,
a schema summary (types, fields, enums, endianness, root), every conversion
warning, the emitted size, and the output path. Without `-v` the command prints
just the path it wrote, which makes it usable in shell pipelines.

Accepted values of `LANG` are the twelve dialect keys plus their aliases:
`kaitai` (`ksy`, `kaitai_struct`), `hexpat` (`imhex`), `bt` (`010`), `poke`,
`wireshark` (`lua`), `synalyze` (`grammar`, `ufwb`, `xml`), `okteta`,
`binja`, `hexfiend` (`tcl`), `hexneo`, `ultraedit` (`js`, `javascript`),
`rehex`. Extensions are inferred from `.ksy`, `.hexpat`, `.bt`, `.pk`,
`.grammar`, `.tcl`, `.osd`, `.py`, and `.json`.

### Examples

```sh
# 010 Editor binary template -> Kaitai Struct, with a narration of the parse
hfb -i ../bt010/PNG.bt -o out/png.ksy -f bt -t kaitai -v

# Kaitai -> ImHex; both dialects are guessed from the extensions
hfb -i out/png.ksy -o out/png.hexpat

# ImHex pattern -> GNU poke pickle, written into a directory
hfb -i ../ImHex-Patterns/patterns/image/png.hexpat -o out/poke -t poke

# One schema to all twelve targets at once (writes twelve files)
hfb convert ../kaitai_struct_formats/image/png.ksy --from ksy --outdir out/all
```

A conversion never silently drops something. Constructs the IR cannot express
-- a loop whose trip count depends on a value read earlier in the same struct,
a function that mutates parser state, a computed field offset -- are recorded as
warnings on the schema, reported by `-v`, and kept in the emitted file as a
comment plus a plausible static shape. Reading the file back with `hfb` shows
the same warning, because the loss is a property of the IR, not of the writer.

What the parsers understand beyond plain structs and fields: ImHex `match` maps
to a switch, ImHex and 010 `for` loops map to repeats, 010 `switch`, `do ..
while`, bare scope blocks and parameterised struct templates are handled, and
010 function definitions are recorded and inlined at their call sites (with a
recursion guard). Kaitai enums keep their value-to-name mapping in both
directions.

## Harvesting the catalog

The catalog is not hand-written. Every row comes from a file that ships with one
of the tools, and the tool is credited in the `impl` column. Clone the upstream
libraries, then run `hfb list`:

```sh
# 010 Editor: download the template repository zip from
# https://www.sweetscape.com/010editor/repository/ and unpack it to /tmp/bt010
git clone --depth 1 https://github.com/WerWolv/ImHex-Patterns           /tmp/ImHex-Patterns
git clone --depth 1 https://github.com/kaitai-io/kaitai_struct_formats  /tmp/kaitai_struct_formats
git clone --depth 1 https://github.com/wireshark/wireshark              /tmp/ws
git clone --depth 1 https://github.com/HexFiend/HexFiend                /tmp/HexFiend
git clone --depth 1 https://git.savannah.gnu.org/git/poke.git           /tmp/poke
git clone --depth 1 https://github.com/KDE/okteta                       /tmp/okteta
git clone --depth 1 https://github.com/Vector35/binaryninja-api         /tmp/binaryninja-api
git clone --depth 1 https://github.com/Vector35/community-plugins       /tmp/Community-Plugins
# Synalyze It! grammars, Hex Editor Neo's structure library and ReHex's
# plugins are not on a public mirror: export them from the tools and put them
# in /tmp/Grammars, /tmp/hexneo-lib and /tmp/rehex/plugins.
```

The paths above are the defaults. Each one can be overridden with an
environment variable, which is how to point `hfb` at a corpus that lives
somewhere else:

| Tool | Default path | Variable |
| --- | --- | --- |
| 010 Editor templates | `/tmp/bt010` | `HFB_BT_DIR` |
| ImHex patterns | `/tmp/ImHex-Patterns/patterns` | `HFB_HEXPAT_DIR` |
| Kaitai formats | `/tmp/kaitai_struct_formats` | `HFB_KSY_DIR` |
| Wireshark dissectors | `/tmp/ws/epan/dissectors` | `HFB_WIRESHARK_DIR` |
| Wireshark wiretap | `/tmp/ws/wiretap` | `HFB_WIRETAP_DIR` |
| Synalyze grammars | `/tmp/Grammars` | `HFB_GRAMMARS_DIR` |
| Hex Fiend templates | `/tmp/HexFiend/templates` | `HFB_HEXFIEND_DIR` |
| Okteta structures | `/tmp/okteta` | `HFB_OKTETA_DIR` |
| GNU poke pickles | `/tmp/poke/pickles` | `HFB_POKE_DIR` |
| ReHex plugins | `/tmp/rehex/plugins` | `HFB_REHEX_DIR` |
| Binary Ninja views | `/tmp/binaryninja-api` | `HFB_BINJA_DIR` |
| Binary Ninja plugin index | `/tmp/Community-Plugins/plugins.json` | `HFB_BINJA_INDEX` |
| Hex Editor Neo library | `/tmp/hexneo-lib` | `HFB_HEXNEO_DIR` |

```sh
hfb list                       # 1093 file formats: key, extensions, owning tools
hfb list --category all        # 2794 rows, protocol dissectors included
hfb list --category protocol   # 1701 protocol dissectors only
```

Extensions are normalised before matching (`jpeg`/`jpg`, `elf32`/`elf64`/`elf`,
`dosdate`/`dos`, and so on), so a Kaitai file for one variant and an ImHex
pattern for another land on the same row.

### Which corpora can be read back

The catalog only knows file names; `hfb/harvest.py` turns the same scan into a
list of *sources* that `hfb batch` can parse. Nine of the twelve tools ship
machine-readable schemas, so their files are both catalog rows and conversion
sources:

| Native reader | Corpus | Files | What it reads |
| --- | --- | --- | --- |
| `lang/bt.py` | 010 Editor | 343 | Binary Template source |
| `lang/hexpat.py` | ImHex | 302 | pattern language, local `#include` inlined |
| `lang/kaitai.py` | Kaitai Struct | 193 | YAML `.ksy` |
| `lang/native.py` | Wireshark | 1723 | `proto_tree_add_item` / `hf_*` field tables in dissector C |
| `lang/native.py` | Synalyze It! | 122 | `ufwb` XML grammar |
| `lang/native.py` | GNU poke | 63 | `.pk` pickle source |
| `lang/native.py` | Hex Fiend | 55 | Tcl template |
| `lang/native.py` | Hex Editor Neo | 26 | C-like structure library (also reads `.ksy`) |
| `lang/native.py` | Okteta | 9 | `.osd` XML structure definition |

That is 2836 files. Binary Ninja's `binaryninja-api` and ReHex's plugin tree
are C++/Lua *code* with no declarative layout, and UltraEdit publishes no
template corpus at all, so those three tools stay targets only -- they gain
every converted row but contribute none. Wireshark's `wiretap/file_access.c`
is skipped as a source because it is a table of 98 file-format names rather
than a field layout.

## Making the listings

Three commands write the report tables. They read `report/conversions.csv` to
know what has been converted, so run `batch` before `matrix` if you want the
`C` (converted) cells in the support matrix to be accurate.

```sh
# 1. convert every upstream schema to every target; writes the CSV and the tree
python3 -m hfb batch
#    -> out/converted/{kaitai,hexpat,bt,poke,wireshark,...}/
#    -> out/conversion_results.csv, report/conversions.csv
#    prints per-target {ok, error, unsupported, empty, fields, bytes}

# 2. the 12x12 cross-conversion matrix
python3 -m hfb cross --per-lang 40 --seed 7
#    -> report/cross_matrix.csv   (rows = source dialect, columns = target)
#    -> report/cross_matrix.json, report/cross_failures.csv

# 3. the format catalog and support matrix
python3 -m hfb matrix
#    -> report/formats.csv         (2794 rows: format, extensions, per-tool owners)
#    -> report/support_matrix.csv  (Y = native, C = converted, plus counts)
#    -> report/coverage.json       (per-tool native/converted totals, top gains)

# 4. reparse everything that was emitted, to prove the round trip
python3 -c "import json;from hfb.validate import reparse_emitted as r;json.dump(r('out/converted'),open('report/validation.json','w'),indent=1)"
```

`hfb cross` samples 40 schemas per dialect (all of them when a dialect has
fewer), converts each to the other eleven dialects, and then parses every
emitted file back, so a cell only counts as passing when the text is both
produced and readable. `--seed` changes the sample.

## Running the tests

```sh
python3 -m hfb samples        # write 21 reference samples into out/samples/
python3 -m hfb test           # parse every sample with every emitted schema
python3 -m pytest tests -q    # 33 unit tests: IR, parsers, emitters, CLI
```

`hfb test` builds the sample corpus if it is missing, then, for each of the 21
samples (PNG with its `tEXt`, `iTXt` and `CgBI` chunk variants, GIF, ZIP, ELF,
PE, WAV, a tar archive, a gzip stream, a filesystem image, and a few small
synthetic structs), runs the schema of each of the twelve dialects against the
bytes and checks the fields the sample declares. The output is 252 cells -- 21
samples x 12 dialects -- all `ok`, plus 101 declared assertions checked by
value, none failing.

## Layout

```
hfb/
  ir.py            the intermediate representation: Schema, Type, Field, Enum
  convert.py       dialect registry, aliases, to_ir(), convert()
  cli.py           the command line described above
  catalog.py       harvesting and normalisation, writes report/formats.csv
  coverage.py      support matrix and coverage counts
  crossmatrix.py   the 12x12 matrix
  batch.py         tree-wide conversion with per-file accounting
  samples.py       the sample corpus and its declared assertions
  testkit.py       runs each schema of each dialect over each sample
  validate.py      reparse every emitted file and diff it against the source IR
  lint.py          finds stale or missing metadata in emitted files
  lang/            one module per dialect family: bt, hexpat, kaitai, desc_io,
                   native (Wireshark C, Synalyze XML, Okteta OSD, poke,
                   Hex Editor Neo, Hex Fiend Tcl)
  harvest.py       which catalog files are parseable sources, per tool
tests/test_hfb.py  unit tests
report/            generated tables (formats, support matrix, cross matrix, conversions)
out/               generated trees and samples
examples/          a few hand-written schemas used by the docs and tests
REPORT.md          the long-form write-up: method, numbers, per-dialect notes, limits
```

## Limits worth knowing

- 116 of the 2836 harvested files declare no field layout at all: 66 Wireshark
  dissectors that only register a protocol name and never add a field, 25 010
  syntax-highlighting templates (`CSS.bt`, `SQL.bt`, `Python.bt` and friends,
  plus `MongoDBWireProtocol.bt`, which contains only functions), 17 poke
  pickles that define functions rather than a type, 6 Hex Fiend disassembler
  templates, and 2 Synalyze grammars. They are counted as `empty`, not as
  failures.
- A loop whose trip count depends on a value read earlier in the same struct,
  or on a template parameter, is emitted once with a warning instead of being
  unrolled. The `s_header.SectionFileOffsets[i]` pattern in ELF templates is
  the common case.
- UltraEdit has no public template corpus, so it contributes zero native rows;
  it appears in the catalog only as a conversion target.
- Conversion is textual and structural; none of the commercial editors were
  driven through their GUI to validate the emitted files. The evidence for
  correctness is the reparse loop and the sample suite, both of which are in
  this tree and reproducible with the commands above.
