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
- **Spanning**: "Span one picture across all screens" frames the scene on the bounding box of every screen and gives each screen its own window onto it, so the sky and the encounter continue across monitors instead of repeating.
- **Multi-monitor sync**: All Plasma desktop screens share a single synchronized `SimEngine` instance in `libgalaxysimplugin.so` and one frame clock: physics steps once per frame and the camera projection is computed once and reused by every screen. Speed, camera orbit and spanning are shared too: changing them on any screen applies them to every screen and writes them into each screen's config.

## Build and install

Build with Qt 6 (`Quick`, `Qml`, `ShaderTools`), CMake, Ninja, and a C++17 compiler. The build automatically installs `libgalaxysimplugin.so` and `qmldir` into `~/.local/lib64/qml/org/saxon/galaxy` (on Plasma's `QML_IMPORT_PATH`).

```bash
cmake -S . -B build -G Ninja
cmake --build build
kpackagetool6 --type Plasma/Wallpaper --upgrade package
./build/galaxy-preview --qml "$PWD/package/contents/ui/Galaxy.qml"
```

Preview options include `--time SECONDS`, `--camera-orbit MINUTES`, `--speed FACTOR`, `--canvas X,Y,W,H` (spanning tests), `--focus N` with `--focus-zoom F` (portrait of galaxy N alone; set `GALAXY_DEBUG=1` to print each satellite's orbit and rotation periods), `--grab FILE`, and `--record DIRECTORY` (with `--record-step SECONDS` and `--record-frames COUNT`). Licenses are listed in LICENSE: the project is MIT, except `package/contents/ui/CoverDetector.qml` (Apache-2.0, from the Afterglow wallpaper).

To apply it to every desktop: `qdbus6 org.kde.plasmashell /PlasmaShell org.kde.PlasmaShell.evaluateScript "$(cat tools/activate.js)"`. The orbit search (`tools/orbit_search.py`, `tools/orbit_coverage.py`) needs Python 3 and NumPy.
