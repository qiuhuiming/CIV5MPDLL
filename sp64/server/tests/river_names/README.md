# Tests of the names of rivers, mountain ranges and waters

Run from `sp64/` with a C++14 compiler and assertions enabled.

```sh
c++ -std=c++14 -Iserver/src server/src/extras/river_paths.cpp server/src/extras/map_naming.cpp \
  server/tests/river_names/test_paths.cpp -o /tmp/test_paths
/tmp/test_paths
c++ -std=c++14 -Iserver/src server/src/extras/map_naming.cpp server/src/extras/river_paths.cpp \
  server/tests/river_names/test_map_naming.cpp -o /tmp/test_map_naming
/tmp/test_map_naming
c++ -std=c++14 -Iserver/src server/src/extras/mountain_ranges.cpp server/src/extras/map_naming.cpp \
  server/tests/river_names/test_ranges.cpp -o /tmp/test_ranges
/tmp/test_ranges
c++ -std=c++14 -Iserver/src server/src/extras/water_areas.cpp server/src/extras/map_naming.cpp \
  server/tests/water_names/test_waters.cpp -o /tmp/test_waters
/tmp/test_waters
c++ -std=c++14 -Iserver/src -Irender/include server/src/extras/river_paths.cpp server/src/extras/mountain_ranges.cpp \
  server/src/extras/water_areas.cpp server/src/extras/map_naming.cpp server/src/extras/river_layout.cpp \
  server/tests/river_names/test_layout.cpp -o /tmp/test_layout
/tmp/test_layout
```

The layout test uses a flat height sampler in place of the Windows height-field library. It also steps through frames of a moving and a resting camera: a name must stay on its piece of river while the camera moves and may change place only while it is invisible. `test_layout dump` and `test_layout dump en` emit a 1536 × 864 orthographic fixture. Each `river` row lists projected corner pairs. Each `glyph` row gives a Unicode code point, centre x/y in pixels, clockwise rotation in radians, em size and opacity.

On Windows, `python -I server/tests/extras/run_extras_test.py --out build/river-extras-tests` also exercises the D3D11 pass on WARP. The test renders English names to avoid depending on a Chinese font. It checks the option gates, loss of visibility, the plot table changing, alpha preservation and device recreation.
