# Noto Sans Latin Regular

The Axiom startup face is a 102,860-byte Latin subset of the static, upright,
weight-400 Noto Sans Regular. It is distributed under SIL Open Font License 1.1.
The upstream file, commit and hashes are recorded in `resource.json`.

Create the subset with FontTools 4.61.1, retaining Western and extended Latin,
combining marks, general punctuation, common diagram symbols and OpenType
layout features. The subset omits hinting for size.

```sh
pyftsubset NotoSans-Regular.ttf --output-file=NotoSans-Latin-Regular.ttf \
  --unicodes='U+0020-017F,U+0192,U+02BB-02BC,U+02C6,U+02DA,U+02DC,U+0300-036F,U+1E00-1EFF,U+2000-206F,U+2074,U+20A0-20CF,U+2113,U+2122,U+2190-2199,U+2212,U+2215,U+25A0-25FF' \
  --layout-features='*' --name-IDs='*' --name-legacy --name-languages='*' --no-hinting
```
