# XenonFin UI specification (4:3 only for now)

The full reference layout numbers from the project brief are preserved here so
they survive session resets. Reference images in `docs/ui_reference/` win over
these numbers where they conflict; if an image is missing, use the numbers.

Design in 640x480 units inside the SafeRect, scaled into the 960x720 4:3
region. ALL layout constants live in `src/ui/theme.ini`, generated into
`theme.h`; the layout table is keyed by aspect (only `aspect.4x3` is filled).

## Global style
- Panels: slate `#38444F` ~85% alpha, lighter 1-2 px top edge `#6B7C8A` 50%,
  1 px border `#5B6A77` 50%, soft shadow, radius ~4 px.
- Selected row: green gloss `#9BD044` top to `#4E9A12` bottom, white gloss
  overlay top half ~22%, lighter 2 px top edge, radius ~4 px.
- Text: primary `#FFFFFF`, secondary `#AEB9C3`, disabled `#7C8791`.
  Progress bar: track `#2E2E2E`, fill `#6BBF2A`.
- Font: Lato (OFL), regular/semibold/light, ASCII + Latin-1, baked offline.
  Heading 30 px light, panel title 20 px, row title 17 px, row subtitle 14 px,
  legend 14 px; never below 14 px; never 1 px horizontal lines (480i).
- Home background: soft grey vertical gradient, darker floor band 52-58% H.
  List/detail: item backdrop (or poster) darkened ~45% with vignette and a
  cheap blur computed once per screen.
- Header: title top-left x ~4% W, y ~6% H, h ~3.6% H, white light, shadow.
  Footer legend at y ~91% H, x ~4% W: glossy circular buttons A green, B red,
  X blue, Y yellow (~4% H diameter) then white labels; "N of M" counter above.
  Xbox sphere bottom right ~7% W (x 87-94%, y 86-95%), procedural or own asset,
  with 3 elliptical ripple rings from its base every ~2.5 s, ~1.5 s ease-out.
- Motion: screen transitions 250 ms ease-out (panels slide ~6% W + fade),
  focus 120 ms, carousel 220 ms, smooth scrolling, 60 fps menus;
  log frame-time avg/max at most 1 Hz.

## Home (`concept_home_4x3.png`, measured in the 1384x1028 mockup)
- Header stack x ~4% W: "Movies" small grey, "Recently Added" medium,
  "Continue Watching" large bold white at y ~6.6% / 12.5% / 19.3% H;
  up/down changes rail. "XENONFIN v0.1" right-aligned top right (bold).
- Carousel centred at ~51% H. Card x ranges % W: [3.9-29.6], [30.0-52.5],
  [53.0-72.4], [72.8-89.3], [89.7-100 clipped]. Heights % H: 51.8, 45.6,
  39.3, 33.4, 28.5 (each ~0.86-0.88 of previous). Gaps ~0.4% W, radius ~2% H.
  Progress bar inside bottom of cards with progress: h ~2.3% H, inset ~1.5% W.
  Cards dim with distance from focus.
- Info line at y ~81% H: "1 of 11 | Sample Show | Season 1 | Episode 4 | 18+",
  2 px separators, text >= 14 px. Legend at y ~92% H.
- Rails: Continue Watching (resume), Recently Added, Next Up, Libraries.
  A on movie = detail; A on series = seasons; Y = play/resume directly.

## List / panel screens (`nxe_game_library.jpeg`, units of H)
- Left panel x 0.12H-0.75H (~9-56% W), y 0.134H-0.834H; title top-left;
  rows ~0.103H tall, 2 px dark separators; row = thumbnail ~0.09H + white
  title + grey subtitle; selected row full-width green gloss.
- Right panel x 0.77H-1.23H (~58-92% W), y 0.19H-0.78H, slightly lower and
  layered behind the left panel (cascade), own title/rows/detail.
  Heading x ~0.123H, y 0.058H-0.098H.
- Series screen: heading = series title; left "Seasons" (season poster,
  "Season N", "X episodes", unwatched count/check); right series details
  (small poster, overview, genres, rating, Resume S1 E4 / Play from start /
  Mark all watched); backdrop background. A season opens episodes: left rows
  with 16:9 thumbs (~0.2H wide), "E4 - Title", runtime, progress/watched check
  (row ~0.135H, ~4 visible, scrolling); right focused episode details.
  Y plays, B back with reverse transition.
- Movie detail: same two-panel language; left actions Play/Resume/Start over,
  Audio, Subtitles, Mark watched; right poster and details.

## Playback controls (`dvd_controls.png`)
- Bar bottom y ~80-90% H, ~90% safe width: near-black translucent rounded bar
  `#0B0F12` ~80%, 2 px `#3A444C` border; 10 rounded-square buttons ~50x42 px
  at 640x480, dark gradient `#2A3036` to `#1B1F23`, 2 px border, icons
  `#D8DDE1`; focused button green gloss with white icon. Under the bar a
  smaller rounded tab shows the focused label in white >= 16 px.
- Order: Pause/Play, Previous (chapter or previous episode), Rewind (-30 s),
  Stop, Fast-forward (+30 s), Next (chapter or next episode), Chapters (film),
  Audio (speaker), More (...: subtitles, A/V offset, aspect, quality), Info (i).
  Disabled buttons dimmed. Icons procedural or permissive icon set.
- Any button press shows the bar; D-pad left/right moves focus, A activates,
  B hides the bar (when hidden: stop and return); auto-hide after 5 s with
  150 ms fade. Shortcuts while hidden: A pause/resume (also shows bar),
  LB/RB -30/+30 s, LT/RT previous/next, Y info, X subtitles on/off.
  While visible: progress bar with elapsed/remaining and buffer indicator
  above the bar. Document the mapping in a settings help line.

## Verification rule
A screen is visually good only after a console screenshot comparison against
the PC golden image plus user confirmation in FOR MY REVIEW. Log-only smoke
tests cannot verify anything visual.
