# Two Filters

This is a quick manual for Two Filters, a small plugin which exercises some of the surge
synth team libraries in a useful fashion.

![The Two Filters UI](TF.png)

## Basics

Two Filters has two filters, two step LFOs and an envelope follower. The step LFOs and the
envelope follower modulate the filters and the main controls through a fixed set of knobs, so
there is no modulation matrix to set up. Turn up a knob in a "To Filter 1", "To Filter 2" or
"To Main" section and you have modulation.

## The Filters

Pick a filter model from the top menu in each filter panel, and a configuration of that model
(such as passband, slope and drive) from the menu below it. Each filter has cutoff, resonance
and pan. Some configurations also have a morph control, which is dimmed when it does nothing.

- The switch by the filter's name turns that filter on and off.
- Drag on the response curve to set cutoff and resonance together.
- Right-click the curve to reset or randomize the filter, or to swap the two filters, with or
  without their modulation.

If you would rather choose passband, slope, drive and submodel separately, pick one of the
Four-Way options under Filter Configuration in the main menu.

## The Main Section

- **Routing** arranges the filters and the feedback. See [Routing](#routing).
- **Oversample** runs the audio path at twice the sample rate, for more CPU.
- **Retrigger** sets when the step LFOs restart. See [The Step LFOs](#the-step-lfos).
- **Pre Gain** and **Post Gain** set the level into and out of the filters.
- **Blend** sets the balance of the two filters.
- **Mix** goes from the dry input to the filtered sound.
- **Feedback** sends the filter output back to the filter input.
- **Noise** adds noise ahead of the filters.

Feedback and noise each have a power button. Leave them off when you don't need them to save CPU.

## The Step LFOs

Each step LFO has up to 16 steps. Drag in the step display to draw them, double-click a step to
set it to zero, and right-click for typed values, reset and randomize.

**Rate** is the length of one step, and follows the host tempo. **Smooth** gives hard steps at
its center; turn it up to glide between them.

The step LFOs can modulate cutoff, resonance, morph and pan on each filter, and pre gain, post
gain, blend, mix, feedback and noise.

Retrigger applies to both step LFOs:

- **Song Pos**, the default, never restarts. The step depends only on the position in the song.
- **Each Bar**, **2 Bars** and **4 Bars** restart the sequence on that interval.
- **On Start** restarts when the transport starts, then runs freely.

In every mode but On Start the steps are locked to the song, so looping or moving the playhead
always lands on the right step.

## The Envelope Follower

The envelope follower turns the level of a signal into modulation.

- **Source** is Main, the plugin's input before Pre Gain, or SideChain.
- **Channel** picks left, right, mid or side.
- **Attack** is how quickly it responds to a rising level.
- **Release** is how long the modulation takes to fall from full to zero.
- **Gain** adjusts the level the follower sees. It doesn't change the sound itself.

After Gain, a level of 0 dB gives the full depth on each modulation knob, and -48 dB or below
gives none. The display shows the incoming signal in gray with the follower drawn over it, and
the meter shows how much modulation you are getting now.

The follower can modulate cutoff and resonance on each filter, and pre gain, blend, mix,
feedback and noise. Knobs work in both directions: a negative Mix amount, for instance, brings
back the dry signal when the source gets loud.

### Using the sidechain

Two Filters has a second stereo input called "Sidechain Input". Route a track to it in your host,
then set Source to SideChain. The sidechain only drives the follower, and is never heard. With
nothing connected, the follower stays at zero.

## The Main Menu

Click the patch name at the top for the main menu. The arrows beside it step through patches.

From the menu you can:

- Load factory and user presets, and load or save a patch as a file.
- Reset to the init patch, or reset or randomize just one part of the plugin.
- Open the Audio/MIDI settings, in the standalone.
- Set zoom, light or dark mode and graphics detail, under User Interface.
- Choose how filter configurations are shown, under Filter Configuration.
- Choose how quickly parameters follow host automation, under Automation Smoothing. More
  smoothing means fewer clicks, less means a faster response. This is saved with the patch.

## In Your Host

Hosts which support CLAP preset discovery show the factory and user presets in their own browser.
Hosts which support CLAP remote controls get ready-made pages for the filters, routing, step LFO
depths and envelope follower.

## Routing

There are four routings. They all handle noise, gain and mix the same way. For completeness,
here is the entire Serial routing.

In Serial, F1 runs into F2. Blend goes from F1 alone to F2, which is F1 and F2 in series.
Feedback is taken after Blend.

```mermaid
stateDiagram-v2

[*] --> PreGain
PreGain --> Noise
Noise --> Filters
state Filters {
[*] --> +
+ --> F1
F1 --> F2
F1 --> Blend
F2 --> Blend
Blend --> FB
FB --> +
Blend --> [*]
}
Filters --> PostGain
PostGain --> Mix
[*] --> Mix
Mix --> [*]
```

For the other routings, we just show the 'Filters' section. In each of them Blend goes from F1
alone, through an equal mix at the center, to F2 alone.

In Par, the filters run in parallel with one feedback loop around both, taken after Blend.

```mermaid
stateDiagram-v2

state Filters {
[*] --> +
+ --> F1
+ --> F2
F1 --> Blend
F2 --> Blend
Blend --> FB
FB --> +
Blend --> [*]
}
```

In Par / FB 1, there is feedback around F1 only.

```mermaid
stateDiagram-v2

state Filters {
[*] --> +
+ --> F1
[*] --> F2
F1 --> FB
FB --> +
F1 --> Blend
F2 --> Blend
Blend --> [*]
}
```

In Par / FB Each, F1 and F2 each have their own feedback loop.

```mermaid
stateDiagram-v2

state Filters {
    p1 : +
    p2 : +
    fb1 : FB
    fb2 : FB
[*] --> p1
p1 --> F1
[*] --> p2
p2 --> F2
F1 --> fb1
fb1 --> p1
F2 --> fb2
fb2 --> p2
F1 --> Blend
F2 --> Blend
Blend --> [*]
}
```
