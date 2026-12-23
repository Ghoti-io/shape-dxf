# Ghoti.io Shape DXF

Write a 2D drawing to a DXF file, the format CAD programs exchange. Lines, arcs,
line widths, dashes, hatches and filled areas stay as real CAD objects, so a
circle arrives as arcs and not as hundreds of short lines.

It only writes DXF; it does not read it. It is written in C17, works from C++,
and is part of the [Ghoti.io suite](https://github.com/Ghoti-io/suite).

## Which shape library do I need?

[Shape Geometry](https://github.com/Ghoti-io/shape-geometry) describes single
shapes. [Shape Scene](https://github.com/Ghoti-io/shape-scene) arranges them into
a picture with colors and strokes. Shape DXF is an output: it writes that picture
to a CAD file. [Shape CPU](https://github.com/Ghoti-io/shape-cpu) is another
output, which draws the same picture as pixels.

You describe your drawing with Shape Scene, so you use its functions as well as
these. Installing Shape DXF brings both of the others with it.

## A first look

This program, `plate.c`, writes a 60 by 40 mm plate with a round hole to
`plate.dxf`:

```c
#include <ghoti.io/shape-dxf/shape-dxf.h>
#include <ghoti.io/shape-scene/shape-scene.h>
#include <stdio.h>

// Describe the drawing: two outlines, 0.5 mm wide.
static GSHSCENE_Result describe(GSHSCENE_Store * store, GSHSCENE_List * list) {
  const GSHSCENE_Resource * plate = NULL;
  const GSHSCENE_Resource * hole = NULL;
  const GSHSCENE_Resource * line = NULL;
  GSHSCENE_Primitive plate_shape = {
      .kind = GSHSCENE_PRIMITIVE_RECT, .w = 60, .h = 40};
  GSHSCENE_Primitive hole_shape = {.kind = GSHSCENE_PRIMITIVE_ELLIPSE,
      .cx = 30, .cy = 20, .rx = 10, .ry = 10};
  GSHSCENE_Paint red = {.kind = GSHSCENE_PAINT_SOLID, .rgba = {1, 0, 0, 1}};
  GSHSCENE_Stroke_Style style;
  gshscene_stroke_style_init(&style);
  style.width = 0.5;

  GSHSCENE_Result r =
      gshscene_store_intern_primitive(store, &plate_shape, &plate);
  if (r == GSHSCENE_OK) {
    r = gshscene_store_intern_primitive(store, &hole_shape, &hole);
  }
  if (r == GSHSCENE_OK) {
    r = gshscene_store_intern_stroke_style(store, &style, &line);
  }
  if (r == GSHSCENE_OK) {
    r = gshscene_list_stroke(list, plate, line, NULL, &red, 0, 0);
  }
  if (r == GSHSCENE_OK) {
    r = gshscene_list_stroke(list, hole, line, NULL, &red, 0, 0);
  }
  if (r == GSHSCENE_OK) {
    r = gshscene_list_close(list);
  }
  gshscene_resource_release(line);
  gshscene_resource_release(hole);
  gshscene_resource_release(plate);
  return r;
}

// Shape DXF hands its output to a function of yours, a piece at a time.
static GSHSCENE_Result write_file(void * file, const void * bytes, size_t n) {
  return fwrite(bytes, 1, n, file) == n ? GSHSCENE_OK : GSHSCENE_ERR_IO;
}

int main(void) {
  GSHSCENE_Store * store = NULL;
  GSHSCENE_List * list = NULL;
  GSHSCENE_Report * report = NULL;
  GSHSCENE_Sink * sink = NULL;
  FILE * file = fopen("plate.dxf", "wb");
  int ok = 0;

  if (file && gshscene_store_create(NULL, NULL, &store) == GSHSCENE_OK
      && gshscene_list_create(NULL, NULL, store, &list) == GSHSCENE_OK
      && gshscene_report_create(NULL, NULL, &report) == GSHSCENE_OK
      && gshdxf_sink_create(NULL, NULL, NULL, &sink) == GSHDXF_OK
      && describe(store, list) == GSHSCENE_OK) {
    GSHSCENE_Writer writer = {.write = write_file, .ctx = file};
    GSHSCENE_Target target = {.kind = GSHSCENE_TARGET_STREAM,
        .surface = &writer, .unit = GSHSCENE_UNIT_MILLIMETER};
    GSHSCENE_Render_Request request = {.list = list, .target = &target,
        .report = report, .flags = GSHSCENE_RENDER_STRICT};
    ok = gshscene_sink_render(sink, &request) == GSHSCENE_OK;
  }
  if (file) {
    ok = fclose(file) == 0 && ok;
  }
  puts(ok ? "saved plate.dxf" : "something went wrong");

  gshscene_sink_destroy(sink);
  gshscene_report_destroy(report);
  gshscene_list_destroy(list);
  gshscene_store_destroy(store);
  return ok ? 0 : 1;
}
```

It prints:

```
saved plate.dxf
```

## Get it

Shape DXF comes with the Ghoti.io suite. Follow the
[suite's instructions](https://github.com/Ghoti-io/suite) to build and install
the libraries, then compile your program with:

```bash
cc -o plate plate.c $(pkg-config --cflags --libs ghoti.io-shape-dxf-0)
```

The suite's "Use a library in your program" section covers the setup this
command needs.

## What's in the box

The library adds one output to Shape Scene, in
[`sink.h`](include/ghoti.io/shape-dxf/sink.h):

| I want to... | Start with |
| --- | --- |
| Write a drawing as DXF | `gshdxf_sink_create()` |
| Choose how colors are written, or the precision of curves | `gshdxf_config_default()` |
| Check that a drawing has not changed, in a test | `gshdxf_sink_output_hash()` |

Everything else, from shapes to starting the export, is in
[Shape Scene](https://github.com/Ghoti-io/shape-scene#whats-in-the-box).

### What can go into the file

| In your picture | In the DXF file |
| --- | --- |
| A stroke of lines and circular arcs, with square corners and flat ends | A polyline with its width and dashes |
| Any other solid stroke, such as round corners or a curve | A set of filled areas with the same outline |
| A fill, or filled text | A solid hatch |
| A hatch pattern | A pattern hatch |
| Color and transparency | True color and transparency, or a color number where that is exact |
| Gradients, images, repeated tiles, clips, masks, filters, blend modes | Not written |

## Good to know

- **Read the report, or be strict.** DXF cannot say everything a picture can. What
  it cannot say is left out, never replaced with something else. The call still
  returns `GSHSCENE_OK` unless you set `GSHSCENE_RENDER_STRICT`, as above.
- **Set the unit.** It is required. Millimeters and inches are recorded in the
  file. Pixels and points are written as "no unit", because DXF has neither.
- **Keep y pointing down.** DXF points it up, and the library flips it for you.
- **Some fills are refused.** A shape whose outline crosses or touches itself
  cannot be written as one DXF hatch, so it is left out and reported.
- **Hatch lines come in 24 widths.** DXF has a fixed set, up to 2.11 mm. A hatch
  with any other line width is left out and reported.
- **Your write function is called at the end,** after the whole file has been
  built in memory. Return anything but `GSHSCENE_OK` to stop with that error.

## Learn more

[Design](documentation/design.md) lists exactly what is written, how, and why the
rest is refused. For the full reference, run `make docs` and open
`docs/html/index.html`. [`examples/document.c`](examples/document.c) writes a
drawing to memory.

## Platforms and status

Shape DXF has not had its first release, so its API can still change. Everything
listed above works. It writes text DXF for AutoCAD 2000 and later. The files are
checked with two independent readers, ezdxf and LibreOffice. They have not been
tried in AutoCAD.

| Platform | State |
| --- | --- |
| Linux | The main platform, tested with every change |
| Windows | Built with MinGW and tested under Wine, not on Windows itself |
| macOS | Has build support, but no confirmed test results |

## Working on Shape DXF

Shape DXF needs these libraries, which the suite installs for you:

- [Shape Scene](https://github.com/Ghoti-io/shape-scene), for the picture
- [Shape Geometry](https://github.com/Ghoti-io/shape-geometry), for the outlines
- [Color](https://github.com/Ghoti-io/color), [Math](https://github.com/Ghoti-io/math)
  and [Image](https://github.com/Ghoti-io/image), which those two build on
- [CUtil](https://github.com/Ghoti-io/cutil), for memory allocation

The tests also need [GoogleTest](https://github.com/google/googletest) and
Python 3.

From the directory that holds `suite/` and `libs/`, after a local install:

```bash
export PKG_CONFIG_PATH="$PWD/.local/share/pkgconfig"
make -C libs/shape-dxf test PREFIX="$PWD/.local"
```

| Command | What it does |
| --- | --- |
| `make test` | Runs the tests and the build checks |
| `make test-asan` | Runs them with memory and undefined-behavior checks |
| `make run-examples` | Builds and runs the example program |
| `make check-oracle` | Reads the files back with [ezdxf](https://ezdxf.mozman.at/), which is skipped without it. Set `PYTHON` to choose a Python that has it. |
| `make help` | Lists everything else |

## License

LGPL-3.0-only. See [COPYING.LESSER](COPYING.LESSER) for the license, and
[COPYING](COPYING) for the GPL text it is written as additional permissions
on top of.

Contributions are not being accepted at this time; see
[CONTRIBUTING.md](CONTRIBUTING.md) for what is useful instead.
