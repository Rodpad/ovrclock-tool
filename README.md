# **ovrclock-tool**

<img src="screenshot.jpg" alt="Screenshot" width="700">

Per-game CPU, GPU and memory clocks for Switch 2 under kaiHEN.

- `plugin/` – `ovrclock.nso`. Holds the clocks for each game’s profile through `clkrst`.
- `app/` – `ovrclock.nro`. Companion homebrew that shows current clocks and lets you edit profiles.
- `common/ovrclock_ipc.h` – IPC protocol between the two.

The app shows live clocks and temperatures, and each game's handheld and docked clocks. Everything works with
the directions and A (+ exits), or by touch. Changes save by themselves. There is no temperature limit, so
watch the chip reading: it turns amber at 70 °C and red at 80 °C.

"Global", when turned on, sets the clocks for everything, even with no game open, and the other
profiles wait until it is off again.

A game without clocks of its own is left alone. "Homebrew/other" is for homebrew, which runs in the
place of the game it was opened with: opening the app once through that game tells the plugin which
one it is. From then on that game uses the Homebrew/other clocks too, unless it has its own.

While a title runs or Global is on, the plugin adds a line to `sdmc:/ovrclock/temps.csv` every 10 seconds: chip and
board temperature, the clocks, handheld or docked, and the title's ID.

`app/tools/preview.sh` draws the app's screens to PNG files on a PC.

### Build

```sh
make -C plugin KAIHEN=/path/to/kaihen   # a built kaiHEN tree, so reloads stop the plugin cleanly
make -C app
```

(Requires ounce-devkit with `DEVKITPRO` set.)

### Install

1. Copy `plugin/ovrclock.nso` → `sdmc:/kaihen/plugins/`
2. Copy `app/ovrclock.nro` → `sdmc:/switch/`
3. Restart your Switch 2 (or have kaiHEN 1.0 and use KaiHEN Updater to reload plugins)
