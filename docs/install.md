# Installing LibreSorb

## macOS, first start

The app is not notarised by Apple, so macOS refuses it at first. Drag LibreSorb into *Applications*, then:

- **macOS 15 or later**: open LibreSorb once and click *Done*. Then *System Settings ▸ Privacy & Security ▸ Open Anyway*.
- **macOS 12 to 14**: right-click LibreSorb in *Applications* ▸ **Open** ▸ **Open**.
- **Any version, in Terminal**: `xattr -dr com.apple.quarantine /Applications/LibreSorb.app`

This is needed once per version.

## Windows XP

The installer puts LibreSorb next to the manufacturer's software without changing it. This version also runs on later Windows, 32-bit and
64-bit, and has the same features as the others.
