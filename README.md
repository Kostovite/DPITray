# <img src="assets/logo.png" width="40" alt=""> DpiTray

A small Windows tray front end for [GoodbyeDPI](https://github.com/ValdikSS/GoodbyeDPI).
Keep your hostnames in groups and switch groups or single hosts on and off.

This is an unofficial project, not affiliated with or endorsed by the GoodbyeDPI author.

## Features

- Tray icon: middle-click turns GoodbyeDPI on or off, left-click opens the manager.
- Groups of hosts, editable from the tray menu or a WinUI 3 window.
- "Connecting now": hostnames your programs look up, one click to add them.
- Lock icon that shows on or off. Use your own with **Change icon...** (`.ico` or `.png`).
- GoodbyeDPI is downloaded from its official release if it is missing.

The tray is plain C (Win32, no C runtime) and uses AVX2 only when the CPU has it. There are
two manager windows: a WinUI 3 one (C#, compiled to native code) and a plain Win32 one built
into the tray.

## Windows versions

| Windows | Tray | Manager window |
|---|---|---|
| 11, and 10 version 1809 or later | yes | WinUI 3 (classic available from the menu) |
| 7 SP1, 8, 8.1, older 10 | yes | classic |

x64 only. Run it as administrator. Nothing else needs installing to run it.

On Windows 7:

- GoodbyeDPI's driver needs update KB3033929 (SHA-256 signatures).
- The automatic download needs .NET Framework 4.5 or later, for TLS 1.2.
- "Connecting now" may stay empty; the DNS events it reads are documented from Windows 8 on.

To build (on Windows 10 or 11): Visual Studio Build Tools with the C++ workload, and the .NET 9 SDK.

## Install

Download from [Releases](https://github.com/Kostovite/DPITray/releases):

- `DpiTray-<version>-x64-setup.exe` installs to Program Files.
- `DpiTray-<version>-x64-portable.zip` runs from any folder.

Both include GoodbyeDPI and the runtime the manager window needs. They are not code-signed, so
Windows SmartScreen may warn you; `SHA256SUMS.txt` lists the checksums.

## Build and run

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
.\DpiTray.exe
```

To fetch GoodbyeDPI only, run `get-goodbyedpi.ps1`. It downloads release 0.2.3rc3 from
GitHub and refuses to install it if the SHA-256 checksum differs.

## Configuration

`DpiTray.ini` is created next to `DpiTray.exe` on first run, with a Steam group.

```ini
exe=goodbyedpi-0.2.3rc3-2\x86_64\goodbyedpi.exe
args=-e 2 --native-frag
connect=0
icon=

[+Steam]
steampowered.com
-steamserver.net
```

`[+Name]` is an enabled group, `[-Name]` a disabled one, and a leading `-` disables a host.
Subdomains are included. Restart DpiTray after editing the file by hand.

## Good to know

- Browsers with Secure DNS (DNS over HTTPS) do not show up under "Connecting now".
- Antivirus software may flag WinDivert, the packet capture driver GoodbyeDPI uses.
- "Start with Windows" creates a scheduled task that runs DpiTray as administrator. Anyone
  able to write to its folder could replace the program, so keep the folder protected if you use it.
- Check that using a DPI circumvention tool is legal where you are and allowed on your network.

## Third-party software

Not included in this repository. The build downloads them from the official release, and the
release packages include them unmodified:

| Component | License |
|---|---|
| [GoodbyeDPI](https://github.com/ValdikSS/GoodbyeDPI) by ValdikSS | Apache-2.0 |
| [WinDivert](https://github.com/basil00/WinDivert) by basil00 | LGPL-3.0 or GPL-2.0 |

Their license texts are in the `licenses` folder next to them.
