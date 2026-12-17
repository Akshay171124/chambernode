"""Tests for tools/render_diagram.py (stdlib only; no sigrok needed)."""
import json
import os
import unittest
import xml.etree.ElementTree as ET

import render_diagram as rd

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SVG = "{http://www.w3.org/2000/svg}"


class Diagram(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.path = os.path.join(ROOT, "sim", "diagram.json")
        with open(cls.path, encoding="utf-8") as fh:
            cls.data = json.load(fh)
        cls.svg = rd.build(ROOT)
        cls.root = ET.fromstring(cls.svg.encode("utf-8"))

    def test_well_formed(self):
        self.assertEqual(self.root.tag, SVG + "svg")

    def test_footer(self):
        text = "".join(self.root.itertext())
        self.assertIn("Generated from sim/diagram.json (the Wokwi simulation "
                      "diagram). Not a screenshot.", text)

    def test_every_connection_is_drawn(self):
        drawn = {(p.get("data-from"), p.get("data-to"))
                 for p in self.root.iter(SVG + "path") if p.get("data-from")}
        for conn in self.data["connections"]:
            a, b = conn[0], conn[1]
            if a.startswith("pico:"):
                a, b = b, a
            self.assertIn((a, b), drawn, conn)
        self.assertEqual(len(drawn), len(self.data["connections"]))

    def test_wire_colours_come_from_the_file(self):
        colours = {p.get("stroke") for p in self.root.iter(SVG + "path")
                   if p.get("data-from")}
        for conn in self.data["connections"]:
            self.assertIn(rd.color_of(conn[2]), colours)

    def test_every_part_and_pin_is_labelled(self):
        text = "".join(self.root.itertext())
        for part in self.data["parts"]:
            self.assertIn(part["id"], text)
            self.assertIn(rd.FRIENDLY.get(part["type"], part["type"]), text)
        for conn in self.data["connections"]:
            for ref in conn[:2]:
                self.assertIn(ref.split(":", 1)[1], text, ref)

    def test_friendly_names_for_custom_chips(self):
        text = "".join(self.root.itertext())
        self.assertIn("BME280 model", text)
        self.assertIn("W25Q model", text)

    def test_variant_notes_come_from_the_files(self):
        text = "".join(self.root.itertext())
        self.assertIn("diagram-sensor-absent.json: sets bme attrs present=0", text)
        self.assertIn("diagram-bus-jammed.json: adds jam", text)

    def test_deterministic(self):
        self.assertEqual(self.svg, rd.build(ROOT))

    def test_checked_in_figure_is_current(self):
        out = os.path.join(ROOT, "docs", "figures", "wiring.svg")
        if not os.path.exists(out):
            self.skipTest("docs/figures/wiring.svg not generated")
        with open(out, encoding="utf-8") as fh:
            self.assertEqual(fh.read(), self.svg)

    def test_rejects_connection_not_touching_pico(self):
        data = {"parts": [{"type": "wokwi-pi-pico", "id": "pico"},
                          {"type": "chip-x", "id": "a"}, {"type": "chip-y", "id": "b"}],
                "connections": [["a:X", "b:Y", "green", []]]}
        with self.assertRaises(rd.DiagramError):
            rd.render(data)


if __name__ == "__main__":
    unittest.main()
