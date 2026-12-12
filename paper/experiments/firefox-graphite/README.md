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

## Hardware comparison status

Upstream Graphite 1.3.15 cross-compiled to a static RISC-V library using the project's GCC 15.2 toolchain. This is a compile check. The existing BlackParrot library backend lacks the host callbacks used to obtain font tables in Gecko. Gecko can also request glyph advances from the host depending on the font. Preloading font tables in the worker is an alternative interface. A performance comparison would need to account for that setup and verify matching glyph IDs and positions on identical text runs before comparing cycles on the same processor. No protected Graphite execution is included in these timings.

[Firefox Graphite shaper](https://github.com/mozilla-firefox/firefox/blob/FIREFOX_162_0_RELEASE/gfx/thebes/gfxGraphiteShaper.cpp) · [Firefox RLBox documentation](https://firefox-source-docs.mozilla.org/rlbox/index.html)
