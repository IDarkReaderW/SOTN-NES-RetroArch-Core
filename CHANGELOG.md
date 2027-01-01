# Changelog

## 1.2
- New core option **System > Mapper 666 revision** (3.3 by default, 3.4 optional). Background layers and the 5B clock fix only apply with 3.4.

## 1.1
### Emulation
- Updated to Mapper 666 **Rev 3.4** (Sunsoft 5B clock fix, RLZ1 packed images, variable speech rate).
- Added the mapper **background layer engine** (`$4200-$423F`), ported from the author's reference model (layers pack v0.903). It matches the model on 20,000 random scanlines. Not yet visually confirmed in-game.
- Layer map edits made through `$4208` are not stored in save states.

## 1.0
- First release: Windows, Android and Linux.
