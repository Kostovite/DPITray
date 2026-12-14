# DpiTray

A small Windows tray front end for [GoodbyeDPI](https://github.com/ValdikSS/GoodbyeDPI).
Keep your hostnames in groups and switch groups or single hosts on and off.

This is an unofficial project, not affiliated with or endorsed by the GoodbyeDPI author.

## Features

- Tray icon: middle-click turns GoodbyeDPI on or off, left-click opens the manager.
- Groups of hosts, editable from the tray menu or a WinUI 3 window.
- "Connecting now": hostnames your programs look up, one click to add them.
- GoodbyeDPI is downloaded from its official release if it is missing.

The tray is plain C (Win32, no C runtime, AVX2). The manager is C#/WinUI 3 compiled to
native code, and runs only while its window is open.

## Requirements

- Windows 11, x64, CPU with AVX2
- Administrator rights
- [Windows App Runtime 1.8](https://learn.microsoft.com/windows/apps/windows-app-sdk/downloads) for the manager window
- To build: Visual Studio Build Tools with the C++ workload, and the .NET 9 SDK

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

Not included in this repository; downloaded to your computer from the official release:

| Component | License |
|---|---|
| [GoodbyeDPI](https://github.com/ValdikSS/GoodbyeDPI) by ValdikSS | Apache-2.0 |
| [WinDivert](https://github.com/basil00/WinDivert) by basil00 | LGPL-3.0 or GPL-2.0 |

Their license texts are in the downloaded `licenses` folder.
