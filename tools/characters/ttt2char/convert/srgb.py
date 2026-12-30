"""sRGB <-> linear colour (numpy arrays, 0..1), and a colour's hue turned."""
import numpy as np


def srgb_to_linear(x):
    return np.where(x <= 0.04045, x / 12.92, ((x + 0.055) / 1.055) ** 2.4)


def linear_to_srgb(x):
    x = np.clip(x, 0, 1)
    return np.where(x <= 0.0031308, x * 12.92, 1.055 * np.power(x, 1 / 2.4) - 0.055)


def hue_turn(rgb, angle):
    """Colours (..., 3) turned by `angle` (radians, (...) or one) about the grey axis, as both games' shaders do."""
    grey = rgb.mean(-1, keepdims=True)
    d = rgb - grey
    turned = np.stack([d[..., 2] - d[..., 1], d[..., 0] - d[..., 2], d[..., 1] - d[..., 0]], -1) / np.sqrt(3.0)
    return grey + d * np.cos(angle)[..., None] + turned * np.sin(angle)[..., None]
