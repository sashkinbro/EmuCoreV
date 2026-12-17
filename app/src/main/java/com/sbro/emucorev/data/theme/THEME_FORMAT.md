# `.ecxtheme` structural fields

A theme package's `theme.json` (see `ThemePackage.kt`) carries colors plus a set of OPTIONAL
structural fields. Every field below may be omitted; the default reproduces the look of the theme's
`effects.style` exactly as before. Unknown keys are ignored (the parser uses `ignoreUnknownKeys`) and
unknown VALUES fall back to the default, so old apps open new packages and new apps open old ones.
`formatVersion` stays `1`. Values are case-insensitive; `-` and `_` are ignored (`double-border`,
`doubleBorder`, `DOUBLE_BORDER` are the same).

Structure fields are orthogonal to `effects.style` (the UiStyle: standard, neon, classic, luna, s60,
aero, metro, osd, pixel, terminal, paper, bubble) and to `shape` (corner style/scale). A variant other
than `default` REPLACES the painting that the UiStyle would do for that component only.

| Field | Values | Default |
|---|---|---|
| `components.card` | `default` `elevated` `outlined` `flat` `glass` `inset` `notched` `double` (alias `double-border`) `brutal` `holo` `ticket` `blueprint` `neumorph` `gradient` | `default` |
| `components.button` | `default` `filled` `outline` `soft` `gel` `raised3d` `underline` `bracket` `brutal` `pixel` `glow` | `default` |
| `components.chip` | `default` `pill` `square` `tag` | `default` |
| `components.switch` | `default` `track` `checkbox` `led` | `default` |
| `components.header` | `default` `solid` `gradient` `underline` `outlined` `glass` `large-title` | `default` |
| `borders.width` | number 0..3 (dp); absent = each style's own width, `0` removes card borders | absent |
| `borders.accentEdge` | `none` `left` `top` `bottom` (3dp stripe in accent1 on cards) | `none` |
| `background.pattern` | `none` `dots` `grid` `diagonal` `waves` `noise` `circuit` `hex` | `none` |
| `background.motion` | object `{type, speed, density, intensity}`; `type`: `none` `aurora` `starfield` `rain` `snow` `fireflies` `synthgrid` `waves` `bokeh` `coderain` `embers`; `speed` 0.25..3, `density` 0..1, `intensity` 0..1 | absent |
| `background.fit` | `crop` (keep proportions, trim edges) `stretch` (fill the screen exactly; for plain gradients) | `crop` |
| `background.shader` | object `{code, speed, intensity, fps, resolution}`: an AGSL live background (Android 13+); `speed` 0..3, `intensity` 0..1, `fps` 10..60, `resolution` 0.25..1 | absent |
| `typography.font` | `system` `rubik` `exo2` `monospace` `serif` `package` plus bundled `pixel` `spacemono` `lora` `oswald` | none (app font) |
| `typography.titleCase` | `none` `upper` (screen-header titles) | `none` |
| `typography.letterSpacing` | number -1..6 (sp), added to title/headline styles | `0` |
| `icons.container` | `default` (today's tinted rounded tile) `none` `circle` `squircle` `square` | `default` |

Notes per field:

* **card**: `elevated` shadow (opaque panels only); `outlined` translucent body + outline;
  `flat` no border/shadow; `glass` translucent + light border + top highlight; `inset` darkened body
  with inner top/left shade; `notched` accent triangle in the top-end corner; `double` outline plus an
  inner outline; `brutal` opaque slab with a thick ink outline and a hard accent shadow block (2dp on
  small panels); `holo` rim running through all three accents plus a faint diagonal sheen; `ticket`
  half-circle punches on both sides and a dashed inner rule; `blueprint` see-through body, dashed
  accent outline and corner registration ticks; `neumorph` soft extruded panel (light rim up-left, dark
  rim down-right); `gradient` diagonal accent wash. Notch, inner outline, ticket punches, blueprint
  ticks, gradient wash and accent edge are drawn only on card-sized panels (at least 96x40dp), never on
  icon boxes or chips. Full-bleed rectangular containers stay undecorated.
* **button**: applies to Button, FilledTonalButton and OutlinedButton; TextButton changes only for
  `underline` and `bracket`. `raised3d` adds a 3dp ledge below the button; `bracket` draws `[ ]`
  corner brackets; `underline` draws a bar under the label; `brutal` is a flat slab with a thick ink
  outline and a hard 3dp shadow; `pixel` has stepped 8-bit corners with a light top and dark bottom
  bevel line; `glow` adds a soft halo in the button's own colour. With no explicit `shape`, buttons follow the
  theme's corner style (square in classic/pixel/terminal when `shape.style` is `rounded`).
* **chip**: `tag` cuts the trailing corners. **switch**: `track` forces the Material switch even in
  styles that draw their own; `led` is a lit dot.
* **header**: `solid`/`gradient` paint a primary-colored bar with on-primary content; `underline` is a
  transparent bar with an accent rule; `large-title` is a taller bar with bigger title text.
* **background.pattern**: drawn once into a cached tile and tiled by a shader, above the screens at
  roughly 7-10% ink opacity, so it works with user backgrounds and `background.dim`.
* **background.motion**: an animated background drawn in code from the theme's primary, secondary,
  tertiary and onBackground colours, behind the library screen (over `background.webp` and its dim)
  when the user has no background of their own. It stands still with battery saver, with system
  animations off, or when the user turns it off in Settings. Older apps ignore the field.
* **background.shader**: an AGSL program (`half4 main(float2 fragCoord)`, y down, pixels) drawn over
  `background.webp` and its dim on the library screen, in place of `background.motion`. Android 12 and
  older, older apps, and a shader that fails to compile all use `background.motion` instead, so set both.
  The app binds only the uniforms the code declares:
  `float2 iResolution` (render size in px), `float iTime` (seconds x `speed`), `float iIntensity`,
  `float iDim` (`background.dim`), `float iDensity` (render px per dp), `float2 iImageSize`,
  `half4 cPrimary cSecondary cTertiary cInk cBackground` (theme colours, plain or `layout(color)`),
  `shader image` (`background.webp` placed exactly like the image layer, or the background colour).
  `resolution` renders at that fraction of the screen and scales up (default 0.5: four times cheaper);
  `fps` caps the frame rate (default 30). The code is capped at 24 000 characters. With battery saver,
  system animations off or live backgrounds off in Settings it shows the frame at 7.3 s.
* **fonts** (SIL OFL, licenses in `assets/licenses`): `pixel` Press Start 2P (shrunk to 75%),
  `spacemono` Space Mono, `lora` Lora (serif), `oswald` Oswald (condensed).

## Example 1: terminal, brutal

```json
{
  "typography": {"font": "spacemono", "titleCase": "upper", "letterSpacing": 1.5},
  "effects": {"style": "terminal", "scanlines": true},
  "shape": {"style": "square"},
  "components": {"card": "double-border", "button": "bracket", "chip": "square", "switch": "checkbox", "header": "underline"},
  "borders": {"width": 1, "accentEdge": "left"},
  "background": {"pattern": "grid"},
  "icons": {"container": "square"}
}
```

## Example 2: candy, soft and glossy

```json
{
  "dark": false,
  "shape": {"style": "rounded", "scale": 1.6},
  "typography": {"font": "lora"},
  "effects": {"style": "bubble"},
  "components": {"card": "elevated", "button": "gel", "chip": "pill", "switch": "led", "header": "large-title"},
  "borders": {"accentEdge": "bottom"},
  "background": {"pattern": "dots"},
  "icons": {"container": "circle"}
}
```

## Example 3: glass console, condensed type

```json
{
  "typography": {"font": "oswald", "titleCase": "upper", "letterSpacing": 0.8},
  "effects": {"style": "aero"},
  "shape": {"style": "cut", "scale": 1.0},
  "components": {"card": "glass", "button": "outline", "chip": "tag", "switch": "track", "header": "glass"},
  "borders": {"width": 1.5, "accentEdge": "top"},
  "background": {"pattern": "hex", "dim": 0.5},
  "icons": {"container": "squircle"}
}
```

Sample packages that exercise the parser live in `app/src/test/resources/themes` and are checked by
`ThemeStructureTest`.
