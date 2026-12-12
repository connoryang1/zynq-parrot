# Firefox Graphite paragraph benchmark

Mozilla Firefox 162.0 on x86-64 Linux laid out SIL's Burmese sample paragraph in Padauk at a width of 640 CSS pixels. The first layout produced 13 lines at 24 px. Each of six pairs used two fresh headless Firefox profiles, alternating which mode ran first. The timer covers changing the font size and reading line rectangles. Font loading, browser startup and painting are outside the interval.

| Configuration | First layout | Repeat layout |
| --- | ---: | ---: |
| Firefox default, Graphite eligible | 16.95 ms | 3.405 ms |
| Graphite disabled, HarfBuzz fallback | 14.53 ms | 3.000 ms |

The first column takes the median across six profiles per mode. The second first takes the median across 20 layouts per profile at quarter-pixel increments from 24.25 to 29 px. Line rectangles reproduced across profiles within each mode. An untimed canvas rendering of three excerpts also reproduced within each mode and differed between modes. Changing the shaper changes the work and the output, so the timing difference cannot estimate sandbox overhead.

## Reproduction

Install Debian's fonts-sil-padauk package and unpack the official Mozilla Firefox 162.0 Linux x86-64 binary. The recorded run used build ID 20261202184225 on bp1. The compressed JSON records the font and paragraph hashes, individual times, line rectangles and excerpt pixel hashes.

```sh
taskset -c 0-3 python3 run.py /path/to/firefox/firefox layout.json --pairs 6
```

## Protected RPC and RLBox on the same FPGA

A subsequent experiment implemented synchronous font-table callbacks and ran both isolated versions of Graphite 1.3.15 on the same 20 MHz BlackParrot. On the Burmese paragraph above, shaped as one segment, protected RPC took **419 ms** for warm shaping and RLBox with Firefox-style whole-table callbacks took **1,307 ms** (3.12×). Every call matched all 739 reference glyph IDs and x/y positions. The FPGA comparison measures the isolated shaping library. The desktop experiment above measures paragraph layout inside the browser. [FPGA implementation, raw trials and measurement boundaries](https://github.com/connoryang1/zynq-parrot/tree/154d79995eb10e2dd088eb1c85100e1dcc786285/testing/graphite)

[Firefox Graphite shaper](https://github.com/mozilla-firefox/firefox/blob/FIREFOX_162_0_RELEASE/gfx/thebes/gfxGraphiteShaper.cpp) · [Firefox RLBox documentation](https://firefox-source-docs.mozilla.org/rlbox/index.html)
