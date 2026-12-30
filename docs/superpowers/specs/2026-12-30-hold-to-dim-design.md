# Hold to dim: design

Status: waiting for approval. Items marked *(call)* were chosen by Claude, not requested.

## Why

The backlight is fixed at about 70%. The person using the display should be able to change it with
the only button there is, for example to avoid glare at night.

**Goals:** holding BOOT cycles the brightness of the screen and LED; the level survives a restart.

**Not included:** automatic dimming, a brightness menu, levels other than the four below, or turning
the screen off.

**It fails if** a long press also changes the tab, a short press feels slow, or the display starts
at a level nobody chose.

## Behaviour

```
hold 0.7 s      ->  next level, then another every 0.8 s
70% -> 100% -> 10% -> 40% -> 70% -> ...
let go          ->  keeps and saves the level shown
short press     ->  next tab, when the button is let go
```

- The levels are 10, 40, 70 and 100% *(requested)*. The timings are *(call)*.
- Hold time counts from the first contact. A press shorter than 0.7 s is a short press.
- After a long press, letting go never changes the tab.
- The tab changes once the released button has settled, 30 ms after the last bounce *(call)*. Acting
  earlier could mistake a brief loss of contact during a hold for a release.
- While holding, from the first step until release, the bottom line shows `Brightness 40%` in white,
  in place of anything else there *(call)*.
- It works on every tab. It also works on the startup screen, which has no bottom line, so only the
  brightness changes there.
- **LED:** dims with the screen, keeping each tab's colour. At 70% it is as bright as today, and the
  other levels scale from that *(call)*. It stays off on the info tab.

## Remembering the level

- Saved in the board's flash when the button is let go, and only if the level changed.
- Applied before the first image appears, so a restart at night doesn't flash at full brightness.
- 70% is used when nothing is saved or the saved value is not one of the four levels.
- Losing power during a hold keeps the previously saved level.
- A display left at 10% also starts at 10%, which can look switched off in sunlight. Accepted;
  holding the button brings it back.

## Approaches

| Way | Trade-off |
| --- | --- |
| **Cycle while held (chosen)** | One hold reaches any level, in just over 3 s at most |
| One step per long press | Simpler to explain, but up to three holds to reach a level |

| After a restart | Trade-off |
| --- | --- |
| **Last level (chosen)** | No glare at night, but may start very dim in daylight |
| Always 70% | Always readable, but must be dimmed again every time |

## Constraints

- The device still sleeps between events: the hold is timed by a deadline, not by polling.
- No new libraries beyond what the Arduino framework already includes.
- Holding BOOT during power-on or reset still starts the firmware-loading mode. This is fixed in the
  hardware.

## Checks

The short/long press timing and the level order are tested on the computer. On the board:

1. A short press changes the tab once, on release.
2. A hold steps through all four levels, shows each in the bottom line, and leaves the tab alone.
3. The LED dims with the screen on HDM, HDG and POS, and stays off on the info tab.
4. After a restart, the last level is back from the first image.
5. A hold on the startup screen changes the brightness.

## Left to the builder

How the timing and saving are written. The README and main specification are updated in the same
change, including BTN-2, which today says that a press acts at once however long it is held.
