# Client/server protocol

The refounded firmware and host use CS OS protocol 1. They must be installed as
a matched pair; this is not the previous Arduino/CXL wire protocol.

The executable definitions are the [Python codec](../host/csos_host/protocol.py)
and [firmware codec interface](../firmware/components/csos_core/include/csos/desktop_protocol.hpp).
Use those definitions and the shared fixtures when changing a record. The
capability bits and frame metadata flags have different meanings.

## Connection and authentication

The Cardputer connects over WSS to port 8089. The transport supplies the
configured GitHub token for the private forwarded port and the bridge username
and password for Basic authentication. After transport authentication, the
desktop handshake proves knowledge of the configured desktop PIN using
HMAC-SHA256.

The server challenge begins with `CSOS` and version byte 1. It carries a session
identifier, a 16-byte nonce and offered capabilities. The client reply begins
with `CSOC` and version byte 1, selects probe or desktop role, and binds its
negotiation fields into the proof. Shared fixtures cover proof checking,
truncation, identities and acceptance. See
[handshake tests](../tests/protocol/handshake_test.py) and
[native codec checks](../tools/test_protocol.py).

## Negotiation and limits

| Field | Current codec definition |
| --- | --- |
| Client geometry | 320 × 240 pixels. |
| Desktop encoded-image limit | 8,192 bytes. |
| Probe encoded-image limit | 16,384 bytes. |
| Roles | Probe 0, desktop 1. |
| Required desktop capabilities | JPEG and input. |
| Other runtime capabilities | Touch, pan, lossless images, packed lossless images, duplex audio and image admission. |

The known temperature capability is not included in the current runtime desktop
capability set. A declared bit does not establish a working product feature.

The record codec checks direction, negotiated capabilities, payload size and
geometry. Image encoding lives in [images.py](../host/csos_host/images.py);
the stream and session ownership live in
[desktop_runtime.py](../host/csos_host/desktop_runtime.py). Firmware presentation
and transport are in `firmware/components/csos_device`.

## Checks for changes

Run the [PC suite](DEVELOPMENT.md#run-the-pc-suite) after a codec change. It
exercises the same handshake fixtures in Python and native C++, image decoding,
malformed records and actual host-to-native-adapter exchanges. Hardware timing,
radio coexistence and fresh Codespace authentication still need their own
checks; passing a codec fixture does not establish them.
