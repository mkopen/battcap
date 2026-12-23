# How battcap works

battcap changes one setting, checks that it was kept, and exits.
macOS or the charging chip does the limiting after that.
Apple has no public way to set the limit, so battcap uses one of two private ones, depending on your Mac.

## macOS 26.4 or later

battcap uses the private `PowerUI` framework, which System Settings > Battery also uses.
Both change the same limit, so the last change wins.

- 80, 85, 90 and 95% are Apple's own levels and need no password.
- Other levels work on macOS 27. battcap writes them to a system settings file, which needs your password.
- The first time you set one of those, macOS replaces it with 80%. battcap notices and writes it again.

## Older versions and Intel

battcap writes the limit to the charging chip (the SMC), which needs your password.

- A restart can clear the limit. Run `battcap` to check.
- On Intel, the battery can end up about 3% above the limit, so use 77 to stop near 80%.

Some versions in between, eg: macOS 15.0 to 15.7, can only switch charging on and off.
A limit there needs a program that watches the battery all the time, which battcap does not install.

## If a macOS update breaks it

An update can change the private parts that battcap uses.
`battcap check` shows if they are still there, and changes nothing.

If something is missing, [open an issue](https://github.com/mkopen/battcap/issues/new) and paste what it prints. It contains no names or serial numbers.
On macOS 26.4 or later, you can still set a limit in System Settings > Battery, or with the "Set Battery Charge Limit" action in the Shortcuts app.
