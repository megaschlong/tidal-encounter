# KDE Store text

Paste the description into the product's description field and the changelog into the update's changelog. The store shows plain text, so this avoids Markdown markup.

## Description

A real-time 3D gravity simulation of eighteen galaxies, running live as your wallpaper. A wobbling central pair trade stars across tidal bridges while sixteen satellites (a barred Milky Way, a Whirlpool, a Sombrero, Fornax A and more) plunge around them on orbits that come out of the physics, not a script. An orbiting camera circles the scene slowly, and every star is a single pixel.

Features:
- Live Newtonian physics on about 63,000 particles: tidal tails, captured stars, a shell galaxy that keeps swallowing dwarfs
- One picture spanned across several screens, or one view per screen
- Optional pulse to sound: the galaxies answer whatever the computer is playing (never the microphone)
- Optional glowing gas around the top corners of windows
- Star look settings: soft glowing stars, glowing gas, number of stars, share of bright stars
- Simulation speed, brightness, camera orbit and frame rate settings
- Pauses while a maximized or fullscreen window covers the screen, or while a 3D game runs (optional)

Requirements:
- KDE Plasma 6 with Qt 6.6 or later (KDE neon, Kubuntu 25.04, Fedora 40, Debian 13, Arch, openSUSE Tumbleweed or newer)
- x86-64 only: the download contains a compiled plugin, so ARM machines are not supported
- PipeWire (its library must be installed even if pulse to sound is off)

Installing: Configure Desktop and Wallpaper > Get New Plugins... > search "Tidal Encounter", or
kpackagetool6 --type Plasma/Wallpaper --install tidal-encounter-<version>.zip

After an update, log out and back in (or run "systemctl --user restart plasma-plasmashell.service"). Plasma keeps running the old plugin until then.

The simulation runs on the CPU while it is shown. On a laptop, lower the frame rate or turn on the pause options.

Source code, build instructions and licences (MIT, with two Apache-2.0 files): https://github.com/megaschlong/tidal-encounter

## Changelog 5.11.1

- Removed the grid pattern in the background sky at high star counts.
- Raising the star target now puts more stars in galaxy discs and tidal streams. Existing sky stars stay in place as the target increases.

Log out and back in (or restart plasmashell) after updating.

## Changelog 5.11.0

- Drag the Number of stars slider or type a target up to 12,500,000, ten times the default. Existing settings carry over.
- The target is based on the opening 4K view. The visible count changes as the camera moves. Higher settings need more GPU power.
- Fixed a rounding error that could skip stars at some settings.

Log out and back in (or restart plasmashell) after updating.

## Changelog 5.10.1

- Installing notes in the README and store description
- The Confluence option is hidden unless the Confluence theme is installed
Log out and back in (or restart plasmashell) after updating.

## Changelog 5.10.0

- New "Stars" settings: soft glowing stars, glowing gas, number of stars and bright stars. The defaults keep the 5.9 look; soft glowing stars 100% with glowing gas 200% brings back the softer look from before 5.6.
- Star settings are shared across all screens.
Log out and back in (or restart plasmashell) after updating.
