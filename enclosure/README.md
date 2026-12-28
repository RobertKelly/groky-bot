# Groky enclosure (Rev 11)

Rev 11 is a 140 mm smooth rounded dome with a 12° upward tilt and a flat base foot. The speaker fires upward through the top dot crown, each shoulder has 4 mic holes, and the smooth rear wall has only the 3-hole USB-C panel mount. Both bodies have posts and one extra speaker dot for an optional [VEML7700 light sensor](../README.md#optional-ambient-light-sensor).

## Files

| File | Part | Build | Material |
| --- | --- | --- | --- |
| [stl/groky_rev11_body_kit.stl](stl/groky_rev11_body_kit.stl) | Dome body with the mount for the 8 ohm kit speaker | Kit speaker | PETG or PLA |
| [stl/groky_rev11_body_dayton.stl](stl/groky_rev11_body_dayton.stl) | Dome body with the rails for the sealed Dayton cup | Dayton ND65-4 upgrade | PETG or PLA |
| [stl/groky_rev11_front_ring.stl](stl/groky_rev11_front_ring.stl) | Threaded smooth front ring, 134.8 mm OD | Both | PETG or PLA |
| [stl/groky_rev11_gasket.stl](stl/groky_rev11_gasket.stl) | 1.0 mm gasket on the display glass edge | Both | TPU 95A |
| [stl/groky_rev11_dayton_cup.stl](stl/groky_rev11_dayton_cup.stl) | Sealed speaker cup, about 175 ml net, with terminal relief bulge, 2 snap fingers, and 4 M3 bosses | Dayton ND65-4 upgrade | PETG or PLA |
| [stl/groky_rev11_dayton_seal.stl](stl/groky_rev11_dayton_seal.stl) | 3.0 mm notched seal between the Dayton driver and the cup, compressed to 2.6 mm (print 2) | Dayton ND65-4 upgrade | TPU 95A |
| [groky_rev11_plate.3mf](groky_rev11_plate.3mf) | Ready-to-slice plate with every part above, laid out for a 256 mm bed | Both | Mixed |
| [groky_rev11.py](groky_rev11.py) | Parametric Python source (manifold3d and trimesh) that regenerates the STLs and the plate | Both | |

## Print the parts

- Kit speaker build: `groky_rev11_body_kit.stl`, `groky_rev11_front_ring.stl`, and `groky_rev11_gasket.stl`.
- Dayton ND65-4 build: `groky_rev11_body_dayton.stl`, `groky_rev11_front_ring.stl`, `groky_rev11_gasket.stl`, `groky_rev11_dayton_cup.stl`, and 2 × `groky_rev11_dayton_seal.stl`.
- Or open `groky_rev11_plate.3mf` and slice it directly. It holds both body variants, so skip the body you are not building.
- Print the bodies with the back pad flat on the bed and the front opening up. The front ring prints with its flat crown down, and the Dayton cup prints with its closed floor down. None of them need supports.

Assembly steps are in the [root README](../README.md#assembly-and-wiring).

## Regenerate from source

```
pip install manifold3d trimesh numpy scipy matplotlib
cd enclosure
python groky_rev11.py
```

The script writes `stl/rev11/*.stl`, `groky_rev11_plate.3mf`, and `report_rev11.json`. It imports the earlier revision modules kept beside it (`groky_enclosure.py`, `groky_rev5.py` through `groky_rev9.py`), and the fit report reads the display proxy in `specs/display_vox.stl`.
