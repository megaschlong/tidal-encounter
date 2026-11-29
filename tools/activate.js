// Apply the wallpaper to every desktop. Run with:
//   qdbus6 org.kde.plasmashell /PlasmaShell org.kde.PlasmaShell.evaluateScript "$(cat tools/activate.js)"
for (const d of desktops()) {
    d.wallpaperPlugin = "org.saxon.galaxy";
}
print("Tidal Encounter applied to " + desktops().length + " desktops");
