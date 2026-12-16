# Mutable Instruments DSP code

The DSP code of three Mutable Instruments modules, by Emilie Gillet, used by
EUCLID Pocket's synth (Plaits and Rings engines) and its Clouds effect.
MIT-licensed: the notice is at the top of every file, and in
`stmlib/LICENSE` (only stmlib's MIT-licensed parts are here).

* `plaits/`, `rings/`, `clouds/`: from https://github.com/pichenettes/eurorack
  at f4cfa7697095a28d292bff758beb51deb49b5a86 (the `dsp` folders, the
  resources, Plaits' `user_data.h` and Clouds' `drivers/debug_pin.h`)
* `stmlib/`: from https://github.com/pichenettes/stmlib at
  d18def816c51d1da0c108236928b2bbd25c17481 (`stmlib.h`, `dsp`, `utils`, `fft`)

Unchanged but for two fixes in Clouds' stretch mode, marked "EUCLID
Pocket" in the code:
* `clouds/dsp/window.h`: `Window::Start` sets `done_ = false` again. Two 2023
  commits each removed one of its two copies, so upstream's stretch mode is
  silent (the module's 2015 firmware had it).
* `clouds/dsp/correlator.cc`: no shift by 32 bits (0 on the Cortex-M4,
  undefined in C++, the word itself on x86 and arm64).

They're built with `TEST` defined, the modules' own desktop build setting
(portable C++ in place of the STM32 assembly, no flash).
