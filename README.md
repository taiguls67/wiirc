<div align="center">

# wiirc

### Native IRC client for Nintendo Wii

[![Release](https://img.shields.io/github/v/release/taiguls67/wiirc?include_prereleases&style=for-the-badge&label=RELEASE)](https://github.com/taiguls67/wiirc/releases/tag/v1.1)
[![Language](https://img.shields.io/badge/C-00599C?style=for-the-badge&logo=c&logoColor=white)](https://github.com/taiguls67/wiirc)
[![Platform](https://img.shields.io/badge/NINTENDO%20WII-8B8B8B?style=for-the-badge)](https://github.com/taiguls67/wiirc)

Lightweight IRC for Nintendo Wii homebrew.<br>
USB keyboard or Wii Remote, multiple channels, and simple server profiles.

</div>

## Download

[**Download wiirc 1.1 beta**](https://github.com/taiguls67/wiirc/releases/tag/v1.1)

Use the `wiirc-1.1-beta.zip` release package for the Homebrew Channel.

The release archive contains:

```text
apps/wiirc/
├── boot.dol
├── icon.png
├── meta.xml
└── wiirc.cfg
```

Copy the `apps/wiirc` folder to `SD:/apps/` and launch it from the Homebrew Channel.

## Features

- USB keyboard and Wii Remote controls
- On-screen keyboard from the HOME menu
- Multiple server profiles
- Custom server connection form
- Random or persistent nicknames
- Multiple joined channels
- IRC command history and Tab completion
- Automatic reconnection
- CTCP VERSION, PING and TIME responses
- Scrollable channel log

## Controls

| Action | Wii Remote | USB keyboard |
| --- | --- | --- |
| Navigate menus | D-pad | Arrow keys, W/S or J/K |
| Open/select | A or Enter | Enter |
| Back | B or Esc | Esc |
| Scroll chat | D-pad +/- | UP/DOWN or Page Up/Page Down |
| Switch channel | LEFT/RIGHT | `/channels` |
| Open HOME menu | HOME | - |
| Reconnect | A | - |

## IRC commands

| Command | Description |
| --- | --- |
| `/join #channel` | Join a channel |
| `/part [#channel]` | Leave a channel |
| `/msg nick text` | Send a private message |
| `/me action` | Send an action |
| `/nick newnick` | Change nickname |
| `/topic [text]` | View or set the topic |
| `/names [#channel]` | List channel users |
| `/whois nick` | Show user information |
| `/list [pattern]` | List server channels |
| `/invite nick [#channel]` | Invite a user |
| `/channels` | List joined channels |
| `/server host [port]` | Switch server |
| `/raw LINE` | Send a raw IRC line |
| `/menu` | Return to the main menu |
| `/quit [message]` | Disconnect and return to the menu |
| `/help` | Show command help |

## Configuration

Edit `wiirc.cfg` or place it in:

- `SD:/apps/wiirc/wiirc.cfg`
- `USB:/apps/wiirc/wiirc.cfg`
- `FAT:/apps/wiirc/wiirc.cfg`

Leave `nick=` empty to generate a random `WiiGuest####` nickname.
Set `nick=YourNick` to keep a nickname between launches.

```ini
nick=
user=wiirc
realname=wiirc on Nintendo Wii

[server]
name=Libera.Chat
host=irc.libera.chat
port=6667
channel=#wii
```

## Build

Requirements:

- devkitPro
- `wii-dev`
- `libwiikeyboard`

```bash
sudo dkp-pacman -S wii-dev libwiikeyboard
export DEVKITPRO=/opt/devkitpro
export DEVKITPPC=$DEVKITPRO/devkitPPC
make
```

The build creates `boot.dol`, `boot.elf` and files under `build/`.

## Current limits

- Plain-text TCP only; TLS/SSL is not supported
- SASL is not supported
- IRC formatting and user lists are intentionally limited
- Not tested on real Wii hardware
