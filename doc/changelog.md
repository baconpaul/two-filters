# Two Filters Changelog

## 1.1.0

### New

- An envelope follower, with attack, release and gain, listening to the left, right, mid or side
  of the main input or the sidechain. It modulates cutoff and resonance on both filters, plus
  pre gain, blend, mix, feedback and noise.
- A stereo sidechain input for the envelope follower.
- The Cascade SVF filter model, with standard, driven and clean 24 dB modes.
- CLAP preset discovery, so hosts can browse and load factory and user presets.
- CLAP remote controls pages for the filters, routing, step LFO depths and envelope follower.
- Automation smoothing you can set per patch, from the main menu.
- 175% and 200% zoom.
- Audio/MIDI Settings in the standalone's main menu.
- Linux .deb packages, and Linux builds for aarch64.
- Signed Windows plugins and installer.

### Changed

- New patches smooth automation over 5 ms. Older patches keep the 1.3 ms they had.
- Knob drags are smoother, at any sample rate.
- The mouse wheel works the same on every platform. One notch moves cutoff by a semitone.
- On macOS, new installs keep user patches in ~/Music. An existing folder in ~/Documents is
  still used.
- The Linux builds now need glibc 2.35 or newer, which means Ubuntu 22.04 or later.
- The editor is a little taller, to fit the envelope follower.

### Fixed

- Extreme modulation could send the filters unstable and leave the audio broken until the
  plugin was reloaded. Modulation is now kept in range, and the audio recovers by itself.
- Resetting or restarting the plugin clears old filter and feedback tails.
- Damaged or invalid saved states are refused or corrected.
- The editor keeps its scale when reopened in hosts which only send the scale once.
- Linux: the editor follows the display scale.
- Linux: opening and closing the VST3 editor repeatedly could crash the host.
- Linux: the standalone could use a full CPU core while idle.

## 1.0.0

The first release.
