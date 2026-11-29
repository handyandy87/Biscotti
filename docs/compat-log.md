# The compat log

`compat.log` says which pages throw which kinds of script errors on the engine, so a missing web
feature shows up as a line in a file instead of a guess. It's off unless `COMPAT_LOG=1` is in
`env.txt`. Every build ships with it off.

## Turning it on

Put `COMPAT_LOG=1` in `sd:/wiiu/<app>/env.txt` and start the app. The start-up log (`log.txt`, and
the system log) has one line, from the `compat log` step:

- `compat log: on, <folder>/compat.log, 128 entries at most`
- `compat log: off (COMPAT_LOG=1 turns it on)`
- `compat log: off, the app has no log folder` (the app never started the shared log)

## What gets logged

Only error-level console messages that start with a JavaScript error class: `TypeError`,
`ReferenceError`, `SyntaxError`, `RangeError`, `EvalError`, `URIError`, with or without the
`Unhandled Promise Rejection:` prefix. Uncaught exceptions, `window.onerror` and rejected promises
all reach the engine as these messages, so one hook sees them. Resource load failures and other
console text aren't logged; the header line counts them.

A line is five fields from fixed lists:

```
https://example.com TypeError not-a-function crypto.randomUUID x3
```

- Origin: scheme and host of the page, lower case. No user info, port, path, query or fragment.
  `data:`, `about:`, `file:` and `blob:` pages show as just that. Anything else, or a host with an
  odd character, shows as `other`.
- Class: one of the six above, or `Feature`.
- Category: `not-a-function`, `not-a-constructor`, `undefined-variable`, `bad-value`, `syntax`,
  `range` or `other`. Features use `missing`.
- Name: a built-in or web API from the list in `CompatLog.h` (`crypto.randomUUID`,
  `structuredClone`, `ResizeObserver` and so on), or `-`. A page's own function and variable names
  are never written.
- Count: how many times that exact line happened.

The message text is only matched against these lists. No part of it is copied, so URLs, tokens,
cookies, page content and long strings can't end up in the file. The sanitizer is
`webkit/port/Source/WebKitLegacy/wiiu/CompatLog.h`; `make compatlog-test` runs its tests on the
Mac, with hostile messages.

A page can report a failed feature check with `console.error("biscotti-feature: missing <name>")`.
The line only counts when the name is on the list. That's the form the feature probe page writes.

## The file

The ring holds 128 distinct lines. A repeat adds to its count; when the ring is full the line
seen longest ago goes, and the header counts those. The first line of the file is
`# compat log v1, N entries, M messages not logged, K entries dropped`, then the entries, newest
first. The file is under 32 KB.

The SD writer saves the whole file at the first entry, then at most every 5 s while errors keep
coming, and once more when a View closes. The file is replaced, not appended, and the previous
run's file is gone at the first entry of the next run, so copy it off before the next start.
Entries from the last 5 s before a power-off can be missing.

## Where to find it and how to send it

`sd:/wiiu/<app>/compat.log`, next to `log.txt`. Copy it off the SD card (or FTP it from
`/fs/vol/external01/wiiu/<app>/`) and send it as it is. It holds nothing about the person using the
console.
