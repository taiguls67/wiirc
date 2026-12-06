# WiiRC - native IRC client for the Nintendo Wii

## Build
You need devkitPro with `wii-dev` (devkitPPC + libogc) and `libwiikeyboard`:

    sudo dkp-pacman -S wii-dev
    export DEVKITPRO=/opt/devkitpro
    export DEVKITPPC=$DEVKITPRO/devkitPPC
    make

If `libwiikeyboard` is missing, try `dkp-pacman -S libwiikeyboard`
(or search with `dkp-pacman -Ss keyboard`).

## Install
Copy to `SD:/apps/wiirc/`:
- `boot.dol`
- `meta.xml`
- `wiirc.cfg` (edit your servers; an empty `nick=` gives you a random nickname each launch)

Then launch it from the Homebrew Channel.

## Home menu
- Lists the servers from `wiirc.cfg` (built-in presets are used if the file is missing)
- The app starts with a random `WiiGuest####` nickname. **Choose nickname...** lets you change it for this run; set `nick=YourNick` in `wiirc.cfg` to keep a fixed nickname between launches.
- In the nickname form, press **HOME** and choose **On-screen keyboard** to type using the Wii Remote.
- **Custom server...** lets you type host, port, nickname and channel
- **Help** shows the command list
- **Wii Remote**: UP/DOWN to select, A to open, HOME to quit
- **USB keyboard**: arrows or W/S/J/K to select, Enter to open, number keys to select, Esc to quit

## In a chat
- **USB keyboard**: type and press Enter. Text without `/` goes to the current channel.
- **USB keyboard controls**: UP/DOWN or Page Up/Page Down to scroll, Esc or Home to return to the menu.
- **Commands**: `/join`, `/part`, `/msg`, `/me`, `/nick`, `/server`, `/raw`, `/menu`, `/quit`, `/help`
- **Custom server form**: type in the selected field, use UP/DOWN or Tab/Shift+Tab to move, Enter to advance/connect, Esc to return.
- **Wii Remote**: UP/DOWN (or +/-) scroll, A reconnect, HOME back to the menu

## Limits
- Plain-text TCP only (no TLS/SSL).
- A single log window shows messages from every channel.
- Not yet tested on real Wii hardware.

## Community
Join the Wii homebrew Discord: https://dsc.gg/wiihomebrew
