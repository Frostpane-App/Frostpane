# How to make a theme

A theme is a single `.json` file. It changes the Frostpane window as well as plugins that use its colors.

1. In Frostpane, open **Settings** and choose **Create your own**. A copy of the active theme is saved and opened.
2. Edit it and save. The change takes effect within a second; you do not need to close the program.

Custom themes are in `%LOCALAPPDATA%\Frostpane\themes`. You can also just drop a file from someone else in there. The file name may contain lowercase letters without diacritics, digits, and hyphens.

```json
{
  "name": "My theme",
  "author": "Name",
  "base": "dark",
  "backdrop": "acrylic",
  "radius": 14,
  "font": "Segoe UI",
  "colors": {
    "accent": "#FF4D8D",
    "panel": "#1A1A1FA8"
  }
}
```

Everything is optional. Anything you leave out is filled in from `base`.

| Item | Values |
| --- | --- |
| `base` | `dark` or `light` |
| `backdrop` | `acrylic` (blurred glass), `mica` (a subtle tint from the wallpaper), `tabbed` (a stronger mica), `none` (a solid color) |
| `radius` | corner rounding from 0 to 32; 12 is typical |
| `font`, `mono` | the text and code fonts; they must be installed in Windows |
| `colors` | colors as `#RRGGBB` or `#RRGGBBAA` |

## Colors

| Name | Where it is used |
| --- | --- |
| `accent` | buttons, switches, links; `"system"` takes the color from Windows |
| `text`, `muted` | primary and secondary text |
| `background` | underneath everything when `backdrop` is `none` |
| `sidebar` | the tint of the glass |
| `panel` | the details sheet |
| `group`, `line` | frames and lines on the sheet |
| `hover`, `selected`, `control` | under the mouse, selected, a plain button |
| `code`, `comment` | code background and comments |
| `error` | errors |
| `widget`, `widget2`, `widgetBorder` | widget background, the other end of the gradient, the border |
| `track` | the empty part of indicators |

## Colors from the wallpaper

**Match the wallpaper** can be turned on in **Settings**. Frostpane then finds the main color of the picture on the desktop and recolors the active theme with it: `accent`, `track`, the text, and all backgrounds. A light theme stays light and a dark one dark; the glass, rounding, and font do not change either. When the wallpaper changes, the colors follow within a second. When there is no picture on the desktop, the theme keeps its colors.

If there is an error in the file, the Settings page reports it and the last working appearance stays in place.
