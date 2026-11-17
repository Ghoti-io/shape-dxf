# Design

**Status:** the document frame, the sink's caps and refusals, strokes written as `LWPOLYLINE`s (constant widths, width
profiles and dashes), strokes no polyline states (written as their expansion), fills written as `HATCH` entities and hatch
paints written as pattern hatches and linetypes that carry text are implemented.

A writer sink of `shape-scene`'s sink contract: it receives a closed list's geometry in model space with its curves
intact (S16), composes the maps itself and writes DXF entities, not pixels. What a DXF file can say, it says exactly.
What it cannot say is declined, by the caps where the planning pass can decide it and by the report where only the
sink can (S6). **Nothing is approximated silently and nothing is drawn as something else.**

## The target

A `STREAM` target whose `surface` is a `GSHSCENE_Writer` and whose unit is stated. The target's map takes model space
to target units with y down; DXF is y up, so the sink flips y itself (S4: no caller flips). `$INSUNITS` is 1 for
inches, 4 for millimetres, and 0 (unitless) for pixels and points: DXF has no such unit, and the sink never rescales
behind the caller's map. A raster or GPU target is `UNSUPPORTED`.

## The document

Built in memory and written in at most three calls at the end of the render (head, entities, tail). A render stopped
by `STRICT`, or cancelled, still writes a complete, valid document of the finished prefix of paint order. A failing
`write` ends the render with `ERR_IO`; nothing partial is promised after that. Handles under `0x100` are the
skeleton's; the entities have the handles above, in file order, and the layers' records follow the last one, so the
bytes are a function of the list alone (S12). `$HANDSEED` is the first handle not used.

**Numbers.** The shortest decimal that reads back as the same `double`, in positional notation (DXF readers disagree
about exponents), always with a decimal point, `-0` as `0.0`, whatever `LC_NUMERIC` is. A non-finite number is never
written: the item that holds it is refused whole.

**Strings.** A control character or line break in a string becomes `_`; the writer never lets a value span lines.

## Caps for a stream target

`item_kinds`: instance, group push and pop; `composites`: source-over only; `flags`: `CAN_BLOCK` only; no
`CALLER_MEMORY` (the writer allocates, so the flag is refused with a render-level entry, S9). Everything else is
refused by the planning pass with the contract's own reasons: `ITEM_KIND`, `COMPOSITE`, `SOFT_MASK`, `FILTER`,
`GROUP_ISOLATION`, `GROUP_KNOCKOUT`, `GRADIENT`, `PATTERN`, `IMAGE`, `CLIP_UNION`, `PLACEHOLDER`. A clip push is refused
with its block, so nothing is ever drawn unclipped.

**Groups.** A group of opacity 1, source-over, isolated, with no mask or filter is transparent to the writer. A group of
opacity below 1 over **exactly one leaf**, a fill or a stroke, with only groups around it, is that leaf with its alpha
multiplied by the group's opacity: an isolated source-over group of one shape composites to the shape's coverage scaled by
the opacity, which is what the entity's transparency (group 440) states. Groups nest and the opacities multiply, each pop
restoring the product before its push. A group of opacity below 1 over anything else (two leaves, whose overlap would
composite as one picture, an instance, a clip, an empty block) would need compositing a DXF entity list cannot state, so
the sink refuses it while drawing (`COMPOSITE`, the group's chain) and skips its block; under `STRICT` that stops the
render. The count of leaves is of the group's whole block, nested groups included, so a leaf beside a nested group is a
second leaf.

## Strokes

A stroke reaches the sink as a centerline and a style. A DXF polyline with widths is a chain of trapezoids with butt ends
whose corners are mitered with no limit the file states; that is the same region as the scene's stroke (a miter join, a
butt cap, a local width under a similarity, optionally a width that varies along the line) when every corner is one the
format's rule reproduces. So the caps claim `JOIN_MITER`, `CAP_BUTT`, `WIDTH_LOCAL` and `WIDTH_PROFILE`, and each stroke
is written as polylines only when its geometry passes these tests, all decided before anything is written, and
otherwise it is not written (next section):

- every subpath is lines and circular arcs; a curve or an elliptical arc is never flattened to fit;
- a corner between two lines has a miter ratio within the style's limit **and** within `1 / sin(22.5 degrees)` = 2.613
  (an interior angle of at least 45 degrees). The format's own corner rule is only documented by the readers that
  reproduce it (one clamps a nearly straight corner, none states a limit), so the sink writes a corner natively only in the
  range where the miter is unambiguous. An exact reversal and a zero-length segment have no tangent and fail the test;
- an arc meets its neighbor tangentially, within 2^-40 of a unit cross product, so that no corner is drawn there;
- a subpath that is a point draws nothing, as a butt cap draws nothing of a point;
- an open full turn is not a polyline (two butt ends are not a join); a closed one is two bulges of one half turn each;
- an arc of more than a half turn is split at its middle, so that no bulge exceeds one in magnitude;
- a width profile is written only along line segments, without a jump (two stops at one position with different factors),
  without a segment whose width is zero at both ends (a polyline draws a hairline there and the stroke draws nothing), and,
  for a closed subpath, with equal widths where it joins itself. Every stop strictly inside a segment is a vertex with the
  profile's width there; positions are model arc lengths (SW3), so under a map of scale `s` a stop at model position `p` is
  at DXF distance `s p`. The expansion in shape-geometry measures a position on its flattened centerline in 26.6 integers,
  so its own positions differ from these exact ones by at most the lattice's quantization; the oracle's probes avoid
  boundaries by more than that;
- a constant width, or a profile whose factors are all equal, is one tag (group 43) and not widths at each vertex.

The sink composes the target's map with the y flip once per render, so a coordinate, a width and a profile position are
all the one composed map's: `flip . target . instances . item`.

**Dashes.** The caps claim `DASH`, and a dashed stroke is written as the same polylines with a **linetype**: a record in
the LTYPE table named `D` and the 16 hex digits of a hash of its elements, each element a length in DXF units (the style's
lengths times the composed map's scale), positive a dash and negative a space. The style's `dash_offset` is a rotation of
the cycle (the pattern at distance `s` along a subpath is the cycle at `offset + s`, the offset reduced by the floored
remainder, which may be negative): the first element is what remains of the element the offset falls in, and what was cut
from it ends the list, so a stroke of dashes `[4, 2]` at offset 5 has the elements `[-1, 4, -1]`. The polyline sets
PLINEGEN, so the pattern runs on through the vertices and around a closed polyline's join, which is SVG's dashing of one
subpath; each subpath is its own entity and starts its pattern again. Equal patterns share one record and a stroke that is
not written leaves none behind. Only patterns every length of which is positive are linetypes: a zero length is a dot,
which a linetype draws and a butt-capped wide stroke does not, and a pattern that continues across subpaths is not a
feature the caps claim (`DASH_PATH_SCOPE`). The linetype is read by ezdxf, and its dashes are compared with the intervals
of shape-geometry's own dash definition for the same style (`gshgeom_stroke_dash_each`): the oracle walks the cycle along
the centerline and the two must agree to 1e-9. What no available reader draws, and the oracle therefore does not check, is
how a wide polyline looks at a corner inside a dash or where a dash cuts a join: that rests on the format's rule for a
linetype on a polyline, as the corner claim does.

**What a polyline does not state is expanded.** The caps claim `STROKE_EXPAND`. A stroke with a feature the polylines do
not emit (round and bevel joins, round and square caps, dashes across subpaths, device width, alignment, an anisotropic
pen, a dot), and a stroke whose geometry fails the tests above (a curve, a sharp corner, an arc off the tangent), is
drawn as defined by its exact expansion (`src/dxf/expand.c`): shape-geometry expands it on a 26.6 lattice, the composed map
scaled by the power of two that fits the stroke's extent in 2^22 lattice units (so a stroke 100000 units long keeps a
precision of 1/2048 of a unit), the tolerance being the sink's (`GSHDXF_Config.tolerance`; curves are flattened here and
nowhere else, as the expansion defines them), a device width and its dashes in CSS pixels of the target unit. The pieces
overlap, which a HATCH cannot state (odd parity hollows an overlap); separate opaque hatches of one color can, so **each
piece is one HATCH** of one polygonal loop, every one checked simple. A **translucent** stroke (overlaps would darken), an
**inside or outside** alignment (a clip) and a piece not provably simple are refused, `REGION`; an expansion past a
limit is `RESOURCE_LIMIT`. Nothing of a refused stroke is written. Oracle: round joins and caps, a cubic, dashes with
round caps and a device width are read back through ezdxf (each hatch its own odd-parity fill, the drawing their union)
against probes of the same expansion; the control moves one vertex and is rejected.

## Linetypes with text

The caps also claim `LINETYPE`. A stroke whose style names a linetype resource is drawn, when a polyline states it, as the same
`LWPOLYLINE`s naming an `LTYPE` record that has the resource's elements in order: a dash is a positive length, a space a negative
one, a dot a zero, and a text a zero-length element (group 74 bit 2) with its string (9), scale (46), rotation (50), offsets
(44, 45) and the handle (340) of a `STYLE` record of the name its element gives. Lengths, scales and offsets are scaled by the
composed map's scale. The record's name is the resource's, with the characters a table name cannot hold made `_`, and made
unique among the file's linetypes (case blind, and never `ByBlock`, `ByLayer`, `Continuous` or the shape of a pattern's
`D<hex>` name) by a numeric suffix; equal content is one record, and a name two different linetypes share names the first one
as it is. A linetype of dashes alone is the ordinary dash pattern: it is lowered by the scene and written as any array.

The scene's y axis points down and DXF's up, so under a reflecting map the file's relative rotation is the opposite of the
element's and its y offset changes sign; an absolute rotation adds the map's own rotation (the angle of the image of the x axis).
A text style with a name other than `Standard` gets a `STYLE` record of its own (case blind), with no font file of its own, so a
reader falls back as it does for any style whose font is missing; the handle seed is past all of them.

**Refused, never drawn without its text** (`STROKE_STYLE`, by the sink while drawing): a stroke whose linetype has a **shape**
element (a DXF shape element is a number in a font file this sink does not read), an **upright** text (a DXF linetype states a
relative or an absolute rotation, not "keep readable"), a number the map's scale takes out of range, and any stroke that has
text but cannot be written as a polyline (a round join, an anisotropic pen, a corner past the miter limit): an expansion would
draw the stroke without the text, so there is none. Nothing of a refused stroke stays, its linetype and styles included.
Text strings are decoded from UTF-8 and written as `\U+XXXX` escapes (a code point past the plane as its surrogate pair, a
byte that is no UTF-8 as U+FFFD); this holds for every string the writer emits.

Oracle: ezdxf reads the complex linetype as complex, with its text, the text element's flags and a style handle that names the
style given, and the pattern's dashes are the scene's; controls change the text and the style handle and are rejected.

## Fills

A fill is a solid `HATCH` whose boundary paths are the path's subpaths (each closed, as a fill closes it), written in
the format's normal style: odd parity from the outermost loop in. A hatch's loops must be simple and must not cross or
touch one another, so a fill is written only when its region is **exactly** that hatch; the test is `src/dxf/region.c`
and its verdict is one of three:

- **exact**: every loop is simple, the loops are apart, and under the nonzero rule each nested loop is wound opposite to
  the loop that immediately contains it (then the winding number is 0 or one sign of 1 everywhere and "nonzero" is
  "odd"). Even-odd needs no orientation. The hatch is written.
- **not provably exact**: a loop crosses itself or another, two loops touch or come within the test's margin, a spike, or
  a nested loop wound as its container under nonzero (winding 2, which odd parity would hollow). The fill is **refused**,
  reason `REGION` (new in shape-scene, reported by the sink because only the geometry decides it). It is never written as
  a neighboring region.
- **too large to certify**: more than 4096 flattened edges. Refused as `RESOURCE_LIMIT`.

The test is sufficient and not necessary: loops are flattened at a tolerance of 2^-14 of the path's diagonal (lines
themselves, arcs by their angle, polynomial curves until their inner control points are within tolerance of the chord,
rational curves at 128 parameters, the one sampled case), non-neighboring edges must be farther apart than four
tolerances (a curve lies within one tolerance of its chord, so curves whose chords are that far apart cannot touch), and
containment is decided on one vertex of the inner loop. A region that is valid but fails the test is refused, not
approximated. Loops of one or two points, and loops whose points are all on one line (decided exactly), cover nothing and
are not written. A plane has no boundary and is refused `REGION`.

**Glyph runs.** A fill of a glyph run, from outlines or from a bound face whose font the caps accept (`GLYPHS_FROM_FONT`), is
one region: its glyphs' outlines placed in the run's model space as one path, which is then filled exactly as a path is,
under the fill's rule and map. Glyphs that overlap each other do not form simple loops the certification can prove; under one **solid opaque** color painting
them one over another gives the same picture as their union, so each glyph is then filled on its own (placed by its own map),
and under a translucent or hatch paint, where the overlap would darken or double, the fill is refused `REGION`; a glyph the face cannot give is left out and reported as a refused
`GLYPH_UNAVAILABLE` entry for that glyph, the rest of the run drawn. A stroke of a glyph run is still refused by the planning
pass (`STROKE_CENTERLINE`): the caps do not claim `STROKE_RUNS`.

The boundary path of each loop keeps the segments exactly: a loop of lines and circular arcs is a polyline path (vertices
and bulges, an arc past a half turn split at its middle); any other loop is an edge path of line, circular arc, elliptical
arc (major axis from the conjugate half-diameters, minor over major, parameters in the format's counterclockwise sense) and
spline edges (a Bezier span of degree 2 or 3, rational with its weights). Nothing is flattened. A clockwise arc or ellipse
edge is stored by the complementary angles with its counterclockwise flag clear, as the readers read it.

## Hatch paints

A fill painted with a hatch resource (shape-scene's hatch.h) is a HATCH whose pattern is the hatch's families, over the same
boundary loops and the same exactness test as a solid fill. The sink claims `HATCH`. The families are carried through the
composed map `flip . target . instances . item . hatch` and written as DXF pattern definition lines (groups 53, 43 to 46,
79, 49), with the entity's own pattern angle 0 and scale 1 so that the lines carry the whole map: a line's direction is the
mapped direction of its hatch-space direction, its base point the mapped origin, its dash lengths the hatch-space lengths
times the length of the mapped unit direction, and its step to the next line is the mapped step vector `along u + across n`
read in the mapped line's own frame (so a mirror, which the y flip is, makes the across offset negative: the same set of
lines). A family whose across offset is 0 draws nothing (the plan's notice) and is left out; a hatch with none writes
nothing. `nesting` is group 75: the rule (0), the outer ring (1) or everything inside it (2); the second and third need
only simple, separate loops, the first the same test as a solid fill.

**The pen.** A DXF hatch has no geometric line width: its lines are drawn with the entity's lineweight (group 370, in
hundredths of a millimetre, one of 24 values). The scene's pen is a width, so the hatch is written only when the pen's width,
scaled by the item's map and converted to millimetres (an inch is 25.4, a point 25.4/72, a CSS pixel 25.4/96), is exactly
one of those values: the lineweight is then the pen. Any other width is refused, `STROKE_STYLE`. So is a cap other than
butt (the shared required-features test, as for a stroke), and a family with a dot (a zero element: a butt-capped line
draws nothing of it and a pattern draws a point). The style cannot carry dashes, a profile or an alignment (the hatch
resource refuses them).

**Verification.** The oracle takes the pieces shape-geometry's own hatch definition draws over the region (the pattern lines
trimmed to it, dashed) and requires, in the file read by ezdxf, that the midpoint of every piece is on a dash of some
pattern line and inside the boundary (by odd parity), and that the drawing does not run on past a piece's end; it fails on a
hatch with the wrong spacing and on one with a wrong dash. The fixtures are a diagonal family over a rectangle, two
families (one dashed, in a hatch map that scales and turns) over a circle, and a ring with a hole. What is not checked is
how a reader trims a dash at a boundary corner or draws a line of the lineweight on screen.

## Colors

A color is `0x00RRGGBB` true color (group 420) with its alpha as entity transparency (group 440, `0x02000000 | alpha`).
A color in another space is converted to sRGB (decode, gamut through XYZ, encode) and clamped to the gamut: the format has
no wider gamut, so a color outside it is the one place a color is not exact. ACI indices are written only where the file
means one color to every reader. The palette an index names belongs to the reader: two independent readers (ezdxf and
LibreOffice, `tools/check-aci-readers.py`) draw the same color for only 33 of 255 indices (1 to 6, 8, 9, the
full-saturation color of each of the 24 hues, and 255), index 7 is white or black by the reader's background, and the
tints and shades differ (index 12 is 165,0,0 in one and 204,0,0 in the other). The table in `src/dxf/aci_table.h` holds
exactly those 33, generated from ezdxf's table by `tools/gen-aci.py`, and the sink writes any other color as true color.

## Oracles

`make check-oracle` renders fixtures (`tools/oracle-fixtures.c`) and the golden scene, and reads them with two readers.

- **ezdxf's strict reader**: the file must load, its audit must find no error, its handles must be unique and its
  entities must be the expected ones. For a stroke the reader constructs the region its polylines draw (its own mitering
  of corners, per-vertex widths and bulges) and every probe point must agree with shape-geometry's exact expansion of the
  same centerline and style, tested by its own hit test, at points whose answer is the same at the point and at eight
  points 0.03 units around it. Every fixture agrees (a line, an elbow, a closed rectangle, a taper with a 135 degree
  corner, a swell with a stop in a segment and a quarter turn, a line-arc-line with a half circle). A HATCH is read as its
  boundary paths filled by odd parity (the reader's own conversion of polyline paths, arc, ellipse and spline edges), and
  every probe must agree with the fill's rule over the same path flattened by shape-geometry: a square with a hole, a
  rounded rectangle, a circle, a turned ellipse, a path of a cubic and a rational quadratic, two separate loops, half
  discs closed by a cubic in each sense of arc (the stored complementary angles), and elliptical sectors in each sense.
- **LibreOffice** (headless, to SVG): it draws the file's *centerline*, scaled to fit its page, and the check requires
  the expected vertices and box. **Recorded disagreements**: LibreOffice does not draw a polyline's segment widths (it
  strokes the centerline), and it draws the *chords* of a wide polyline's bulge segments, not their arcs; both are facts
  about its import, observed on these files, and the bulge fixture is skipped for it with that reason printed. The
  ACI table is also LibreOffice's (it draws index 7 dark).
- `tools/check-oracle-fails.sh` shows each oracle failing on a changed version, a duplicate handle, a truncated file, a
  line drawn wider than the scene says and an elbow with a moved corner, and accepting the unchanged copy.

Not checked: AutoCAD, whose corner and width rules are what the polyline's miter claim rests on. The claim is limited to
the range where the two readers' constructions and the format's documented behavior agree (the corner tests above), and
the first reader that has AutoCAD's own rendering available should be run over the fixtures before the claim widens.

## Fuzzing and coverage

`tests/fuzz/fuzz_dxf.c` is one fuzz target for the whole render: bytes choose the sink's configuration (color mode, a byte
limit that may be tiny, a tolerance), the target's unit and map, strict or not, which write of the stream fails and which
allocation fails, and then build a list of up to sixteen items (fills and strokes of paths with lines, quadratics, cubics,
bulge arcs, closes and several subpaths; every join, cap, alignment, dashes, linetypes with text, width profiles; hatch
fills; groups of every opacity and clips; maps that mirror, turn, scale or are singular). After the render the target
checks that the result is one a stream target may return, that what was written is a complete, well-formed document (an
even number of lines, an integer code on every other line, sections in order, `EOF` last, every handle unique, only
polylines and hatches as entities), that the same render again writes the same bytes, and that nothing leaks.

`make fuzz-replay` (part of `make test`) feeds every file of `tests/fuzz/corpus/dxf/` once through that entry point in the
ordinary build, and fails on no input and on a corpus that never reaches an outcome it names (a strict refusal, the byte
limit, a failed write, a failed allocation, a polyline, a hatch, a linetype with text). `tools/gen-fuzz-corpus.py` writes
the corpus deterministically and `make check-fuzz-corpus` fails if the committed files differ. `make fuzz` builds the
libFuzzer target with AddressSanitizer and UndefinedBehaviorSanitizer (it needs clang) and runs it for `FUZZ_TIME` seconds.

The first runs found two defects in the writer, both now tests: an arc under a singular map (an arc cannot state a segment;
its image is now built from the arc's curve pieces) and a drawing verb after a close (the model path begins a new subpath at
the closed one's start; the writer called that an internal error), and one undefined behavior a sanitizer saw (an offset from
a null segment array for a path of one move).

`make coverage` builds instrumented, runs the unit tests and reports line coverage per source file.
