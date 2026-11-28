<div align="center">

<img src="assets/logo.png" alt="clipboard" width="84" height="84" />

# clipboard

Lightweight Win32 clipboard manager for Windows 10/11. Single native C++ binary, no STL, no WinRT/XAML, no background cloud sync.

![Platform](https://img.shields.io/badge/platform-Windows%2010%2F11-0078D4?style=flat-square)
![Win32](https://img.shields.io/badge/API-Win32%20%2B%20GDI%2B-444?style=flat-square)
![License](https://img.shields.io/badge/license-MIT-green?style=flat-square)

</div>

---

> [!WARNING]
> This project was built entirely with AI assistance. Review the source code before running it in sensitive environments.

## Why should you use our clipboard instead of Microsoft's?

| | Windows `Win+V` | Our clipboard |
|---|---|---|
| **Cloud sync** | With "Sync across your devices" enabled, `cbdhsvc` uploads copied text (including API keys or tokens) to Microsoft servers | Strictly local. No Microsoft account link, no telemetry, no network calls |
| **Local storage** | Keeps system cache in `ConnectedDevicesPlatform` / `cbdhsvc` inside the user profile | Encrypts `%APPDATA%\clipboard\history.dat` with Windows DPAPI (`CryptProtectData`), tied to your Windows user |
| **Sensitive input** | Silently captures everything while active unless an app explicitly sets exclusion flags | One-click `Pause capture` in tray + respects `ExcludeClipboardContentFromMonitorProcessing` and `CanIncludeInClipboardHistory = 0` |
| **Formatting** | Pastes raw HTML/RTF styles, fonts, and backgrounds from Chrome, Word, or Notion | Pastes plain text by default, with `trim`, `single-line`, and `UPPER`/`lower` on right-click |
| **Files & colors** | Ignores `Ctrl+C` file copies (`CF_HDROP`) and treats hex colors as plain strings | Tracks `CF_HDROP` files/folders, renders `#HEX`/`rgb(...)` swatches, and previews/saves `CF_DIB` screenshots as PNG |
| **Image size limit** | `cbdhsvc` caps items at ~4 MB (large/high-DPI screenshots silently drop) | Captures `CF_DIB` screenshots up to 32 MB per image (up to 256 MB total in `history.dat`) |
| **Cleanup** | Stays until manually cleared or rebooted | Auto-clear TTL (`Never` / `7 days` / `30 days`) while keeping pinned entries |
| **Responsiveness** | `TextInputHost.exe` XAML flyout often lags after sleep or under load | Native Win32/GDI+ popup (~140 KB), opens at caret/cursor with `Space` quick look, auto Light/Dark, `RU`/`EN` |

> [!NOTE]
> History is not infinite: `history.dat` is capped at 256 MB by default (up to 200 total entries and 15 recent images). You can raise `HIST_MAX_FILE` in `src/storage.cpp` up to 1 GB at any time, with trade-offs: higher RAM usage on startup (the whole file is loaded into memory), slower `Ctrl+C` saves (the entire file is re-encrypted with DPAPI and rewritten on every copy), slower startup, and extra SSD write wear.

---

## Screenshots

| Screenshot (`CF_DIB`) + Quick Look | File (`CF_HDROP`) + Quick Look |
|---|---|
| ![Screenshot Quick Look](assets/tray.png) | ![File Quick Look](assets/popup.png) |

| Color Swatch (`#HEX`) | Real-time Filter |
|---|---|
| ![Color Swatch](assets/color.png) | ![Real-time Filter](assets/filter.png) |

---

## Build

Requires Visual Studio (MSVC v145) and the Windows 10/11 SDK:

```powershell
git clone https://github.com/souskarbuzu/clipboard.git
cd clipboard
MSBuild.exe clipboard.vcxproj /p:Configuration=Release /p:Platform=x64 /m
```

Output binary: `x64\Release\clipboard.exe`.

---

## How it works

```mermaid
sequenceDiagram
    participant App as Active App
    participant OS as Windows Clipboard
    participant CB as clipboard
    participant Disk as history.dat (DPAPI)

    App->>OS: Ctrl+C / Win+Shift+S
    OS-->>CB: WM_CLIPBOARDUPDATE
    CB->>OS: Check Exclude / CanStore flags
    CB->>Disk: CryptProtectData + WriteFile
    Note over App,CB: Hotkey or Win+V
    CB->>CB: Show popup near caret / cursor
    App->>CB: Click / Enter / Ctrl+1..9
    CB->>OS: SetClipboardData (text, CF_DIB, or CF_HDROP)
    CB->>App: Restore focus + SendInput Ctrl+V
```

---

## Controls

| Input | Action |
|---|---|
| `Ctrl+Shift+V` | Toggle popup near caret/cursor (changeable in tray) |
| Type | Filter history |
| `Click` / `Enter` | Paste selected entry |
| `Shift+Click` / `Shift+Enter` | Copy to clipboard without pasting |
| `Space` | Toggle Quick Look window |
| `Ctrl+1` .. `Ctrl+9` | Paste entry 1..9 |
| `Right-click` | Text transforms, open URL/path, copy path, save PNG |
| `Ctrl+P` | Pin / unpin entry |
| `Del` / `Ctrl+Del` | Delete entry |
| `Esc` | Close popup |

Tray menu options: `Hotkey` (presets + `Custom...`), `Use as default clipboard (Win+V)`, `Pause capture`, `Ignore list...`, `Auto-clear`, `Language` (`Auto` / `English` / `Русский`), `Clear unpinned`, `Start with Windows`.

---

## Guides

### Filter by type

Type directly in the search box to match text, or prefix the query with a type tag:

- `@img` — show screenshots and `CF_DIB` images only
- `@file` — show copied files and folders (`CF_HDROP`)
- `@color` — show `#HEX`, `rgb(...)`, and `rgba(...)` color entries

Tags combine with search text after a space (for example, `@file .exe` or `@color #64`).

### Process ignore list

Password managers (`keepass.exe`, `keepassxc.exe`, `bitwarden.exe`, `1password.exe`, `enpass.exe`) are ignored automatically. To exclude other apps (such as terminals or crypto wallets):

1. Right-click the tray icon -> `Ignore list...`
2. Add one executable name per line in `%APPDATA%\clipboard\ignore.txt` (for example, `windowsterminal.exe`)
3. Save the file — changes apply on the next copy without restarting

### Replace `Win+V` & Pause capture

- Enable `Use as default clipboard (Win+V)` in the tray menu to bind `Win+V` to `clipboard` without breaking normal `Ctrl+C` / `Ctrl+V`. Uncheck it anytime to restore the system panel.
- Toggle `Pause capture` before working with one-time codes or keys so nothing enters `history.dat` while paused.

---

## Security notes

- No network calls or telemetry.
- `history.dat` is encrypted with Windows DPAPI (`CryptProtectData`), bound to the current Windows user account.
- Clipboard updates marked with `ExcludeClipboardContentFromMonitorProcessing` or `CanIncludeInClipboardHistory = 0` are ignored.
- `Use as default clipboard (Win+V)` toggles the system `Win+V` binding cleanly and can be turned off from the tray at any time.

---

## Bugs & PRs

Hit a bug or weird edge case? Open an [issue](https://github.com/souskarbuzu/clipboard/issues) with your Windows version and steps to reproduce. If you want to fix it yourself or add something small, pull requests are welcome.

---

## License

[MIT](LICENSE)
