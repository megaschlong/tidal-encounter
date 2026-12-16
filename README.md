# Tidal Encounter

A real-time 3D gravitational physics simulation of a group of sixteen galaxies, running natively as a KDE Plasma 6 live wallpaper (`org.saxon.galaxy`). No bitmaps and no scripted star transfer paths: every galaxy orbit, 3D gyroscopic wobble, tidal bridge, and red ejecta trajectory emerges live from Newtonian and Miyamoto-Nagai 3D gravity.

![The scene spanned across three 4K screens](docs/span.jpg)

![The fourteen satellite galaxies](docs/galaxies.jpg)


## Physics engine

- **Two mutually gravitating 3D galaxies**: Integrated live with symplectic Velocity-Verlet in an eccentric inclined 3D binary orbit (Golden primary mass 2.0, Grey companion mass 1.0).
- **Real 3D tidal precession & Euler wobble**: Each oblate galaxy experiences the gravitational quadrupole torque $\boldsymbol{\tau} \propto \frac{G M_{\text{other}}}{r^5} (\hat{\mathbf{n}}\cdot\mathbf{r})(\hat{\mathbf{n}}\times\mathbf{r})$ plus Euler torque-free precession of its symmetry axis $\hat{\mathbf{n}}$ around its spin angular momentum $\mathbf{L}$, causing lively, continuous 3D wobbling and rocking—especially amplified during close passages.
- **31,400+ simulated 3D particles**:
  - **Golden primary**: 12,800 golden/amber stars, 2,600 depth-sorted volumetric gas and absorbing dark dust clouds, and a short polar jet of 950 particles that fades out by about the disc's edge.
  - **Grey companion**: 7,600 silver-blue stars, 1,800 depth-sorted volumetric gas and dark dust clouds, plus 3,500 fiery red ejecta stars and 1,400 red plasma wisps continuously launched along its live wobbling 3D polar axis.
- **Emergent tidal stripping & capture**: Every particle moves in the combined live 3D Plummer bulge + Miyamoto-Nagai oblate disc potentials of both galaxies. Outer stars from both the grey and golden galaxies are naturally stripped into sweeping tidal bridges and tails. Red ejecta curves visibly toward the golden galaxy as it rushes away and dims with distance; slower and favorably aimed red stars are captured into real 3D orbits around the golden galaxy when the wobbling orientation swings a lobe toward it.
- **Fourteen satellite galaxies** (`sim/Satellites.cpp`, about 22,000 more particles): lighter galaxies on eccentric orbits around the central pair, reaching 1.4 to 2.5 scene units out and plunging to within 0.2 to 0.8 of the centre of mass every 2 to 7 minutes. They move fast through the middle and linger at the far end, as Kepler orbits do.
  - *Restricted physics*: each satellite, and every star in it, feels the combined mass of the central pair as a softened point mass at the barycentre, plus the satellite's own bulge and disc. Satellites do not pull on each other or on the central pair. This keeps their orbits regular (slowly precessing ellipses) while the central tide still stretches and strips them on each plunge; stars are reborn in their galaxy as they age, so a mauled galaxy regrows within about a minute.
  - *Shallow cores*: their potentials are nearly harmonic, so they turn almost like solid bodies and bars, arms and rings made of orbiting stars hold their shape. Arm and bar stars live only until they have drifted about 0.7 rad off the rotating pattern, then are reborn on it.
  - *The cast*: a barred four-armed Milky Way (yellow bar and bulge, blue arms, pink star-forming regions, dust lanes), a two-armed Whirlpool, a Sombrero, a golden giant elliptical, a blue ring galaxy, a magenta starburst with polar outflows, a cyan Magellanic irregular, a red spiral, a green pea, a lavender five-armed spiral, an edge-on Needle, a polar-ring galaxy, a rose dwarf elliptical and a turquoise barred ring spiral.
  - *Orbits* were picked by a numerical search for sets that keep a galaxy in view on each of three side-by-side screens as the camera circles (both side screens populated roughly 90% of the time in an 8-hour run of the model).
- **Orbiting camera**: The observer circles the binary's centre of mass on an inclined circular orbit (2.75 scene units out, tilted about 16°) and always looks straight at it. One lap takes 20 minutes by default; the "Camera orbit" setting changes that, and 0 holds the camera still.
- **Sky at infinity**: The background stars and far galaxies are a function of world-space view direction (`shaders/sky.frag`), so they pan as the camera's line of sight swings round and new far galaxies drift into view.
- **Simulation speed**: One setting scales everything that moves (gravity, camera orbit, dust pulse, star shimmer) from stopped (0%) to 400%. The slider is quadratic, so 100% sits in the middle. At 0% the wallpaper stops ticking altogether.
- **Pulse to sound**: The galaxies answer whatever the computer is playing (`sim/AudioPulse.cpp`). Each galaxy listens to its own range of frequencies and shows it like a spectrum analyser laid out along its radius: the low end of the range at the nucleus, the high end at the tips of the arms. While a frequency sounds, the stars at that radius rise out of the disc plane by up to 3.5% of the disc radius (frequencies quieter than the galaxy's average dip the other way, so the disc ripples about its plane rather than shifting), drift outward by up to 2% and brighten by up to 22%; the nucleus glow follows the galaxy's average level. Overall loudness also runs the simulation up to 25% faster, though not the camera. Levels are measured against each range's own recent peak, so the wave is the same size at any volume, and in silence the picture is exactly what it was without the feature. None of it touches the physics: only where and how brightly stars are drawn. "Pulse to sound" in the settings scales it from off to 200%; at off, nothing listens.
  - *Ranges*: the golden primary has the range of a singing voice (150 Hz to 5 kHz: the notes and the overtones that carry a voice over a band) and the white companion that of speech (90 Hz to 3.5 kHz). The fourteen satellites share out 26 Hz to 16 kHz, each about two octaves wide, the larger galaxies lower.
  - *Singing or speech*: those two ranges overlap almost entirely, so the main pair are also weighted by whether the sound is more like music or speech. Speech keeps stopping (its level drops below half its own average about a third of the time) and has next to nothing below 90 Hz; sound that is sustained, or has deep bass, counts as music. The golden galaxy responds fully to music and at a quarter strength to speech, the companion the other way round. The verdict takes a few seconds to form, and it tells music from speech, not a voice from the instruments around it: anything in the singing range moves the golden galaxy while music plays.
  - *Capture*: a passive PipeWire stream on the default output's monitor (`sim/AudioCapture.cpp`), which never keeps the sound card awake and pauses while no screen is drawing. It carries Plasma's own volume-meter application id so the tray does not report the wallpaper as using the microphone; `GALAXY_SHOW_CAPTURE_STREAM=1` shows it. `GALAXY_AUDIO_TARGET=<sink name>` listens to a different sink.
- **Window nebulae** (off by default): The wallpaper draws glowing gas around the top corners of the windows in front of it, where their button groups sit (`sim/WindowNebula.cpp`, `shaders/nebula.frag`). It is made for the Strömgren window decoration, whose see-through title bar then seems to sit in a cloud that belongs to the galaxies, but works with any decoration. Each window gets a plume around its left group (the first 78 px of the title bar: menu and on-all-desktops) and its right group (the last 150 px: help, minimize, maximize, close), matching Strömgren's 36 px bar and 36 px button pitch. It uses the decoration's own light model, so it picks up where the decoration's gas fades out at the top edge of the bar: light falls off around each button as 1 / (1 + (d / 15 px)²)^1.25 with Strömgren's button weights, plus a wider halo and a soft lobe round each free corner. The light only sets how dense the gas may be: where it is dense the domain-warped noise is all filled in, where it thins only the peaks of the noise survive, so the plume breaks up into wisps and grains and dies away on its own, rising up to about 60 px above the top edge and running a little way out from and down the free sides. It is coloured as the decoration's gas: blue-white and cerulean-teal beside the clusters, violet and rose further out, then the maroon of the wallpaper's own dust, with amber around the close button. Every limit is bent by the noise and reaches exactly zero with no slope, so the gas has no visible edge.
  - *Active and inactive*: the active window's gas is lit; other windows show only faint, unlit smoky-maroon dust that reaches about half as far.
  - *Neighbours*: the wallpaper knows where every window is, so a side that faces another window within 12 px gets no spill, and one a little further off gets less, leaving a lane of plain wallpaper between tiled windows. Minimized, maximized and fullscreen windows are skipped, as are windows whose button groups are hidden behind another window; windows on a neighbouring screen count where their gas crosses onto this one. At most 16 windows are drawn, the frontmost and always the active one.
  - *Motion*: the gas drifts slowly on the simulation's own clock, so it stops when the scene does, and brightens by up to 18% and reaches up to 6% further with the sound (none at all in silence).
  - *Cost*: a few small quads per window, never the whole screen, and none without windows. The noise is baked once into a small tileable texture, so a pixel of gas costs ten texture reads. Window positions come from Plasma's task manager model (`package/contents/ui/WindowWatcher.qml`), which is only loaded while the setting is on. "Window nebulae" and "Nebula strength" in the settings switch it on and set its brightness.
- **Spanning**: "Span one picture across all screens" frames the scene on the bounding box of every screen and gives each screen its own window onto it, so the sky and the encounter continue across monitors instead of repeating.
- **Multi-monitor sync**: All Plasma desktop screens share a single synchronized `SimEngine` instance in `libgalaxysimplugin.so` and one frame clock: physics steps once per frame and the camera projection is computed once and reused by every screen. Speed, camera orbit, spanning and the sound reaction are shared too: changing them on any screen applies them to every screen and writes them into each screen's config.

## Build and install

Build with Qt 6 (`Quick`, `Qml`, `ShaderTools`), PipeWire (`libpipewire-0.3`), CMake, Ninja, and a C++17 compiler. The build copies `libgalaxysimplugin.so` and its `qmldir` into the package itself (`package/contents/ui/sim/`, not tracked by git), where `Galaxy.qml` imports it by relative path, so the installed package is complete on its own. Plasma keeps the plugin it loaded until it restarts: after installing a new build, run `systemctl --user restart plasma-plasmashell.service`.

```bash
cmake -S . -B build -G Ninja
cmake --build build
kpackagetool6 --type Plasma/Wallpaper --upgrade package
./build/galaxy-preview --qml "$PWD/package/contents/ui/Galaxy.qml"
```

Preview options include `--time SECONDS`, `--camera-orbit MINUTES`, `--speed FACTOR`, `--canvas X,Y,W,H` (spanning tests), `--audio STRENGTH`, `--audio-test PACE` (fixed-time renders answer a made-up moving spectrum; 120 is a normal pace), `--audio-log` (print what is being heard once a second), `--focus N` with `--focus-zoom F` (portrait of galaxy N alone; set `GALAXY_DEBUG=1` to print each satellite's orbit and rotation periods), `--windows "x,y,w,h,active;..."` (made-up windows for the window nebulae, frame geometry in window pixels, 1 for the active one) with `--nebula STRENGTH`, `--bench COUNT` (render that many frames synchronously and print the median time per frame), `--frame-log` (frames drawn and, where Qt's private headers are installed, GPU time per frame, once a second), `--grab FILE`, and `--record DIRECTORY` (with `--record-step SECONDS` and `--record-frames COUNT`). Licenses are listed in LICENSE: the project is MIT, except `package/contents/ui/CoverDetector.qml` and `sim/AudioCapture.*` (Apache-2.0, from the Afterglow wallpaper).

## Publishing to the KDE Store

"Get New Plugins…" in the wallpaper settings lists the KDE Store category for Plasma 6 wallpaper plugins and installs each download with KPackage, which copies only the package. That is why the plugin travels inside it. A build made on your own machine is tied to its Qt and glibc, so build the release package with

```bash
tools/release.sh
```

It compiles the plugin in a Docker container against Ubuntu 24.04 (glibc 2.39, the base of KDE neon) and Qt 6.6, the oldest Qt that Plasma 6 runs on, regenerates the shaders with that Qt's `qsb` so older Qt versions can read them, and writes `artifacts/tidal-encounter-<version>.zip` with `metadata.json`, `LICENSE` and `contents/` at its root. It ends by listing what the plugin needs from the system. The result loads on any x86-64 Plasma 6 desktop with Qt 6.6 or later and PipeWire. To publish, add a product on store.kde.org in the Plasma 6 wallpaper plugins category and upload the zip. For an update, raise `Version` in `package/metadata.json`, rebuild, and upload the new zip to the same product. KPackage skips an install whose version is not newer than the one already there, so every upload needs a new version. Plasma keeps running the plugin it loaded until the user logs out or restarts plasmashell, so say so in the changelog, and keep new QML working with the previous plugin where you can. The store description should mention that the wallpaper is for x86-64 only and needs PipeWire, and give the source repository's address.

To apply it to every desktop: `qdbus6 org.kde.plasmashell /PlasmaShell org.kde.PlasmaShell.evaluateScript "$(cat tools/activate.js)"`. The orbit search (`tools/orbit_search.py`, `tools/orbit_coverage.py`) needs Python 3 and NumPy.

## Credits

Mostly made with Gemini 4 Neon, with a little help from Opus-5.5 and 6.2-Sol.

### Confluence integration (5.4)

The wallpaper settings expose **Connect the taskbar and window nebulae**. The
Confluence profile sets this on the existing Tidal Encounter desktops and
enables the window nebulae. The routed column and the seam threads use the
Confluence QML module when present. They run above Tidal Encounter and behind
the windows. The wallpaper package defaults to its standalone appearance.
Use Confluence's System Settings module to vary the column and the seam
threads independently.
