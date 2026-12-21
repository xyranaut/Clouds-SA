# Clouds for SA

Clouds you can believe, for SA (PC, 1.0 US): two layers over the game's sky
that follow the weather and the wind.

**Status: v0.3, a pre-release.** Not yet seen on screen in the game: it
runs and draws there, but how it looks hasn't been checked. Expect changes.

**With NightSky:** NightSky v0.1.0 takes over the call Clouds hooks when it
loads after Clouds (as it does by name), so no clouds are drawn. NightSky's
next version passes it on.

## What it does

**Two layers.** Low, full clouds about 700 m up and a thin high veil about
2,500 m up. Each is drawn in perspective as a layer at its height, so the
clouds stay where they are in the world, shrink toward the horizon and
drift with the game's wind; the high one moves faster, as high wind does.

**The weather.** How much of the sky they cover follows the game's own cloud
cover, rain and fog, with a few fair-weather clouds on clear days. It
changes slowly as the weather does, never all at once.

**The light.** It follows the sun. By day they are sunlit white with grey
undersides. At dusk they take the sunset's light, gold to orange to pink
to violet as the sun goes down, and the high veil keeps it a few minutes
after the low clouds have gone grey. The clouds toward the sun glow. Under
rain they are grey and darker, at night dark with the city's light below.

**Picture skies.** Some days' skies are pictures, as real ones are: a vivid
sunset over the clouds, or crisp scattered cumulus on deep blue with the
high veil lit. A quarter of days, by default; the same all day.

**At night.** They hide the stars behind them and leave them in the gaps.
With [NightSky](https://github.com/xyranaut/NightSky), the real night sky
shows through the breaks in the cloud.

**Indoors**, none.

## Settings

`Clouds.ini`, next to the plugin:

| Section | Key | What it does | Default |
|---|---|---|---|
| Clouds | Enabled | On or off | 1 |
| Clouds | HighLayer | The thin high veil | 1 |
| Clouds | Cover | How much of the sky, times the weather's (0 to 2) | 1.0 |
| Clouds | FairWeather | The share of a clear sky they cover (0 to 1) | 0.15 |
| Clouds | Opacity | The low clouds at their thickest (0 to 1) | 0.9 |
| Clouds | Speed | How fast they drift, times the wind's (0 to 5) | 1.0 |
| Clouds | PictureSkies | The share of days whose sky is a picture (0 to 1) | 0.25 |
| Test | Cover | A cover (0 to 1) whatever the weather; -1 the weather's | -1 |
| Test | Drama | A day's drama (0 plain to 1 a picture); -1 the day's | -1 |

## Installing

Put `Clouds.asi` and `Clouds.ini` in the game's folder (or its `scripts`
folder) with an ASI loader.

[MacAndreas](https://github.com/Mac-Andreas/app) builds it from this source
and ships it.

## Building

A 32-bit Windows DLL:

```
cmake -S . -B build -A Win32
cmake --build build --config Release
```

## Licence

MIT + NO CLAUDE (MITNC-1.0, `LICENSE`).
