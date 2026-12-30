import argparse
import json
from pathlib import Path
import numpy as np
from PIL import Image


CAMERA_PROFILES = {
    "RASA": {
        "telescope": "RASA-8",
        "model_header": "ZWO ASI2600MM Pro",
        "native_width": 6248,
        "native_height": 4176,
        "pixel_size_um": 3.76,
        "focal_length_mm": 400.0,
        "scale_arcsec": 1.932,
        "bayer": None,
        "debayer_type": "NONE",
        "flip": "Horizon",
        "gain": 606,
        "brightness": 1,
        "sky_bg_default": 12.0,
        "read_noise": 2.5,
        "temperature": "-0.5 C",
        "usb_limit": 100,
        "usb_port": "3.0",
        "laser_gain_factor": 1.0,
        "default_beam_style": "cone",
        "default_num_stars": 40,
        "max_adu": 255,
    },
    "585MC": {
        "telescope": "SFEL-RX600",
        "model_header": "ZWO ASI585MC Pro",
        "native_width": 3840,
        "native_height": 2160,
        "pixel_size_um": 2.90,
        "focal_length_mm": 7890.0,
        "scale_arcsec": 0.0758,
        "bayer": "RGGB",
        "debayer_type": "RGGB",
        "flip": "None",
        "gain": 214,
        "brightness": 3,
        "sky_bg_default": 45.0,
        "read_noise": 2.5,
        "temperature": "0.0 C",
        "usb_limit": 80,
        "usb_port": "2.0",
        "laser_gain_factor": 0.25,
        "default_beam_style": "line",
        "default_num_stars": 1,
        "max_adu": 255,  # RAW8
    },
}


def parsear():
    """Define y lee los argumentos de la línea de comandos."""
    parser = argparse.ArgumentParser(
        description="PRUEBA: Genera series sintéticas PNG + .txt (ASICap) + verdad terreno."
    )
    parser.add_argument("--camera", type=str, required=True, choices=["RASA", "585MC"],
                        help="Cámara: RASA (ASI2600MM Pro, mono) o 585MC (ASI585MC Pro, RGGB)")
    parser.add_argument("--num-frames", type=int, default=10, help="Número de fotogramas de la serie")
    parser.add_argument("--width", type=int, default=None,
                        help="Ancho en px (por defecto: 6248 RASA, 3840 585MC; menor para muestras)")
    parser.add_argument("--height", type=int, default=None,
                        help="Alto en px (por defecto: 4176 RASA, 2160 585MC; menor para muestras)")
    parser.add_argument("--seeing", type=float, default=2.7,
                        help="Seeing atmosférico en arcsec (2.7'' -> ~1.4 px en RASA, ~36 px en 585MC)")
    parser.add_argument("--fwhm", type=float, default=None,
                        help="FWHM directo en px (sobrescribe el cálculo desde --seeing)")
    parser.add_argument("--sky-bg", type=float, default=None,
                        help="Nivel de fondo del cielo en ADU (por defecto: 12 RASA, 45 585MC)")
    parser.add_argument("--no-field-stop", action="store_true",
                        help="Desactiva el diafragma de campo circular en la 585MC")
    parser.add_argument("--num-stars", type=int, default=None,
                        help="Número de estrellas en el campo (por defecto: 40 RASA, 1 585MC)")
    parser.add_argument("--star-trail-px", type=float, default=0.0,
                        help="Longitud del trazo estelar por exposición en px (0 = puntuales)")
    parser.add_argument("--star-peak-min", type=float, default=None,
                        help="Si se indica, el brillo de las estrellas sigue una ley de potencias (muchas débiles, "
                             "pocas brillantes) con este pico mínimo en ADU, medido sobre el trazo")
    parser.add_argument("--star-alpha", type=float, default=1.1,
                        help="Pendiente de la ley: N(pico > P) proporcional a P^-alpha")
    parser.add_argument("--star-trail-angle", type=float, default=None,
                        help="Ángulo del trazo estelar en grados (por defecto aleatorio según --seed)")
    parser.add_argument("--field-vel", type=float, nargs=2, metavar=("VX", "VY"), default=[0.0, 0.0],
                        help="Desplazamiento de TODAS las estrellas en px/fotograma (montura siguiendo al "
                             "satélite; 0 0 = estrellas fijas). --num-stars sigue siendo la densidad por fotograma")
    parser.add_argument("--satellite-snr", type=float, default=4.5,
                        help="SNR pico nominal del satélite respecto al ruido total de fondo (cielo + lectura; 0 = sin satélite)")
    parser.add_argument("--satellite-pos", type=float, nargs=2, metavar=("X", "Y"), default=None,
                        help="Posición inicial (X Y) del satélite en px (por defecto aleatoria según --seed)")
    parser.add_argument("--satellite-vel", type=float, nargs=2,
                        metavar=("VX", "VY"), default=[2.0, -1.0],
                        help="Velocidad del satélite en px/fotograma")
    parser.add_argument("--laser-leak-range", type=float, nargs=2, metavar=("MIN", "MAX"),
                        help="585MC: fracción del láser en R y en B respecto a G, sorteada por serie en este "
                             "rango (cada una por separado) con ±0.02 entre fotogramas; sin la opción, 0.05")
    parser.add_argument("--laser-beam", action="store_true", help="Incluir traza del haz láser")
    parser.add_argument("--beam-style", type=str, default="auto", choices=["auto", "cone", "line"],
                        help="Modelo del haz: auto (cono en RASA, línea en 585MC), cone o line")
    parser.add_argument("--laser-snr", type=float, default=45.0,
                        help="SNR pico de referencia del haz láser sobre el ruido total de fondo (en 585MC se escala por 0.25)")
    parser.add_argument("--beam-tip", type=float, nargs=2, metavar=("X", "Y"), default=None,
                        help="Coordenadas (X Y) de la punta del haz en px (por defecto aleatoria según --seed)")
    parser.add_argument("--beam-tip-offset", type=float, nargs=2, metavar=("DX", "DY"), default=None,
                        help="La punta del haz sigue al satélite en cada fotograma, a (DX, DY) px de él "
                             "(0 0 = en la punta). Tiene prioridad sobre --beam-tip")
    parser.add_argument("--beam-angle", type=float, default=None,
                        help="Ángulo del eje del haz desde la punta hacia la base en grados (+x=0, +y=90)")
    parser.add_argument("--beam-spread", type=float, default=0.24,
                        help="Apertura cónica d(sigma)/ds del haz en perspectiva (0.24 ~= FWHM 0.57*s)")
    parser.add_argument("--beam-jitter", type=float, default=1.5,
                        help="Fluctuación atmosférica de la punta entre fotogramas en px (0 = fijo)")
    parser.add_argument("--beam-prob", type=float, default=1.0,
                        help="Probabilidad [0..1] de que el haz esté visible en cada fotograma")
    parser.add_argument("--saturate", action="store_true",
                        help="Saturar una estrella brillante (también si el flujo se reparte en un trazo)")
    parser.add_argument("--seed", type=int, default=42, help="Semilla fija para reproducibilidad")
    parser.add_argument("--prefix", type=str, default="2026-10-28-1924_4-CapObj",
                        help="Prefijo ASICap de salida (<prefijo>_NNNN.PNG y <prefijo>_NNNN.PNG.txt)")
    parser.add_argument("--out-dir", type=Path, required=True, help="Directorio de salida")
    return parser.parse_args()


def render_gaussian_source(img, x0, y0, amplitude, sigma, trail_dx=0.0, trail_dy=0.0):
    """Suma una fuente gaussiana 2D (puntual o con trazo lineal) a la imagen."""
    h, w = img.shape
    steps = max(1, int(np.ceil(np.hypot(trail_dx, trail_dy) * 2)))
    radius = int(np.ceil(4.5 * sigma + 0.5 * np.hypot(trail_dx, trail_dy)))

    xmin = max(0, int(np.floor(x0 - radius)))
    xmax = min(w, int(np.ceil(x0 + radius)) + 1)
    ymin = max(0, int(np.floor(y0 - radius)))
    ymax = min(h, int(np.ceil(y0 + radius)) + 1)
    if xmin >= xmax or ymin >= ymax:
        return

    yy = np.arange(ymin, ymax, dtype=np.float32)[:, None]
    xx = np.arange(xmin, xmax, dtype=np.float32)[None, :]
    ts = np.linspace(-0.5, 0.5, steps) if steps > 1 else [0.0]
    inv_2sigma2 = np.float32(1.0 / (2.0 * sigma * sigma))
    amp_step = np.float32(amplitude / len(ts))

    patch = np.zeros((ymax - ymin, xmax - xmin), dtype=np.float32)
    for t in ts:
        xt = np.float32(x0 + t * trail_dx)
        yt = np.float32(y0 + t * trail_dy)
        patch += amp_step * np.exp(-((xx - xt) ** 2 + (yy - yt) ** 2) * inv_2sigma2)

    img[ymin:ymax, xmin:xmax] += patch


def ray_exit_distance(x0, y0, ux, uy, width, height):
    """Calcula la distancia desde (x0, y0) en dirección (ux, uy) hasta salir del frame."""
    candidates = []
    if ux > 1e-9:
        candidates.append((width - 1 - x0) / ux)
    elif ux < -1e-9:
        candidates.append(-x0 / ux)
    if uy > 1e-9:
        candidates.append((height - 1 - y0) / uy)
    elif uy < -1e-9:
        candidates.append(-y0 / uy)
    pos = [c for c in candidates if c > 0]
    return min(pos) if pos else 0.0


def clip_ray_to_field_stop(x0, y0, ux, uy, s_max, field_stop):
    """Recorta el intervalo [0, s_max] del rayo contra el círculo del diafragma."""
    if s_max <= 0.0:
        return None
    if field_stop is None:
        return 0.0, float(s_max)

    dx = x0 - field_stop["cx"]
    dy = y0 - field_stop["cy"]
    r = field_stop["radius"]
    b = dx * ux + dy * uy
    c = dx * dx + dy * dy - r * r
    disc = b * b - c
    if disc <= 0.0:
        return None

    sqrt_disc = float(np.sqrt(disc))
    s_start = max(0.0, -b - sqrt_disc)
    s_end = min(float(s_max), -b + sqrt_disc)
    if s_end <= s_start:
        return None
    return s_start, s_end


def render_laser_cone(img, tip_x, tip_y, angle_rad, amplitude, sigma_tip, spread=0.24, field_stop=None):
    """Dibuja un haz láser cónico en perspectiva (retrodispersión Rayleigh).

    El haz nace ancho y tenue en el borde de entrada de la imagen (o del diafragma
    si está activo) y converge hacia la punta brillante `(tip_x, tip_y)` en dirección
    contraria a `angle_rad`. Reproduce la geometría y perfil transversal observados
    en la RASA-8.
    """
    h, w = img.shape
    ux, uy = float(np.cos(angle_rad)), float(np.sin(angle_rad))
    nx, ny = -uy, ux

    s_rect = ray_exit_distance(tip_x, tip_y, ux, uy, w, h)
    clipped = clip_ray_to_field_stop(tip_x, tip_y, ux, uy, s_rect, field_stop)
    if clipped is None:
        return None
    s_start, s_exit = clipped
    if (s_exit - s_start) <= 1.0:
        return None

    vis_tip_x = tip_x + s_start * ux
    vis_tip_y = tip_y + s_start * uy
    base_x = tip_x + s_exit * ux
    base_y = tip_y + s_exit * uy

    # Caja delimitadora ajustada alrededor del cono completo para ahorrar memoria
    pad_tip = 4.0 * sigma_tip
    pad_base = 3.5 * (sigma_tip + spread * s_exit)
    xs_pts = [
        vis_tip_x - pad_tip * abs(nx) - pad_tip * abs(ux),
        vis_tip_x + pad_tip * abs(nx) + pad_tip * abs(ux),
        base_x - pad_base * abs(nx) + 4.0 * abs(ux),
        base_x + pad_base * abs(nx) + 4.0 * abs(ux),
    ]
    ys_pts = [
        vis_tip_y - pad_tip * abs(ny) - pad_tip * abs(uy),
        vis_tip_y + pad_tip * abs(ny) + pad_tip * abs(uy),
        base_y - pad_base * abs(ny) + 4.0 * abs(uy),
        base_y + pad_base * abs(ny) + 4.0 * abs(uy),
    ]
    xmin = max(0, int(np.floor(min(xs_pts))))
    xmax = min(w, int(np.ceil(max(xs_pts))) + 1)
    ymin = max(0, int(np.floor(min(ys_pts))))
    ymax = min(h, int(np.ceil(max(ys_pts))) + 1)
    if xmin >= xmax or ymin >= ymax:
        return vis_tip_x, vis_tip_y, base_x, base_y

    yy = np.arange(ymin, ymax, dtype=np.float32)[:, None] - np.float32(tip_y)
    xx = np.arange(xmin, xmax, dtype=np.float32)[None, :] - np.float32(tip_x)

    s = xx * np.float32(ux) + yy * np.float32(uy)
    d = np.abs(xx * np.float32(nx) + yy * np.float32(ny))

    s_pos = np.maximum(s, np.float32(0.0))
    sigma_s = np.float32(sigma_tip) + np.float32(spread) * s_pos

    # Rampa suave y monótona en la punta + conservación aproximada de flujo lineal (~1/sigma(s))
    s_rise = np.float32(max(1.5, 0.75 * sigma_tip))
    rise = np.float32(1.0) / (np.float32(1.0) + np.exp(-np.clip(s / s_rise, np.float32(-30.0), np.float32(30.0))))
    s_ref = np.float32(2.0) * s_rise
    norm_factor = np.float32((sigma_tip + spread * s_ref) / (1.0 / (1.0 + np.exp(-2.0))))
    longitudinal = np.float32(amplitude) * (norm_factor / sigma_s) * rise

    # Perfil transversal: gaussiano en la punta y ligeramente plano/hueco en la zona ancha
    u = d / sigma_s
    broadness = np.clip((sigma_s - np.float32(sigma_tip)) / np.float32(max(12.0, 6.0 * sigma_tip)), 0.0, 1.0)
    hollow = np.float32(0.22) * broadness
    transverse = np.exp(-np.float32(0.5) * (u ** np.float32(2.4))) * (
        1.0 - hollow * np.exp(-np.float32(0.5) * (u / np.float32(0.52)) ** 2)
    )

    beam_patch = np.where(u < np.float32(4.5), longitudinal * transverse, np.float32(0.0))
    img[ymin:ymax, xmin:xmax] += beam_patch
    return vis_tip_x, vis_tip_y, base_x, base_y


def render_laser_line(img, x1, y1, x2, y2, amplitude, sigma_width):
    """Suma una traza rectilínea con perfil gaussiano transversal (campos estrechos)."""
    h, w = img.shape
    dx, dy = x2 - x1, y2 - y1
    length2 = dx * dx + dy * dy
    if length2 == 0:
        return

    pad = int(np.ceil(4.5 * sigma_width)) + 2
    xmin = max(0, int(np.floor(min(x1, x2) - pad)))
    xmax = min(w, int(np.ceil(max(x1, x2) + pad)) + 1)
    ymin = max(0, int(np.floor(min(y1, y2) - pad)))
    ymax = min(h, int(np.ceil(max(y1, y2) + pad)) + 1)
    if xmin >= xmax or ymin >= ymax:
        return

    yy = np.arange(ymin, ymax, dtype=np.float32)[:, None]
    xx = np.arange(xmin, xmax, dtype=np.float32)[None, :]
    t = np.clip(((xx - np.float32(x1)) * np.float32(dx) + (yy - np.float32(y1)) * np.float32(dy)) / np.float32(length2), 0.0, 1.0)
    proj_x = np.float32(x1) + t * np.float32(dx)
    proj_y = np.float32(y1) + t * np.float32(dy)
    dist2 = (xx - proj_x) ** 2 + (yy - proj_y) ** 2
    img[ymin:ymax, xmin:xmax] += np.float32(amplitude) * np.exp(-dist2 / np.float32(2.0 * sigma_width ** 2))


def make_field_stop_mask(width, height):
    """Crea la máscara suave del diafragma de campo de la 585MC y devuelve su geometría."""
    # En la 585MC real (3840x2160), el diafragma está desplazado ~(+48, +60) px y tiene radio ~1320 px (~0.344*ancho)
    cx = width * 0.5125
    cy = height * 0.5278
    radius = width * 0.344
    edge_softness = max(2.0, radius * 0.012)

    yy = np.arange(height, dtype=np.float32)[:, None]
    xx = np.arange(width, dtype=np.float32)[None, :]
    dist = np.hypot(xx - np.float32(cx), yy - np.float32(cy))
    exponent = np.clip((dist - np.float32(radius)) / np.float32(edge_softness), np.float32(-60.0), np.float32(60.0))
    mask = np.float32(1.0) / (np.float32(1.0) + np.exp(exponent))
    info = {
        "cx": round(float(cx), 2),
        "cy": round(float(cy), 2),
        "radius": round(float(radius), 2),
    }
    return mask.astype(np.float32), info


def apply_bayer_rggb(sky_bg, objects_layer, laser_layer, dark_level, field_mask=None, fuga=(0.05, 0.05)):
    """Combina cielo, objetos (estrellas/satélite) y láser verde en mosaico Bayer RGGB.

    Respeta el balance de color observado en la ASI585MC Pro (el fondo suele tener
    mayor respuesta en azul que en verde/rojo) y enmascara fuera del diafragma.
    """
    h, w = objects_layer.shape
    bayer = np.full((h, w), dark_level, dtype=np.float32)

    # Factores de color del fondo de cielo similares a los reales de Rx (k ~= 0.79)
    sky_r = sky_bg * np.float32(1.06)
    sky_g = sky_bg * np.float32(1.00)
    sky_b = sky_bg * np.float32(1.48)

    if field_mask is not None:
        scene_r = dark_level + field_mask * (np.maximum(0.0, sky_r - dark_level) + objects_layer)
        scene_g = dark_level + field_mask * (np.maximum(0.0, sky_g - dark_level) + objects_layer)
        scene_b = dark_level + field_mask * (np.maximum(0.0, sky_b - dark_level) + objects_layer)
        laser_masked = field_mask * laser_layer
    else:
        scene_r = sky_r + objects_layer
        scene_g = sky_g + objects_layer
        scene_b = sky_b + objects_layer
        laser_masked = laser_layer

    # RGGB: fila par -> R (col par), G (col impar); fila impar -> G (col par), B (col impar)
    bayer[0::2, 0::2] = scene_r[0::2, 0::2] + np.float32(fuga[0]) * laser_masked[0::2, 0::2]
    bayer[0::2, 1::2] = scene_g[0::2, 1::2] + laser_masked[0::2, 1::2]
    bayer[1::2, 0::2] = scene_g[1::2, 0::2] + laser_masked[1::2, 0::2]
    bayer[1::2, 1::2] = scene_b[1::2, 1::2] + np.float32(fuga[1]) * laser_masked[1::2, 1::2]
    return bayer


def write_asicap_txt(txt_path, profile, width, height):
    """Escribe el .txt de ajustes de captura imitando el de ASICap."""
    lines = [
        f"[{profile['model_header']}]",
        "Exposure = 100ms",
        "Auto Exp Max Exp = 30000ms",
        f"Gain = {profile['gain']}",
        "Auto Exp Max Gain = 337",
        "Bin = 1",
        "Hardware Bin = OFF",
        "Mono Bin = OFF",
        f"Brightness = {profile['brightness']}",
        "Auto Exp Target Brightness = 100",
    ]
    if profile["bayer"] == "RGGB":
        lines.extend([
            "White Balance (R) = 55",
            "White Balance (B) = 75",
        ])
    lines.extend([
        f"Capture Area Size = {width} * {height}",
        f"Flip = {profile['flip']}",
        "Colour Format = RAW8",
    ])
    if profile["bayer"] == "RGGB":
        lines.extend([
            "Raw Format = ON",
            "Debayer Preview = ON",
        ])
    lines.extend([
        f"Debayer Type = {profile['debayer_type']}",
        f"Temperature = {profile['temperature']}",
        "High Speed Mode = OFF",
        f"USB Limit = {profile['usb_limit']}",
        f"USB Port = {profile['usb_port']}",
        "StartX = 0",
        "StartY = 0",
        "Timestamp Frames = OFF",
    ])
    txt_path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main():
    args = parsear()
    profile = CAMERA_PROFILES[args.camera]

    width = args.width if args.width is not None else profile["native_width"]
    height = args.height if args.height is not None else profile["native_height"]
    fwhm_px = args.fwhm if args.fwhm is not None else (args.seeing / profile["scale_arcsec"])
    sigma = fwhm_px / 2.354820045
    max_adu = profile["max_adu"]
    read_noise = profile["read_noise"]
    sky_bg = args.sky_bg if args.sky_bg is not None else profile["sky_bg_default"]
    bg_level = max(float(profile["brightness"]), float(sky_bg)) if profile["bayer"] == "RGGB" else max(0.0, float(sky_bg))
    bg_noise = float(np.sqrt(bg_level + read_noise * read_noise))
    num_stars = args.num_stars if args.num_stars is not None else profile["default_num_stars"]

    rng = np.random.default_rng(args.seed)
    args.out_dir.mkdir(parents=True, exist_ok=True)

    use_field_stop = (args.camera == "585MC") and (not args.no_field_stop)
    field_mask = None
    field_stop_info = None
    if use_field_stop:
        field_mask, field_stop_info = make_field_stop_mask(width, height)

    # Estrellas distribuidas (en 585MC con diafragma, repartidas dentro del círculo iluminado)
    margin = max(10, min(20, width // 10, height // 10))
    if use_field_stop:
        r_max = max(10.0, field_stop_info["radius"] - margin)
        angles = rng.uniform(0.0, 2.0 * np.pi, size=num_stars)
        radii = r_max * np.sqrt(rng.uniform(0.0, 1.0, size=num_stars))
        star_x = np.clip(field_stop_info["cx"] + radii * np.cos(angles), margin, width - margin)
        star_y = np.clip(field_stop_info["cy"] + radii * np.sin(angles), margin, height - margin)
    else:
        # Con --field-vel las estrellas se reparten en una zona mayor, para que sigan entrando
        # por los bordes. Sin --field-vel los límites y el número son los de siempre.
        rec_x = args.field_vel[0] * (args.num_frames - 1)
        rec_y = args.field_vel[1] * (args.num_frames - 1)
        x_min, x_max = margin - max(0.0, rec_x), width - margin - min(0.0, rec_x)
        y_min, y_max = margin - max(0.0, rec_y), height - margin - min(0.0, rec_y)
        area = (width - 2 * margin) * (height - 2 * margin)
        num_stars = int(round(num_stars * (x_max - x_min) * (y_max - y_min) / area))
        star_x = rng.uniform(x_min, x_max, size=num_stars)
        star_y = rng.uniform(y_min, y_max, size=num_stars)
        if args.saturate and num_stars > 0 and any(args.field_vel):
            star_x[0] = rng.uniform(width * 0.1, width * 0.35)  # la saturada, visible al empezar
            star_y[0] = rng.uniform(height * 0.1, height * 0.35)

    # Un trazo reparte el flujo: el pico baja en este factor respecto a una fuente puntual
    reparto = max(1.0, args.star_trail_px / (np.sqrt(2.0 * np.pi) * sigma))
    if args.star_peak_min is None:
        star_amp = rng.uniform(8.0, 65.0, size=num_stars) * read_noise
    else:
        pico = args.star_peak_min * (1.0 - rng.uniform(size=num_stars)) ** (-1.0 / args.star_alpha)
        star_amp = np.minimum(pico, 4.0 * max_adu) * reparto
    if args.saturate and num_stars > 0:
        star_amp[0] = max_adu * 1.4 * reparto

    if args.star_trail_angle is not None:
        trail_angle_rad = np.deg2rad(args.star_trail_angle)
    elif any(args.field_vel):
        trail_angle_rad = np.arctan2(args.field_vel[1], args.field_vel[0])  # trazo en la dirección del movimiento
    else:
        trail_angle_rad = rng.uniform(0.0, 2.0 * np.pi)
    trail_dx = args.star_trail_px * np.cos(trail_angle_rad)
    trail_dy = args.star_trail_px * np.sin(trail_angle_rad)

    # Posición inicial del satélite dependiente de la semilla (salvo que se indique --satellite-pos)
    if args.satellite_pos is not None:
        sat_x0, sat_y0 = args.satellite_pos
    elif use_field_stop:
        sat_r = rng.uniform(0.0, field_stop_info["radius"] * 0.45)
        sat_a = rng.uniform(0.0, 2.0 * np.pi)
        sat_x0 = field_stop_info["cx"] + sat_r * np.cos(sat_a)
        sat_y0 = field_stop_info["cy"] + sat_r * np.sin(sat_a)
    else:
        sat_x0 = rng.uniform(width * 0.2, width * 0.8)
        sat_y0 = rng.uniform(height * 0.2, height * 0.8)
    sat_amp = args.satellite_snr * bg_noise

    # Configuración del haz láser (variado según --seed y parámetros CLI)
    beam_style = profile["default_beam_style"] if args.beam_style == "auto" else args.beam_style
    if args.beam_tip is not None:
        base_tip_x, base_tip_y = args.beam_tip
    elif use_field_stop:
        r_tip = rng.uniform(0.0, field_stop_info["radius"] * 0.5)
        a_tip = rng.uniform(0.0, 2.0 * np.pi)
        base_tip_x = field_stop_info["cx"] + r_tip * np.cos(a_tip)
        base_tip_y = field_stop_info["cy"] + r_tip * np.sin(a_tip)
    else:
        base_tip_x = rng.uniform(width * 0.25, width * 0.75)
        base_tip_y = rng.uniform(height * 0.25, height * 0.75)

    base_angle_deg = (
        args.beam_angle
        if args.beam_angle is not None
        else float(rng.uniform(0.0, 360.0))
    )
    beam_amp = args.laser_snr * bg_noise * profile["laser_gain_factor"]
    effective_beam_snr = round(float(args.laser_snr * profile["laser_gain_factor"]), 4)
    sigma_tip = max(1.8, min(width, height) * 0.0012, sigma * 0.8)

    ground_truth = {
        "camera": args.camera,
        "model_header": profile["model_header"],
        "bayer": profile["bayer"],
        "scale_arcsec_px": profile["scale_arcsec"],
        "seeing_arcsec": None if args.fwhm is not None else args.seeing,
        "fwhm_px": round(float(fwhm_px), 4),
        "sky_bg_adu": round(float(sky_bg), 2),
        "bg_noise_adu": round(bg_noise, 4),
        "field_stop": field_stop_info,
        "seed": args.seed,
        "prefix": args.prefix,
        "width": width,
        "height": height,
        "bit_depth": 8,
        "frames": [],
    }

    # Color del haz: generador de azar aparte, para no cambiar el resto de la imagen.
    rng_haz = np.random.default_rng([args.seed, 532])
    fuga_serie = None if args.laser_leak_range is None else rng_haz.uniform(*args.laser_leak_range, size=2)

    for idx in range(args.num_frames):
        fuga = (0.05, 0.05) if fuga_serie is None else tuple(
            float(v) for v in np.clip(fuga_serie + rng_haz.uniform(-0.02, 0.02, size=2), 0.0, None))
        objects_layer = np.zeros((height, width), dtype=np.float32)
        laser_layer = np.zeros((height, width), dtype=np.float32)

        stars_info = []
        frame_x = star_x + idx * args.field_vel[0]
        frame_y = star_y + idx * args.field_vel[1]
        for s_i in range(num_stars):
            render_gaussian_source(
                objects_layer, frame_x[s_i], frame_y[s_i], star_amp[s_i], sigma, trail_dx, trail_dy
            )
            stars_info.append({
                "id": s_i,
                "x": round(float(frame_x[s_i]), 4),
                "y": round(float(frame_y[s_i]), 4),
                "saturated": bool(sky_bg + star_amp[s_i] / reparto >= max_adu),
            })

        sat_info = None
        sx = sat_x0 + idx * args.satellite_vel[0]
        sy = sat_y0 + idx * args.satellite_vel[1]
        if args.satellite_snr > 0:
            render_gaussian_source(
                objects_layer, sx, sy, sat_amp, sigma,
                args.satellite_vel[0] * 0.5, args.satellite_vel[1] * 0.5
            )
            sat_info = {
                "x": round(float(sx), 4),
                "y": round(float(sy), 4),
                "snr": args.satellite_snr,
            }

        beam_info = None
        if args.laser_beam and rng.random() <= args.beam_prob:
            jitter_x = rng.normal(0.0, args.beam_jitter) if args.beam_jitter > 0 else 0.0
            jitter_y = rng.normal(0.0, args.beam_jitter) if args.beam_jitter > 0 else 0.0
            jitter_ang = rng.normal(0.0, 0.35) if args.beam_jitter > 0 else 0.0

            if args.beam_tip_offset is not None:
                centro_x, centro_y = sx + args.beam_tip_offset[0], sy + args.beam_tip_offset[1]
            else:
                centro_x, centro_y = base_tip_x, base_tip_y
            tip_x = float(np.clip(centro_x + jitter_x, 5.0, width - 6.0))
            tip_y = float(np.clip(centro_y + jitter_y, 5.0, height - 6.0))
            angle_deg = (base_angle_deg + jitter_ang) % 360.0
            angle_rad = float(np.deg2rad(angle_deg))

            if beam_style == "cone":
                cone_pts = render_laser_cone(
                    laser_layer, tip_x, tip_y, angle_rad, beam_amp, sigma_tip,
                    args.beam_spread, field_stop=field_stop_info
                )
                if cone_pts is not None:
                    vis_tip_x, vis_tip_y, base_x, base_y = cone_pts
                    beam_info = {
                        "style": "cone",
                        "tip_x": round(float(vis_tip_x), 4),
                        "tip_y": round(float(vis_tip_y), 4),
                        "base_x": round(float(base_x), 4),
                        "base_y": round(float(base_y), 4),
                        "x1": round(float(base_x), 4),
                        "y1": round(float(base_y), 4),
                        "x2": round(float(vis_tip_x), 4),
                        "y2": round(float(vis_tip_y), 4),
                        "angle_deg": round(angle_deg, 3),
                        "spread": args.beam_spread,
                        "peak_snr": effective_beam_snr,
                    }
            else:
                ux, uy = float(np.cos(angle_rad)), float(np.sin(angle_rad))
                s_exit = ray_exit_distance(tip_x, tip_y, ux, uy, width, height)
                seg_len = min(s_exit, min(width, height) * 0.45)
                clipped = clip_ray_to_field_stop(tip_x, tip_y, ux, uy, seg_len, field_stop_info)
                if clipped is not None and (clipped[1] - clipped[0]) > 1.0:
                    s_start, s_end = clipped
                    vis_tip_x = tip_x + s_start * ux
                    vis_tip_y = tip_y + s_start * uy
                    x1 = tip_x + s_end * ux
                    y1 = tip_y + s_end * uy
                    line_sigma = max(1.8, sigma * 0.4)
                    render_laser_line(laser_layer, x1, y1, vis_tip_x, vis_tip_y, beam_amp, line_sigma)
                    beam_info = {
                        "style": "line",
                        "tip_x": round(float(vis_tip_x), 4),
                        "tip_y": round(float(vis_tip_y), 4),
                        "x1": round(float(x1), 4),
                        "y1": round(float(y1), 4),
                        "x2": round(float(vis_tip_x), 4),
                        "y2": round(float(vis_tip_y), 4),
                        "angle_deg": round(angle_deg, 3),
                        "sigma_px": round(float(line_sigma), 4),
                        "peak_snr": effective_beam_snr,
                    }

        if profile["bayer"] == "RGGB":
            combined = apply_bayer_rggb(
                sky_bg, objects_layer, laser_layer,
                dark_level=float(profile["brightness"]),
                field_mask=field_mask,
                fuga=fuga,
            )
        else:
            combined = np.float32(sky_bg) + objects_layer + laser_layer

        noisy = rng.poisson(np.clip(combined, 0.0, None)).astype(np.float32)
        noisy += rng.normal(0.0, read_noise, size=combined.shape).astype(np.float32)
        quantized = np.clip(np.rint(noisy), 0, max_adu).astype(np.uint8)

        stem = f"{args.prefix}_{idx:04d}"
        png_name = f"{stem}.PNG"
        png_path = args.out_dir / png_name
        txt_path = args.out_dir / f"{png_name}.txt"

        Image.fromarray(quantized, mode="L").save(png_path)
        write_asicap_txt(txt_path, profile, width, height)

        ground_truth["frames"].append({
            "frame": idx,
            "file": png_name,
            "saturated_pixels": int(np.sum(quantized == max_adu)),
            "satellite": sat_info,
            "laser_beam": beam_info,
            "laser_leak_rb": [round(v, 4) for v in fuga] if profile["bayer"] == "RGGB" else None,
            "stars": stars_info,
        })

    gt_path = args.out_dir / "ground_truth.json"
    gt_path.write_text(json.dumps(ground_truth, indent=2), encoding="utf-8")
    print(f"Generados {args.num_frames} fotogramas ({width}x{height}, FWHM={fwhm_px:.2f} px) en {args.out_dir}")


if __name__ == "__main__":
    main()
