# battcap

Limit your MacBook's battery charging to 80%, or another level you choose, from the command line.
battcap is a small charge limiter for macOS that changes the setting and exits: no background service, no updater, no network access.

```
$ battcap
Battery  95%, plugged in, not charging
Limit    80%, on, the battery is above it and won't charge
```

## Which Macs work

| MacBook | macOS | Limits | Status |
|---|---|---|---|
| Apple silicon | 27 | 10 to 99% | Confirmed on an M2 Pro |
| Apple silicon | 26.4 or later | 80, 85, 90 or 95% | Should work |
| Apple silicon | 15.8 | 10 to 99% | Should work |
| Apple silicon | 13 to 14.6 | 80% only | Should work |
| Intel | 10.13 or later | 50 to 99% | Should work, least certain on macOS 15 and later |
| Apple silicon | Any other version | None | Not supported, update to macOS 26.4 or later |

"Should work" has only been tested in simulation.
If you try one of those, please [say how it went](docs/CONTRIBUTING.md#tell-us-how-it-works-on-your-mac).
Intel and older versions of macOS have [a few differences](docs/HOW-IT-WORKS.md#older-versions-and-intel).

## Install

Needs Apple's command line tools (`xcode-select --install`).
In the battcap folder, run:

```
make install
```

This copies battcap to `~/.local/bin`, which has to be in your `PATH`.
Then run `battcap`. If it can't limit charging on your Mac, it says so.

To remove it, run `battcap off` and then `make uninstall`.

## Use

| Command | What it does |
|---|---|
| `battcap` | Shows the battery and the limit |
| `battcap 80` | Stops charging at 80% |
| `battcap off` | Removes the limit |
| `battcap check` | Shows if battcap still works after a macOS update |
| `battcap help` | Shows the help |

battcap asks for your password when your Mac needs admin access for a change.

## Good to know

- On battery power, macOS may wait until you plug in before it applies a new limit.
- If the battery is above the limit, macOS may run it down to the limit while plugged in.
- macOS sometimes charges to 100% anyway, to keep its battery estimates accurate.
- After a macOS update, run `battcap check`. If it finds a problem, see [what to do](docs/HOW-IT-WORKS.md#if-a-macos-update-breaks-it).

## More

- [How battcap works](docs/HOW-IT-WORKS.md)
- [Contributing](docs/CONTRIBUTING.md): reports from other Macs and code changes are welcome

## License

[MIT](LICENSE)
