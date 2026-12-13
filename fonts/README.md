# Fonts

Each font is a BDF file here plus a generated header in `include/` (`bdf_font_t`, drawn by
`BDFFont`, which uses each glyph's own advance width, so proportional fonts work too).

| Header | Font | Size (w x h, ascent/descent) | License |
| --- | --- | --- | --- |
| `6x10_font.h` | X11 misc-fixed | 6x10, 8/2 | public domain |
| `9x15_font.h`, `9x15B_font.h` | X11 misc-fixed | 9x15 | public domain |
| `spleen_5x8_font.h` | Spleen 2.1.0 | 5x8, 7/1 | BSD-2-Clause, `LICENSE-spleen` |
| `spleen_6x12_font.h` | Spleen 2.1.0 | 6x12, 9/3 | BSD-2-Clause |
| `spleen_8x16_font.h` | Spleen 2.1.0 | 8x16, 12/4 | BSD-2-Clause |
| `spleen_12x24_font.h` | Spleen 2.1.0 | 12x24, 19/5 | BSD-2-Clause |
| `spleen_16x32_font.h` | Spleen 2.1.0 | 16x32, 26/6 | BSD-2-Clause |

Spleen is by Frederic Cambus (https://github.com/fcambus/spleen). The `spleen-*.bdf` files here are
cut down to printable ASCII and Latin-1 (codes 32-126 and 160-255, which include the degree sign)
so the headers stay small; the 16x32 header is about 30 KB of flash, and only fonts you include
are linked. Keep `LICENSE-spleen` with them.

To add or regenerate a font (write to a scratch directory and copy just the font header, since the
tool also rewrites `font_common.h` next to its output):

```sh
python3 fonts/subset_bdf.py spleen-2.1.0/spleen-8x16.bdf fonts/spleen-8x16.bdf
python3 fonts/bdf_to_header.py fonts/spleen-8x16.bdf /tmp/spleen_8x16_font.h --name font_spleen_8x16
cp /tmp/spleen_8x16_font.h include/
```

```cpp
#include "BDFFont.h"
#include "spleen_8x16_font.h"
BDFFont big(font_spleen_8x16);
big.render(&canvas, "19:14", x, baselineY, RGB::White);
```
