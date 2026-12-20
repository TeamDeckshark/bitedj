# Bite DJ themes

A theme sets the skin's main colour and, optionally, the logo shown while Bite DJ
starts. Pick one in **Settings → System → Theme**, or tap the colour strip beside
the theme chips to use any colour: the other theme colours are worked out from it.

## Make your own

1. On a USB stick, make a folder `BiteDJ/themes/<your-theme>/`.
2. In it, put a `theme.ini`:

   ```ini
   [Theme]
   name=Sunset

   [Colors]
   accent="#e0533d"
   ```

3. Optionally add `logo.png` next to it. It is shown on the start-up screen,
   scaled to fit 522 × 292.
4. Plug the stick into the unit and tap **Settings → System → Import**. The theme is
   copied to the unit, so the stick can be removed afterwards.

Only `name` and `accent` are required. Every other colour is derived from the
accent; a theme can pin any of them exactly:

| Key | Used for |
| --- | --- |
| `accent` | Selected tabs, buttons, chips, the library selection, the FX mix meter |
| `accent_pressed` | Pressed state of accent buttons |
| `accent_text` | Accent-coloured text: keys, BPM, cue/loop/jump chips |
| `accent_deep` | Dark accent fills: the controller deck's header, the mix meter track |
| `panel_tint` | Library sidebar and the related-search row |
| `field` | Library search field |

Colours are `"#rrggbb"`, in quotes. Re-importing a theme with the same folder name
replaces the copy on the unit.

The shipped themes are the folders next to this file.
