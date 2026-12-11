NapWall (NAPLEON WALL)

Description:
Firewall for Windows built on the Windows Filtering Platform (WFP). By default NapWall blocks every program;
a program reaches the network only after you allow it. Administrator rights are required.

System requirements:
- Windows 10 or 11, 64-bit
- An SSE2-capable CPU

Note:
NapWall is not a UI over Windows Firewall and does not touch it. It works over the Windows Filtering Platform,
a separate system technology. You can keep Windows Firewall on; the two work independently.

Install:
Run NapWall-Setup.exe. If NapWall is already installed, the setup offers Repair and Uninstall.

Uninstall:
Uninstalling NapWall leaves the installed filters active in the system.
To remove them, open NapWall and turn filtering off first, then uninstall.

Command line:
-install - enable filtering.
-install -temp - enable filtering until next reboot.
-install -silent - enable filtering without prompt.
-uninstall - remove all installed filters.

Profile folder: %APPDATA%\NAPLEON\NapWall
Portable mode: create "NapWall.ini" in the application folder.

Website: https://github.com/NapoleonTeam/NapWall

(c) 2026 NAPLEON. Includes code (c) 2016-2024 Henry++. GPL-3.0.
