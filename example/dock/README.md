# Dock

A bar at the bottom of the screen that takes the place of the Windows taskbar. At the start, it contains the programs you have pinned to the taskbar, and after the divider, whatever is currently open.

- **clicking** opens a program, switches to it, or hides it
- **middle button** opens a new window
- **right button** closes windows or removes the icon
- **dragging** a program or folder onto the dock adds it

On the left is Start (if you have the **Start** plugin installed, that one opens), on the right volume with network and the clock with notifications.

## Windows taskbar

While the dock is running, the taskbar is hidden. When you turn the dock off or Frostpane ends, it comes back right away.

You can also bring it back alongside the dock: right-click Start and **Show the taskbar**. Program icons by the clock (such as Discord or antivirus) are only on the taskbar, the dock can't show them. Taskbars on other monitors remain.

## Customization

Icon size and magnification under the mouse are at the top of the `src/main.lua` file. Colors, glass, and rounding come from the theme.

Other windows leave room for the dock, so they don't cover it. During a full-screen game, the dock hides.
