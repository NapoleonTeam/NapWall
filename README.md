<h1 align="center">NapWall</h1>

<p align="center">
	<i>A Windows network firewall with a modern command center.</i>
</p>

<p align="center">
	<img src="https://img.shields.io/badge/version-1.0.0-crimson?style=flat-square" />
	<img src="https://img.shields.io/badge/platform-Windows%2010%20%7C%2011%20x64-blue?style=flat-square" />
	<img src="https://img.shields.io/badge/license-GPL--3.0-green?style=flat-square" />
	<img src="https://img.shields.io/badge/by-NAPLEON-black?style=flat-square" />
</p>

-------

<p align="center">
	<img src="/images/napwall.png" />
</p>

### Description:
NapWall is a Windows firewall that controls which programs may reach the network. It is built on the
[Windows Filtering Platform (WFP)](https://docs.microsoft.com/en-us/windows/win32/fwp/windows-filtering-platform-start-page),
the same low-level system Windows itself filters traffic with, so its rules keep working even when NapWall is closed.

By default NapWall blocks **every** program. A program reaches the network only after you allow it, from the
alert that pops up or from the Applications page. Administrator rights are required.

NapWall is a fork of [simplewall](https://github.com/henrypp/simplewall) by Henry++, rebuilt around a new
"command center" interface and extended with its own protection features.

### Features:
- **Command center UI** — a single dark interface for everything, no classic dialogs
- **In-app rule editor** — create and edit rules (addresses, ports, direction, allow/block, per-program) without leaving the UI
- **Shields** — Panic Lockdown (block all traffic at once), DNS Guard, lateral-movement and telemetry protection, watchdog
- **Applications** — see every program, allow or block it, open its folder
- **Live Traffic & Connections** — watch active connections and close them
- **Blocklist** — block Windows telemetry / spy hosts
- **Password lock** — require a password before weakening protection
- **Signed installer** — with Repair and Uninstall, published under the NAPLEON certificate

### Note:
NapWall is **not** a UI over Windows Firewall and does not touch it. It works over the Windows Filtering
Platform, a separate system technology. You can keep Windows Firewall on; the two work independently.

### System requirements:
- Windows 10 or 11, 64-bit
- An SSE2-capable CPU
- Administrator rights

### Install:
Run `NapWall-Setup.exe`. If NapWall is already installed, the setup offers **Repair** (reinstall the current
version) and **Uninstall**.

### Uninstall:
Uninstalling NapWall leaves the installed filters active in the system. To remove them, open NapWall and turn
filtering off first, then uninstall.

### Rule syntax:
A rule's remote or local address field accepts, separated by `;`:

- IP addresses — `192.168.0.1; [fc00::]`
- IP addresses with port — `192.168.0.1:80; [fc00::]:443`
- IP ranges — `192.168.0.1-192.168.0.255`
- IP ranges with port — `192.168.0.1-192.168.0.255:443`
- CIDR blocks — `192.168.0.0/24; fe80::/10`
- Ports — `80; 443`
- Port ranges — `49152-65534`

Leave the field empty to match any address.

### FAQ:

**Q: Are connections still blocked when NapWall is not running?**
A: Yes. The filters stay installed and keep working after NapWall is closed.

**Q: What is blocked by default?**
A: Everything. You allow programs one by one; you do not need rules to block something.

**Q: Is it safe to run alongside Windows Firewall?**
A: Yes. They work independently; you do not need to turn Windows Firewall off.

### Credits:
NapWall is based on **simplewall** © 2016-2024 Henry++, used under the GNU General Public License v3.
Original project: [github.com/henrypp/simplewall](https://github.com/henrypp/simplewall).

NapWall is free software: you can redistribute it and/or modify it under the terms of the
[GNU General Public License v3](https://www.gnu.org/licenses/gpl-3.0.html).

-------

(c) 2026 NAPLEON. GPL-3.0.
