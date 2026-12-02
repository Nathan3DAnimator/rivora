"""The field's pattern measure (N19b): on a crop of the field in a screenshot, the high-frequency energy (luminance minus
its 3x3 blur, mean |.|) and the FFT's sharpest regular peak against the median of the high frequencies (a dither or a grid
of dots: a strong peak, or more energy). Usage: pattern_measure.py img.png [x0 y0 x1 y1] ..."""
import sys
import numpy as np
from PIL import Image


def measure(path, box):
    im = np.asarray(Image.open(path).convert('RGB'), dtype=np.float64) / 255.0
    x0, y0, x1, y1 = box
    c = im[y0:y1, x0:x1]
    lum = 0.2126 * c[..., 0] + 0.7152 * c[..., 1] + 0.0722 * c[..., 2]
    pad = np.pad(lum, 1, mode='edge')
    blur = sum(pad[1 + dy:1 + dy + lum.shape[0], 1 + dx:1 + dx + lum.shape[1]] for dy in (-1, 0, 1) for dx in (-1, 0, 1)) / 9.0
    hf = float(np.mean(np.abs(lum - blur)))
    g = lum - lum.mean()
    win = np.outer(np.hanning(g.shape[0]), np.hanning(g.shape[1]))
    F = np.abs(np.fft.fftshift(np.fft.fft2(g * win)))
    h, w = F.shape
    yy, xx = np.mgrid[0:h, 0:w]
    r = np.hypot((yy - h / 2) / (h / 2), (xx - w / 2) / (w / 2))
    band = (r > 0.25) & (r < 0.98)  # (the high frequencies: a pattern of a few pixels)
    vals = F[band]
    peak = float(vals.max() / np.median(vals))
    return hf, peak


if __name__ == '__main__':
    path = sys.argv[1]
    box = tuple(int(v) for v in sys.argv[2:6]) if len(sys.argv) >= 6 else (200, 700, 1800, 1300)
    hf, peak = measure(path, box)
    print(f"{path}: high-frequency energy {hf:.5f}, FFT peak {peak:.1f}x the median")
