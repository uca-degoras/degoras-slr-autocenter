"""
Impide reutilizar resultados guardados si han cambiado el código o las opciones.

Los scripts largos guardan resultados parciales para continuar si se cortan. Junto a ellos se
deja una huella (hash del código del prototipo y de las opciones); si no coincide, se para.
"""

from __future__ import annotations

import hashlib
import json
import sys
from pathlib import Path

PROTO = Path(__file__).resolve().parents[1]


def huella(opciones: dict, ficheros=None) -> str:
    """Hash de las opciones y de los .py del prototipo, o solo de los nombres dados en 'ficheros'."""
    h = hashlib.sha256(json.dumps(opciones, sort_keys=True, default=str).encode())
    for f in sorted(PROTO.rglob("*.py")):
        if not f.name.startswith("test_") and (ficheros is None or f.name in ficheros):
            h.update(f.relative_to(PROTO).as_posix().encode())
            h.update(f.read_bytes().replace(b"\r\n", b"\n"))
    return h.hexdigest()


def comprobar(marca: Path, hay_resultados: bool, ficheros=None, **opciones) -> None:
    """Para el programa si los resultados que hay son de otro código u otras opciones."""
    actual = huella(opciones, ficheros)
    if hay_resultados and (not marca.exists() or marca.read_text(encoding="utf-8").strip() != actual):
        sys.exit(f"Los resultados de {marca.parent} son de otro código u otras opciones. "
                 "Usa una carpeta o un informe de salida nuevo.")
    marca.parent.mkdir(parents=True, exist_ok=True)
    marca.write_text(actual + "\n", encoding="utf-8")
