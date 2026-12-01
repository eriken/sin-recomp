# SiN model layout notes

These layouts were inferred from this retail disc and bounds-checked across its 335 SBM and 1,714 SAM files. They are implementation notes, not an official specification. All integer/float fields described here are little endian. Offsets below are bytes; unused fields are not assigned speculative semantics.

## SBM version 1

| Offset | Field |
|---|---|
| 0 | Four bytes `SBM ` |
| 4 | uint32 version, 1 |
| 8 | uint32 vertex count |
| 12 | uint32 texture-coordinate count |
| 16 | uint32 group count |
| 20 | uint32 absolute UV-array offset |
| 24 | uint32 file-end offset |
| 28 | Group records, 24 bytes each |

UVs are two float32 values per coordinate. Each group record has six 32-bit fields: numeric group ID, triangle count, GL-command word count, command offset, triangle offset and group end offset. The last three offsets are relative to the beginning of that group's 24-byte record, not the file start.

A triangle is 16 bytes: three uint16 vertex indexes, three uint16 UV indexes and four unused bytes. The preview ignores the last four bytes. GL commands use a signed int32 fan/strip count followed by that many (float32 U, float32 V, uint32 vertex) triples and a final zero count. The reader validates command termination and that the summed strip/fan triangle count agrees with the explicit triangle array. Rendering uses the explicit triangles.

## SAM version 1

| Offset | Field |
|---|---|
| 0 | Four bytes `SAM ` |
| 4 | uint32 version, 1 |
| 8–71 | Name/reserved bytes; not used |
| 72–107 | Global transform/movement metadata; not used |
| 108 | float32 clip duration |
| 112 | uint32 vertex count |
| 116 | uint32 frame count |
| 120 | uint32 absolute frame-table offset |
| 124 | uint32 file-end offset |

Each frame record is 44 bytes. Bytes 0–11 contain three movement-like float32 values (retained but not applied). Byte 12 is the frame timestamp. Bytes 16–27 contain signed XYZ scale, 28–39 XYZ translation, and 40 a uint32 vertex-data offset relative to that frame record.

Vertex records are four bytes: quantized X, Y, Z and a normal code. Position is quantizedXYZ * frameScale + frameTranslation. Negative scales are valid. The preview derives face normals from the decoded triangles and ignores the encoded normal code. Frame timestamps are validated in increasing order below duration. The final frame interpolates into the first over the remaining duration.

## SDEF and TGA

The limited SDEF reader recognizes path, scale, origin, a base .sbm filename, normal skin and named .sam references before the first ! section. It removes comments and normalizes case/backslashes for archive lookup. No initialization, client/server or frame commands are executed. Only pl_blade, rat and magnum definitions have been checked end to end.

The skin reader supports indexed 8-bit TGA with 24/32-bit palette entries and uncompressed/RLE true-color 24/32-bit TGA. Nonzero palette origins and both image-origin direction bits are handled. The current model renderer uses RGB as an opaque material; alpha/material behavior remains unfinished.

## 0.10 additions

The declaration reader also accepts bare .tga and .sam entries used by scenery. The first bare skin is the default; a bare animation is named from its filename stem. The bank catalog additionally checks 36 definitions, with missing optional clip references reported and omitted. Root-motion-like frame vectors are supplied to the native host after definition-scale conversion; they are not applied to the world placement of visual stand-ins.
