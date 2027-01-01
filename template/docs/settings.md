# Settings

The app reads both files from `sd:/wiiu/templatewebapp/` at start.

## env.txt

One `NAME=value` a line. The app ships with defaults, and a line here wins over them.

| Switch | What it does |
|---|---|
| `WEBAPP_GAMEPAD=off` | Leaves the GamePad dark, with touch off. |
| `WEBAPP_BRIDGE=off` | Keeps `window.wiiu` off the page. |
| `WEBAPP_FOREGROUND=off` | Keeps the HOME Menu from marking the page hidden. |
| `LOG_LEVEL=info` | Drops the debug lines from the log. |

## start.txt

An address on the first line loads that page in place of the packed one, for a page served from a
computer while it's being written. That page gets no `window.wiiu`.
