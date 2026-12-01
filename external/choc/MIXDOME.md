# choc in MixDome

[choc](https://github.com/Tracktion/choc) by Tracktion Corporation, ISC licence (`LICENSE.md`), used for the Stage's window.

- **Commit**: `8af031c2ba4f5723f4b0a5ca14e0b4984af15b0e` (2026-10-23), raw files, fetched 2026-11-18.
- **Files**: `choc/gui/choc_WebView.h` and the choc files it includes, followed to the end (17 files with `LICENSE.md`, 1.36 MB). Only some of them are compiled on Windows; the others are kept so that the set is the one choc's own includes name.
- **Inside `choc_WebView.h`**: Microsoft's `WebView2Loader.dll`, version 1.0.2365.46, as bytes (x64: 162 392, ARM64: 138 216), loaded from memory. Its licence is printed in the header before the bytes (BSD-style, "Microsoft WebView2Loader.dll redistributable file license") and is repeated in MixDome's third-party notices.
- **One change of MixDome's**, in `choc_WebView.h`, `getUserDataFolder()`: when `CHOC_WEBVIEW_USER_DATA_FOLDER` is defined, the function returns it (a `std::wstring` expression) instead of choc's `%APPDATA%\<the host's program name>`, which every choc-based plug-in in a host shares. MixDome defines it to `%LOCALAPPDATA%\MixDome\WebView2`. Without the macro the file behaves as choc's. SHA-256 of the file as fetched: `f7fcfc41267a442aad7d7e48693287f5508c24df8aecb156c8372067a1560a9d`.

To update: fetch the same files at a newer commit, carry the change over, record the commit here.
