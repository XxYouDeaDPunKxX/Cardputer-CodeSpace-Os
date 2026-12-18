# Third-party notices

## Source provenance

The host retains algorithms and behavior adapted from the previous CS OS server
and from [szuszjan/cardputer-xl-remote at 0484fabb](https://github.com/szuszjan/cardputer-xl-remote/tree/0484fabb4b45d9740bf81094b8ade9c64fcc39f6).
The [previous public snapshot's notices](https://github.com/XxYouDeaDPunKxX/Cardputer-CodeSpace-Os/blob/0592cf7fe300d33fa01c341b09e780edc3ed70bb/THIRD_PARTY.md)
record that source basis and its original server digest. That digest identifies
the legacy server, not the current Python package. Those notices also record
that no root license file was found at the cited upstream commit; attribution
does not supply a license grant. No blanket license is added to derived sources.

The current native transport replaces the legacy bundled Arduino WebSockets
client. The old library patches and source packages remain historical references,
not dependencies of this firmware.

The desktop CSS imports the system-installed base theme. It does not bundle
Greybird's theme assets. [Greybird source](https://github.com/shimmerproject/Greybird).

## Retained component notices


The local keyboard's US keycap mapping in
`firmware/components/csos_core/local_keys.cpp` is adapted from M5Stack's
[M5Cardputer Keyboard.h](https://github.com/m5stack/M5Cardputer/blob/e0232804763d3e42d7e9be90e43cf6e1c9e7565b/src/utility/Keyboard/Keyboard.h).
That source identifies SPDX-License-Identifier: MIT.

Copyright (c) 2025 M5Stack Technology CO LTD

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

M5GFX, M5Unified and managed firmware components retain their original license
files in their own source directories.


JPEGDEC1.8.5 is vendored unchanged from its published archive in
`firmware/components/JPEGDEC/vendor`, including its Apache-2.0 LICENSE.
The ESP-DSP platform header and Apache-2.0 license are in the adjacent `dsp`
directory; no DSP implementation is linked. The component's
[provenance receipt](firmware/components/JPEGDEC/provenance.json) pins archive
and individual file hashes and explains the header's whitespace-only difference
from the official tag. Existing upstream copyright notices are retained.

## Desktop application sources

Audacity and Geany are installed through the distribution package manager.
Google Chrome is downloaded from Google's Linux package service; it is not
bundled in this repository. [Chrome Linux installation](https://support.google.com/chrome/answer/95346).
Pencil2D uses its [official 0.7.2 release](https://github.com/pencil2d/pencil/releases/tag/v0.7.2).
JupyterLab is installed from [PyPI version 4.6.4](https://pypi.org/project/jupyterlab/4.6.4/).
The image installer records the fixed Chrome/Pencil2D download hashes and the
JupyterLab version. Each application retains its upstream license and terms.
Pencil2D is extracted during image build using the [documented AppImage extraction path](https://docs.appimage.org/user-guide/run-appimages.html), so desktop launch does not require FUSE access.
