# Selected native JPEG decoder

JPEGDEC 1.8.5 is the selected native backend. This
component builds its ESP32-S3 SIMD assembly with ESP-IDF5.4.4, without linking
the Arduino runtime. Project adapters retain the existing two DMA bands.

`vendor/` contains the unmodified files from the Arduino library release at
https://downloads.arduino.cc/libraries/github.com/bitbank2/JPEGDEC-1.8.5.zip.
Archive and individual file digests are recorded in `provenance.json`.
The upstream Apache-2.0 license is retained as `vendor/LICENSE`.

The small `dsp/dsps_fft2r_platform.h` platform-feature header is the exact file
used by the tested build, originating from the Arduino ESP32-S3 IDF5.4 library
bundle. It matches Espressif esp-dspv1.4.0 apart from comment whitespace and the
final newline; this preserved difference is recorded in the provenance file.
Its Apache-2.0 license is in `dsp/LICENSE`. No ESP-DSP implementation/library is
linked by this component.
