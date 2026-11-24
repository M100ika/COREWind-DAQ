"""Generate COREWind DAQ signal-conditioning schematics with schemdraw.

Usage:
    python3 schematics.py                  # SVG files next to this script
    python3 schematics.py --format png     # PNG previews
    python3 schematics.py --out DIR        # custom output directory

Component values mirror docs/hardware.md. They are PROVISIONAL and have not
been verified on hardware.
"""

from __future__ import annotations

import argparse
import os
from collections.abc import Callable
from pathlib import Path

# Reproducible SVG output: fixed element ids and no build timestamp.
os.environ.setdefault("SOURCE_DATE_EPOCH", "0")

import matplotlib  # noqa: E402

matplotlib.rcParams["svg.hashsalt"] = "corewind-daq"

import schemdraw  # noqa: E402
import schemdraw.elements as elm  # noqa: E402

schemdraw.use("matplotlib")

FONT_SIZE = 12
NOTE_SIZE = 10
NOTE_COLOR = "#455A64"
ACCENT = "#1565C0"


def draw_channel() -> schemdraw.Drawing:
    """CH1: ZJ1 Torque -> divider -> LM393 comparator with hysteresis -> GPIO4."""
    d = schemdraw.Drawing(show=False)
    d.config(fontsize=FONT_SIZE, unit=2.5, margin=1.2)

    comp = (
        elm.Opamp(leads=True, sign=True)
        .flip()
        .label("3", loc="in2", ofst=(0.3, 0.3), fontsize=NOTE_SIZE, color=NOTE_COLOR)
        .label("2", loc="in1", ofst=(0.3, -0.3), fontsize=NOTE_SIZE, color=NOTE_COLOR)
        .label("1", loc="out", ofst=(-0.3, 0.3), fontsize=NOTE_SIZE, color=NOTE_COLOR)
    )
    d.add(comp)
    d.add(elm.Label().at((comp.center[0] - 0.3, comp.center[1] + 1.6)).label("U1A — ½ LM393"))

    # Inverting input: reference voltage from the divider in the VREF figure.
    d.add(elm.Line().at(comp.in1).left(0.6))
    d.add(elm.Line().down(1.2))
    d.add(
        elm.Dot(open=True).label(
            "VREF1 ≈ 1,02 В\n(рис. «Опорное напряжение»)", loc="right", fontsize=NOTE_SIZE
        )
    )

    # Non-inverting input: sensor signal through the R1/R5 divider.
    d.add(elm.Line().at(comp.in2).left(3.5))
    node_in = d.add(elm.Dot())
    d.add(elm.Resistor().left().label("R1\n47 кОм"))
    d.add(
        elm.Dot(open=True).label(
            "ZJ1 Torque\n(выход датчика,\nотносительно COM)", loc="left", color=ACCENT
        )
    )

    # Shunt elements from the comparator input node to GND.
    d.add(elm.Line().at(node_in.center).down(1.5))
    bus = d.add(elm.Dot())
    d.add(elm.Resistor().down().label("R5\n10 кОм", loc="bottom"))
    d.add(elm.Ground())
    d.add(elm.Line().at(bus.center).left(2.2))
    bus_c = d.add(elm.Dot())
    d.add(elm.Capacitor().down().label("C1\n220 пФ", loc="bottom"))
    d.add(elm.Ground())
    d.add(elm.Line().at(bus_c.center).left(2.2))
    d.add(elm.Schottky().down().reverse().label("D1\nBAT54", loc="bottom"))
    d.add(elm.Ground())

    # Output: open collector with pull-up to 3.3 V.
    d.add(elm.Line().at(comp.out).right(1.2))
    node_out = d.add(elm.Dot())
    d.add(elm.Line().right(2.0))
    node_pu = d.add(elm.Dot())
    d.add(elm.Line().right(1.5))
    d.add(elm.Dot(open=True).label("GPIO4\n(ESP32-S3)", loc="right", color=ACCENT))
    d.add(elm.Resistor().at(node_pu.center).up().label("R13\n4,7 кОм", loc="bottom"))
    d.add(elm.Vdd().label("+3,3 В"))

    # Positive feedback (hysteresis) from output back to the + input.
    d.add(elm.Line().at(node_in.center).up(2.6))
    d.add(elm.Resistor().right().tox(node_out.center).label("R9  470 кОм — гистерезис"))
    d.add(elm.Line().down().toy(node_out.center))
    return d


def draw_vref() -> schemdraw.Drawing:
    """Reference divider shared by both comparators of one LM393, plus decoupling."""
    d = schemdraw.Drawing(show=False)
    d.config(fontsize=FONT_SIZE, unit=2.5, margin=0.8)

    d.add(elm.Vdd().label("+5 В"))
    d.add(elm.Resistor().down().label("R17\n39 кОм", loc="bottom"))
    node = d.add(elm.Dot())
    d.add(elm.Resistor().down().label("R18\n10 кОм", loc="bottom"))
    d.add(elm.Ground())
    d.add(elm.Line().at(node.center).right(2.5))
    node_c = d.add(elm.Dot())
    d.add(elm.Capacitor().down().label("C5\n100 нФ", loc="bottom"))
    d.add(elm.Ground())
    d.add(elm.Line().at(node_c.center).right(2.0))
    d.add(
        elm.Dot(open=True).label(
            "VREF1 ≈ 1,02 В\n→ U1 выв. 2 (IN1−)\n→ U1 выв. 6 (IN2−)", loc="right", color=ACCENT
        )
    )

    # LM393 supply decoupling, placed close to the package.
    supply = d.add(elm.Vdd().at((10.5, 0)).label("+5 В → U1 выв. 8"))
    d.add(elm.Line().at(supply.start).down(1.0))
    d.add(elm.Capacitor().down().label("C7\n100 нФ", loc="bottom"))
    d.add(elm.Ground().label("U1 выв. 4", loc="right", fontsize=NOTE_SIZE))
    return d


def draw_ds18b20() -> schemdraw.Drawing:
    """1-Wire bus on GPIO10 with two externally powered DS18B20 probes."""
    d = schemdraw.Drawing(show=False)
    d.config(fontsize=FONT_SIZE, unit=2.0, margin=0.8)

    def probe(label: str) -> elm.Ic:
        return elm.Ic(
            pins=[
                elm.IcPin(name="VDD", side="top"),
                elm.IcPin(name="DQ", side="left"),
                elm.IcPin(name="GND", side="bottom"),
            ],
            size=(3.6, 2.4),
            leadlen=0.6,
        ).label(label, loc="center", ofst=(0.45, 0), fontsize=NOTE_SIZE)

    d.add(elm.Dot(open=True).label("GPIO10\n(ESP32-S3)", loc="left", color=ACCENT))
    d.add(elm.Line().right(1.5))
    node_pu = d.add(elm.Dot())
    d.add(elm.Resistor().up().label("R21\n4,7 кОм", loc="bottom"))
    d.add(elm.Vdd().label("+3,3 В"))
    d.add(elm.Line().at(node_pu.center).right(2.5))
    node_bus = d.add(elm.Dot())
    d.add(elm.Line().right(1.0))
    first = d.add(probe("DS18B20 #1\ntemp_1").anchor("DQ"))
    d.add(elm.Vdd().at(first.VDD).label("+3,3 В"))
    d.add(elm.Ground().at(first.GND))

    # Route the bus over the first probe to the second one.
    top_y = first.VDD[1] + 1.6
    second_dq_x = first.VDD[0] + 4.5
    d.add(elm.Line().at(node_bus.center).up().toy(top_y))
    d.add(elm.Line().right().tox(second_dq_x))
    d.add(elm.Line().down().toy(node_bus.center))
    d.add(elm.Line().right(1.0))
    second = d.add(probe("DS18B20 #2\ntemp_2").anchor("DQ"))
    d.add(elm.Vdd().at(second.VDD).label("+3,3 В"))
    d.add(elm.Ground().at(second.GND))

    # Supply decoupling at the probe connector.
    cap_x = second.VDD[0] + 3.0
    d.add(elm.Vdd().at((cap_x, second.VDD[1])).label("+3,3 В"))
    d.add(elm.Capacitor().at((cap_x, second.VDD[1])).down().label("C9\n100 нФ", loc="bottom"))
    d.add(elm.Ground())
    return d


FIGURES: dict[str, Callable[[], schemdraw.Drawing]] = {
    "conditioning-channel": draw_channel,
    "vref": draw_vref,
    "ds18b20": draw_ds18b20,
}


def main() -> None:
    parser = argparse.ArgumentParser(description="Render COREWind DAQ schematics.")
    parser.add_argument("--format", choices=("svg", "png"), default="svg")
    parser.add_argument("--out", type=Path, default=Path(__file__).resolve().parent)
    args = parser.parse_args()

    args.out.mkdir(parents=True, exist_ok=True)
    for name, build in FIGURES.items():
        target = args.out / f"{name}.{args.format}"
        build().save(str(target), transparent=False, dpi=110)
        print(f"wrote {target}")


if __name__ == "__main__":
    main()
