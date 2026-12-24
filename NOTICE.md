# Third-Party Notices

EUCLID Pocket is MIT-licensed (see `LICENSE`). It builds on the components
below, each under its own license.

## Sequencing engine (from tracker-euclid)
* **Files**: `core/source/euclid/euclidEngine.cpp`, `euclidSets.cpp` and their
  headers, compiled from [tracker-euclid](https://github.com/rjfrizz/tracker-euclid)
* **Copyright**: Copyright (c) 2026 Ryan Frizzell
* **License**: MIT

## Scales table (`scales.h`, from Polyend Tracker Community Edition)
* **Source**: [Polyend Tracker Community Edition](https://github.com/polyend/tracker-ce), via tracker-euclid
* **Copyright**: Copyright (c) 2020-2026 Polyend Sp. z o.o. and Polyend Tracker Community Edition Contributors
* **License**: MIT (Part 1 of the Polyend Tracker Community Edition License,
  which covers individual source modules)

EUCLID Pocket is not a port of the Polyend Tracker application, and is not
affiliated with or endorsed by Polyend. "Polyend" and "Polyend Tracker" are
trademarks of Polyend Sp. z o.o.

## Plaits, Rings and Clouds (`external/mutable/`, Mutable Instruments)
* **Source**: [pichenettes/eurorack](https://github.com/pichenettes/eurorack) and
  [pichenettes/stmlib](https://github.com/pichenettes/stmlib) (commits in
  `external/mutable/README.md`)
* **Copyright**: Copyright 2012-2021 Emilie Gillet
* **License**: MIT (the notice at the top of each file, and `external/mutable/stmlib/LICENSE`)

* **In the app**: Plaits is the **Prism** synth engine (the macro
  oscillator), Rings the **Strike** engine (the resonator), and Clouds the
  **Haze** effect (the granular processor). The modules' names aren't used
  for them, following the eurorack repository's guidelines for derivative
  works ("Mutable Instruments" is a registered trademark).

EUCLID Pocket is not affiliated with or endorsed by Mutable Instruments.

* **Data from other products, inside Plaits**: the Six-op FM models' three
  patch banks are DX7 patches Emilie Gillet chose, many from Yamaha's DX7
  factory cartridges (ROM1A-ROM4B) and from community banks; the Speech
  model's word list is LPC-10 speech "extracted from various TI ROMs"
  (Texas Instruments). These are as in Mutable Instruments' own firmware.
  Yamaha and Texas Instruments are trademarks of their owners; EUCLID Pocket
  is not affiliated with or endorsed by either.

## TinySoundFont (`external/tsf.h`)
* **Copyright**: Copyright (C) 2017-2025 Bernhard Schelling; based on SFZero, Copyright (C) 2012 Steve Folta
* **License**: MIT (statement in the file)

## dr_wav (`external/dr_wav.h`)
* **Copyright**: David Reid
* **License**: Public domain or MIT-0 (statement at the end of the file)

## stb_truetype (`external/stb_truetype.h`)
* **Copyright**: Sean Barrett
* **License**: Public domain or MIT (statement at the end of the file)

## font8x8 (`external/font8x8_basic.h`)
* **Copyright**: Daniel Hepper, from IBM's public domain VGA fonts
* **License**: Public domain

## Inter (`assets/fonts/`)
* **Copyright**: Copyright (c) 2016 The Inter Project Authors
* **License**: SIL Open Font License 1.1 (`assets/fonts/Inter-LICENSE.txt`)

## SDL2
* **Copyright**: Copyright (C) 1997-2025 Sam Lantinga
* **License**: zlib License (linked on the Mac; built from source and bundled in the Android app)

