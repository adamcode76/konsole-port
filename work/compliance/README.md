# Konsole Windows source and notice assembly

Run this after populating the final application tree. The tool reads the tree without changing it. Its output and intermediate files stay beside this document.

```powershell
& .\work\compliance\Build-Notices.ps1 -Stage .\work\stage
```

Copy the contents of `work\compliance\notices` to the package root before making the portable ZIP and installer. Supply `work\compliance\Konsole-Dependency-Sources.zip` alongside those binaries and the separate modified application source archive. The application source archive should include its build and installer scripts, dated change notes, any additional local sources and this tool. Copy these scripts, this document, the `common` folder and the `recipe-overrides` folder for the tool. The generated caches and logs are unnecessary in that archive.

## Build inputs

Use Node.js 22 or newer, Python 3.11 or newer, Git, curl.exe, and MSYS2 with its existing trusted signing keyring, bsdtar, zstd and GnuPG. The script accepts `-Python` for a Python executable, `-Offline` to make a cache miss an error, and `-ReuseCatalog` if the binary cache is unchanged. Reserve `-RuntimeOnly` for development runs during staging. It permits an incomplete application tree.

The default layout uses `work\sdk\var\lib\pacman\sync\ucrt64.db`, its matching downloads under `work\sdk\var\cache\pacman\pkg`, and additional packages in `work\fast\extra`. Use the signed catalog from the original installation. The unpacked runtime SDK can live anywhere. The scripts also read `work\konsole`, `work\install`, `work\fonts`, `work\conpty-redist`, `work\downloads`, `work\shells\pwsh` and `work\qt-portable`. The environment variables `KONSOLE_WORK`, `KONSOLE_SDK` and `MSYS2_ROOT` override the default roots. `KONSOLE_SDK` refers to the package database root.

## Validation

The catalog records binary package SHA-256 values, licensing metadata and resolved package versions. The indexer compares each cached binary package with the catalog and reads its original `.MTREE`, `.BUILDINFO` and shipped notices. Payload ownership is based on exact hashes, with separate handling for application files, external assets and the locally rebuilt QtCore DLL. The installer always includes NSIS attribution.

The fetcher validates detached source archive signatures against the local MSYS2 pacman trust database. The source checker validates `.SRCINFO` input hashes, including the archived Winpthreads Git revision, and compares the recipe to the binary package's recorded hash. Entries marked `SKIP` retain their measured SHA-256 in the manifest. They are covered by the outer source archive signature. No package recipe runs during collection.

If an additional locally compiled binary appears in `reports\inventory.json` under `unmatched`, include its complete source with the release. Add a record to `local-payload.json` keyed by the lowercased forward-slash relative path. Each record needs `owner`, `source` and the exact staged SHA-256 in `sha256`. An optional `package` names the original MSYS2 binary package when a local component derives from it. Run the tool again after changing the payload.

## Provenance

The common recipe helpers and packaging license were retrieved from [MSYS2 MINGW-packages at fef1bbac](https://github.com/msys2/MINGW-packages/tree/fef1bbac9eb4a480367550c9eaf878bbff35c222/mingw-w64-PKGBUILD-common). The [Phonon override](https://github.com/msys2/MINGW-packages/blob/b6b61e7da65793bfcb458b98130ba3cb302b199a/mingw-w64-phonon/PKGBUILD) matches the UCRT64 binary recipe hash for 4.12.0-3. The source mirror retained an earlier recipe with Qt 5 and Qt 6 variants. Both recipes use the identical original upstream tarball and checksum.
