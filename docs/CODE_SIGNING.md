# Code signing policy

Free code signing for StartMenu is provided by [SignPath.io](https://about.signpath.io/), certificate by [SignPath Foundation](https://signpath.org/).

**Status:** releases are not signed yet. This policy takes effect once SignPath Foundation accepts the project.

## What is signed

Only release builds of `StartMenu.exe` and the installer `StartMenu-<version>.exe`, built by the public GitHub Actions workflow
[`.github/workflows/build.yml`](../.github/workflows/build.yml) from the source code in this repository.
Nothing built on a personal computer is signed.

## Team roles

| Role | Members |
|---|---|
| Committers and reviewers | [NKF-XXX](https://github.com/NKF-XXX) |
| Approvers (approve each signing request) | [NKF-XXX](https://github.com/NKF-XXX) |

## Privacy

This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it, with one exception:
at most once every 30 minutes it asks the GitHub API (`api.github.com`) for the list of StartMenu releases, so it can offer an update.
No personal data is sent. The check can be turned off in the settings: **Check for updates**.

Requests that happen only after the user turns on or uses the feature:

- **Installing an update:** the installer is downloaded from GitHub.
- **Pinned websites:** the icon is downloaded from the website itself.
- **Weather and city search:** the city name or its coordinates are sent to `open-meteo.com`.
- **Lyrics above the taskbar** (off by default): the title, artist and length of the song that is playing are sent to `lrclib.net`.
- **Linked calendar:** the calendar file is requested from the address the user entered.
- **AI limits:** after a separate confirmation, the sign-in token of Claude Code or Codex already stored on this computer is sent to its own service only (`api.anthropic.com` or `chatgpt.com`) to read the remaining limits.

**Feedback** is written in a web form that opens in the browser. The text, the screenshot and the email address you choose to enter are stored by the form service [Tally](https://tally.so/help/terms-and-privacy) and read by the author. The link also carries where the form was opened from, and the style chosen on the page or the program version.

**The project website** (`nkf-xxx.github.io/StartMenu`) counts visits with [GoatCounter](https://www.goatcounter.com/help/privacy): the page, where the visitor came from, country, browser, system and screen size, and clicks on Download. It uses no cookies and does not follow visitors across sites. This is only the website; the program itself has no counter.

There is no telemetry in the program. Clipboard history, notes and tasks stay on the computer.
