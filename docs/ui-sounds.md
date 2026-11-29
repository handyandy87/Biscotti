# UI sounds

The sound every app plays for each UI role, all from the browser's sound archive
(`content/snd/wiiu_surf.bfsar` in the browser title, the same file on every region). The table is
`kUiActions` in `present/UiSoundActions.h`; `AppSounds` and `BiscottiAudio`'s bank play from it, and
`window.wiiu.sound.play()` takes the names. A new app uses these names and doesn't map its own
events, so a tap sounds the same everywhere.

The numbers are the sound as the app plays it, rendered by `present/SoundArchive.cpp` after the
archive's own volume: the length in milliseconds, the peak in dBFS, and the onset, the RMS of the
first 20 ms in dBFS. Lower peak and onset is gentler.

| role | name | event | ms | peak | onset | when it plays |
|---|---|---|---|---|---|---|
| touch-down | `touchOn` | none | | | | nothing, a finger landing is silent |
| tap lift | `decide` | `SE_SF_DECIDE_TOUCHOFF` | 134 | -16.2 | -31.7 | a finger lifts on what it pressed |
| slide off | `cancel` | `SE_CMN_TOUCH_CANCEL` | 40 | -14.9 | -27.0 | a finger slides off what it pressed |
| toolbar button | `button` | `SE_SF_BTN_TOUCHOFF` | 134 | -16.2 | -31.7 | a lift on a plain toolbar button |
| D-pad move | `select` | `SE_CMN_DPD_SELECT` | 7 | -12.5 | -23.6 | an arrow the page used to move focus |
| A press | `enter` | `SE_SF_DECIDE_TOUCHOFF` | 134 | -16.2 | -31.7 | A on what has focus |
| B press | `back` | `SE_SF_CANCEL_TOUCHOFF` | 214 | -13.5 | -46.7 | B the page used to go back |
| scroll tick | `scrollTick` | `SE_BAR_SCROLL` | 5 | -10.1 | -20.6 | page up or down that scrolled |
| scroll end | `scrollEnd` | `SE_BAR_SCROLL_END` | 41 | -13.5 | -27.2 | page up or down at the end |
| favorite set | `favoriteSet` | `SE_SF_FAV_TOUCHOFF` | 151 | -16.8 | -43.7 | a favorite or like turned on |
| favorite unset | `favoriteUnset` | `SE_SF_DELTAB_TOUCHOFF` | 57 | -17.5 | -28.7 | a favorite or like turned off |
| next | `next` | `SE_SF_NEXT` | 139 | -15.7 | -39.0 | a move to the next item |
| previous | `previous` | `SE_SF_PREV` | 149 | -15.6 | -35.8 | a move to the previous item |
| tab | `tab` | `SE_SF_TAB_TOUCHOFF` | 106 | -10.9 | -26.7 | a tab picked |
| close | `close` | `SE_SF_DELTAB_TOUCHOFF` | 57 | -17.5 | -28.7 | a tab, panel or dialog closed |
| error | `error` | `SE_BAR_ERROR_APPEAR` | 708 | -4.4 | -19.4 | an error shown |
| waiting | `waiting` | `SE_BAR_WAITING` | 2000 | -8.3 | -30.9 | a wait starts |
| check | `check` | `SE_BAR_BTN_CHECK_TOUCH_OFF` | 52 | -3.9 | -14.8 | a check mark, and a Wii Remote's speaker connecting |
| finish | `finish` | `SE_BAR_BTN_FINISH_TOUCH_OFF` | 529 | -3.2 | -7.7 | a finish or done button |
| keyboard open | `keyboardOpen` | `SE_SKB_APPEAR_KEYBOARD` | 159 | -7.8 | -34.1 | the keyboard comes up |
| keyboard OK | `keyboardOk` | `SE_SKB_BTN_FINISH_OK_DECIDE` | 51 | -2.4 | -12.5 | the keyboard closes with OK |
| keyboard cancel | `keyboardCancel` | `SE_SKB_BTN_FINISH_NG_DECIDE` | 51 | -2.4 | -12.5 | the keyboard closes with Cancel |

`touchOn`, `cancel`, `decide`, `select`, `enter`, `back`, `scrollTick` and `scrollEnd` play from the
engine's own touch and key triggers with no script. The rest play only when the app or its page asks
by name. A page plays `tab` or `close` for something it draws itself; a tap on a real button already
gives `decide` as it lifts, so playing `tab` on top of it gives two sounds.

An action with no event keeps its name, so a page's `play("touchOn")` is false and costs nothing.
Two actions can share one event; it loads once for each.

## Too harsh for taps

Measured loud or long. Don't map these to a tap, a key or anything that fires often.

| event | ms | peak | onset |
|---|---|---|---|
| `SE_BAR_DECIDE` | 1255 | -2.4 | -18.3 |
| `SE_BAR_DECIDE_TOUCH_OFF` | 1182 | -3.0 | -8.5 |
| `SE_BAR_SUB_DECIDE` | 789 | -2.4 | -18.3 |
| `SE_BAR_SUB_DECIDE_TOUCH_OFF` | 716 | -5.5 | -15.2 |
| `SE_BAR_CANCEL` | 446 | -2.4 | -18.3 |
| `SE_BAR_CANCEL_TOUCH_OFF` | 373 | -3.6 | -8.1 |
| `SE_BAR_BTN_FINISH` | 602 | -2.4 | -18.3 |
| `SE_BAR_BTN_FINISH_TOUCH_OFF` | 529 | -3.2 | -7.7 |
| `SE_CMN_TOUCH_ON` | 7 | -2.5 | -13.7 |
| `SE_SF_FAV_SET` | 883 | -7.6 | -16.3 |
| `SE_SF_FAV_UNSET` | 716 | -10.2 | -14.3 |
| `SE_SF_FAV_PAGE` | 443 | -7.0 | -40.4 |
| `SE_SF_WSEARCH_ADDTAB` | 150 | -6.2 | -14.0 |
