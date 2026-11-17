# Ghoti.io Shape DXF

A DXF writer sink for the shape family: a [`shape-scene`](https://github.com/Ghoti-io/shape-scene) list is
written as an ASCII DXF drawing (R2000, AutoCAD release 15, and later readers). It is part of the
[Ghoti.io suite](https://github.com/Ghoti-io/suite).

## What is implemented

- `gshdxf_sink_create` makes a `shape-scene` sink for a `STREAM` target whose unit is stated (millimetres, inches,
  pixels or points). The document's frame is complete and valid: `HEADER` (`$ACADVER`, `$INSUNITS`, `$MEASUREMENT`,
  the extents, the handle seed), `TABLES` (`VPORT`, `LTYPE`, `LAYER`, `STYLE`, `VIEW`, `UCS`, `APPID`, `DIMSTYLE`,
  `BLOCK_RECORD`), `BLOCKS`, `ENTITIES` and `OBJECTS`, with every handle unique and every owner present. The output is
  deterministic: its bytes depend on the list, the target and the request only, and `gshdxf_sink_output_hash` gives the
  FNV-1a 64 of them.
- Numbers are written as the shortest decimal that reads back as the same `double`, in positional notation, in the C
  locale's spelling whatever the process's locale is.
- What the sink does not write it declines through the caps and the report, never silently: see
  [documentation/design.md](documentation/design.md) for what is native, what is expanded and what is refused.

## Building

`make test` builds the library and runs the tests and the gates shared by the shape family. The independent reader
(`make check-oracle`) needs Python with `ezdxf`; `PYTHON=` names an interpreter that has it, and
`GSHDXF_ORACLE_REQUIRED=1` makes its absence a failure instead of a reported skip.

## License

LGPL-3.0-only. Patches are not being accepted at this time (see CONTRIBUTING.md).
