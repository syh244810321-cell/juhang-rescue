"""First-pass, STEP-first enclosure for the helmet-top HUB.

Coordinate convention: XY is the helmet-facing base plane; +Z points upward.
The front display is on the -Y side.  All dimensions are millimetres.
"""

from pathlib import Path

from build123d import Align, Box, Compound, Cylinder, Location, export_step


# --- Fit-critical inputs: change these from the real components before printing.
PCB_WIDTH = 70.0
PCB_DEPTH = 70.0
PCB_CLEARANCE = 2.5
WALL = 2.5
BOTTOM = 2.5
PCB_CAVITY_HEIGHT = 23.0

# 2.8-inch 4:3 TFT active-area placeholder, deliberately landscape (X > Z).
SCREEN_WINDOW_WIDTH = 59.0
SCREEN_WINDOW_HEIGHT = 45.0
SCREEN_BEZEL = 6.0
SCREEN_PANEL_THICKNESS = 2.5
SCREEN_PANEL_HEIGHT = SCREEN_WINDOW_HEIGHT + 2 * SCREEN_BEZEL
SCREEN_PANEL_WIDTH = SCREEN_WINDOW_WIDTH + 2 * SCREEN_BEZEL
SCREEN_PANEL_BOTTOM = 5.0

# Outside dimensions derived from the 70 x 70 HUB requirement.
BODY_WIDTH = PCB_WIDTH + 2 * (PCB_CLEARANCE + WALL)      # 80 mm
BODY_DEPTH = PCB_DEPTH + 2 * (PCB_CLEARANCE + WALL)      # 80 mm
BODY_HEIGHT = BOTTOM + PCB_CAVITY_HEIGHT                 # 25.5 mm
LID_CLEARANCE = 0.30
LID_OVERHANG = 2.0
LID_THICKNESS = 3.0
LID_SKIRT_DEPTH = 5.0


def _box(width: float, depth: float, height: float, center=(0, 0, 0)):
    """Create a box whose supplied center is its XY center and Z-min datum."""
    return Box(
        width,
        depth,
        height,
        align=(Align.CENTER, Align.CENTER, Align.MIN),
    ).moved(Location(center))


def make_base():
    """Open lower tray with a landscape front display bezel and a rear cable slot."""
    outer = _box(BODY_WIDTH, BODY_DEPTH, BODY_HEIGHT)
    inner = _box(
        PCB_WIDTH + 2 * PCB_CLEARANCE,
        PCB_DEPTH + 2 * PCB_CLEARANCE,
        PCB_CAVITY_HEIGHT + 1.0,
        (0, 0, BOTTOM),
    )
    tray = outer - inner

    # The display panel is deliberately in the XZ plane, so its contents are landscape.
    panel_y = -BODY_DEPTH / 2 + SCREEN_PANEL_THICKNESS / 2
    panel = _box(
        SCREEN_PANEL_WIDTH,
        SCREEN_PANEL_THICKNESS,
        SCREEN_PANEL_HEIGHT,
        (0, panel_y, SCREEN_PANEL_BOTTOM),
    )
    window = _box(
        SCREEN_WINDOW_WIDTH,
        SCREEN_PANEL_THICKNESS + 2.0,
        SCREEN_WINDOW_HEIGHT,
        (0, panel_y, SCREEN_PANEL_BOTTOM + SCREEN_BEZEL),
    )
    display_bezel = panel - window

    # Wide rear exit for the screen/remote-module harness; refine after cable measurement.
    cable_slot = _box(24.0, WALL + 2.0, 11.0, (0, BODY_DEPTH / 2, 7.0))
    base = (tray + display_bezel) - cable_slot
    base.label = "lower_tray_landscape_display"
    return base


def make_lid():
    """A separate cap with an external skirt; no PCB-corner screw bosses are assumed."""
    outer_width = BODY_WIDTH + 2 * LID_OVERHANG
    outer_depth = BODY_DEPTH + 2 * LID_OVERHANG
    cap = _box(outer_width, outer_depth, LID_THICKNESS, (0, 0, BODY_HEIGHT))
    skirt_outer = _box(outer_width, outer_depth, LID_SKIRT_DEPTH, (0, 0, BODY_HEIGHT - LID_SKIRT_DEPTH))
    skirt_inner = _box(
        BODY_WIDTH + 2 * LID_CLEARANCE,
        BODY_DEPTH + 2 * LID_CLEARANCE,
        LID_SKIRT_DEPTH + 1.0,
        (0, 0, BODY_HEIGHT - LID_SKIRT_DEPTH - 0.5),
    )
    lid = cap + (skirt_outer - skirt_inner)
    lid.label = "upper_lid"
    return lid


def gen_step():
    base = make_base()
    lid = make_lid()
    return Compound(label="helmet_top_hub_enclosure", children=[base, lid])


if __name__ == "__main__":
    export_step(gen_step(), Path(__file__).with_suffix(""))
