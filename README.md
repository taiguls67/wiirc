# WiiRC - native IRC client for the Nintendo Wii

Version 1.1 adds stronger reconnection handling, channel switching, command
history, Tab completion for IRC commands, and additional IRC management commands.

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
- **USB keyboard**: use UP/DOWN for command history and Tab for command completion.
- **USB keyboard controls**: UP/DOWN or Page Up/Page Down to scroll, Esc or Home to return to the menu.
- **Commands**: `/join`, `/part`, `/msg`, `/me`, `/nick`, `/topic`, `/names`, `/whois`, `/list`, `/invite`, `/channels`, `/server`, `/raw`, `/menu`, `/quit`, `/help`
- **Custom server form**: type in the selected field, use UP/DOWN or Tab/Shift+Tab to move, Enter to advance/connect, Esc to return.
- **Wii Remote**: UP/DOWN (or +/-) scroll, LEFT/RIGHT switch joined channel, A reconnect, HOME opens the menu.

## IRC commands
- `/join #channel` joins a channel.
- `/part [#channel]` leaves a channel.
- `/msg nick text` sends a private message.
- `/me action` sends a channel action.
- `/nick newnick` changes nickname.
- `/topic [text]` shows or changes the current topic.
- `/names [#channel]` lists users.
- `/whois nick` shows IRC user information.
- `/list [pattern]` asks the server for a channel list.
- `/invite nick [#channel]` invites a user.
- `/channels` shows joined channels.
- `/server host [port]` switches server.
- `/raw LINE` sends a raw IRC line.
- `/menu` returns to the main menu.
- `/quit [message]` disconnects and returns to the main menu.

## Limits
- Plain-text TCP only (no TLS/SSL).
- SASL is not supported.
- IRC formatting and user lists are intentionally limited.
- Real Wii hardware testing is required before release.

## Community
Join the Wii homebrew Discord: https://dsc.gg/wiihomebrew
>>>>>>> 1bb2048 (Release WiiRC 1.1)
