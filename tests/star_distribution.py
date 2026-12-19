# SPDX-License-Identifier: MIT
"""After building, run with Python, NumPy, Pillow and an OpenGL display."""
import os
from pathlib import Path
import subprocess
import tempfile

import numpy as np
from PIL import Image

root = Path(__file__).resolve().parents[1]


def render(directory, layer, count):
    # Render the background and galaxy points separately so a bright galaxy
    # cannot hide a grid in the sky or dominate the sky's pixel count.
    qml = directory / "Layer.qml"
    qml.write_text(f'''import QtQuick
import "{(root / 'package/contents/ui').as_uri()}"
Galaxy {{ Component.onCompleted: simulation.renderLayer = {layer} }}
''')
    image = directory / "frame.png"
    subprocess.run([
        root / "build/galaxy-preview", "--qml", qml, "--size", "3840x2160",
        "--time", "0", "--stars", str(count), "--after", "0", "--grab", image,
    ], check=True, env=dict(os.environ, GALAXY_PREVIEW_HIDDEN="1", QT_QUICK_BACKEND="rhi",
                           QT_QPA_PLATFORM="offscreen", QSG_RHI_BACKEND="opengl"))
    with Image.open(image) as frame:
        return np.asarray(frame.convert("L"))


def grid_peak(sky):
    # A periodic gap between cells gives strong narrow Fourier peaks. Use
    # local patches because the camera bends grid lines, and take the median
    # so a few distant galaxies in the background don't affect the result.
    peaks = []
    for y in range(0, sky.shape[0] - 511, 512):
        for x in range(0, sky.shape[1] - 511, 512):
            patch = sky[y:y+512, x:x+512] > 20
            power = abs(np.fft.rfft2(patch - patch.mean())) ** 2
            peaks.append(power.max() / max(power.mean(), 1e-6))
    return np.median(peaks)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        sky = render(path, 1, 1)
        dense_sky = render(path, 1, 10)
        assert np.all(dense_sky >= sky), "Increasing the target replaced existing sky stars"
        growth = np.count_nonzero(dense_sky > 20) / np.count_nonzero(sky > 20)
        assert 1.8 < growth < 2.2, growth
        # The old grid measured over 500 at the default and 5000 at maximum.
        for frame in (sky, dense_sky):
            peak = grid_peak(frame)
            assert peak < 60, peak
        stars = np.count_nonzero(render(path, 3, 1))
        dense_stars = np.count_nonzero(render(path, 3, 10))
        # Overlap means lit pixels grow more slowly than the number of stars.
        assert dense_stars > 2.9 * stars > 0, (stars, dense_stars)
