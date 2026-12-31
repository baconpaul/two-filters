Two Filters 1.1, a paired filter plugin using the surge filter library.

New in 1.1:

- An envelope follower, listening to the main input or a new stereo sidechain. It can modulate
  cutoff and resonance on both filters, plus pre gain, blend, mix, feedback and noise.
- The Cascade SVF filter model, with standard, driven and clean 24 dB modes.
- Factory and user presets show up in the browser of hosts with CLAP preset discovery.
- CLAP remote controls pages for the filters, routing, step LFOs and envelope follower.
- Automation smoothing you can set per patch. Older patches keep the smoothing they had.
- The mouse wheel works the same on every platform, and moves cutoff a semitone a notch.
- 175% and 200% zoom, and an audio and MIDI settings menu in the standalone.
- The audio recovers by itself if it ever goes bad, and stays stable under extreme modulation.
- Signed Windows plugins and installer, and Linux .deb packages for x64 and aarch64.

On macOS, new installs keep user patches in ~/Music. If you already have a Two Filters folder in
~/Documents, it stays where it is and keeps working.

Which file do I want?

- macOS: the .dmg
- Windows: the .exe installer, or the .zip to copy the files yourself
- Linux: the .deb, or the .zip to copy the files yourself. Choose aarch64 for ARM machines.
  You need Ubuntu 22.04 or another distribution with glibc 2.35 or newer.

The full list of changes is in the
[changelog](https://github.com/baconpaul/two-filters/blob/main/doc/changelog.md).

Have fun!
