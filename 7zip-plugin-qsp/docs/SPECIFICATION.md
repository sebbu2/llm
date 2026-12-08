# Technical Specification — QSP 7-Zip Plugin

## 1. Archive Handler Contract

The plugin implements `IInArchive` and exports 7-Zip format discovery entry points:

* `GetNumberOfFormats(uint32_t* numFormats)`
* `GetHandlerProperty(uint32_t propID, PROPVARIANT* value)`
* `GetHandlerProperty2(uint32_t formatIndex, uint32_t propID, PROPVARIANT* value)`
* `CreateObject(const GUID* clsid, const GUID* iid, void** outObject)`

### Handler Metadata

* **Name (`kName`):** `L"QSP"`
* **Extensions (`kExtension`):** `L"qsp gam qsps qsp-txt txt-qsp tqsp sav qproj aqsp"`
* **Update / Write (`kUpdate`):** `VARIANT_FALSE` (read-only virtual extraction)

## 2. Virtual Item Generation Rules

When `IInArchive::Open` reads an input stream into memory:

1. Detect encoding (`UTF-16LE` with or without `FF FE` BOM, `UTF-8` with or without `EF BB BF` BOM, or `Windows-1251` legacy single-byte encoding).
2. Identify the container signature or script structure (`QSPGAME`, `QSPSAVEDGAME`, legacy `.gam` numeric header, or `.qsps` location markers).
3. Reverse the `QSP_CODREMOV = 5` character/byte shift on encoded lines.
4. Populate the virtual item table (`std::vector<VirtualFile>`):
   * For `QSPGAME` / legacy `.gam`: emit `<stem>.qsps` and `<stem>.txt`.
   * For `.qsps` scripts: emit `<stem>.txt`.
   * For `QSPSAVEDGAME` (`.sav`): emit `<stem>.txt`.

## 3. Extraction & Password Policy

* `Extract` writes generated UTF-8 buffers to `ISequentialOutStream` in `kExtract` mode, or validates buffers in `kTest` mode.
* Password prompts are intentionally disabled: even if a `.qsp` file stores a non-`"No"` password string in its header, opening and extraction proceed without prompting the user.
